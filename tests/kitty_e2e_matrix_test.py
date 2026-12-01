#!/usr/bin/env python3
"""Automated multi-terminal PTY replay, protocol fidelity & perf matrix test.

Spawns the real sdl_kitty_ask binary inside a headless PTY emulating:
  - Rex Retina (1788x1186, 10 MB storage cap -> single-frame A=C 1F)
  - Rex Standard (1080x672, 10 MB storage cap -> 2-frame ROI A=C +F)
  - Ghostty 1.4.0 (1280x720, 320 MB cap -> 2-frame ROI A=C +F)
  - Ghostty 1.3.1 (1280x720, frame_edit=false -> full-frame fallback)
  - Kitty 0.50.0 (1280x720, 256 KiB chunk cap)
  - iTerm2 3.7.9 (1280x720, 1 MiB chunk cap)
  - tmux DCS passthrough (SDL_KITTY_TMUX=1, strict \\x1bPtmux; wrapping)
  - SIGWINCH rapid resize soak + F10 lossless PNG vs replayed canvas pixel-exact check
  - macOS trackpad helper compile + lifecycle smoke (darwin only)
"""

from __future__ import annotations

import base64
import fcntl
import os
import pty
import re
import select
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import termios
import time
import zlib
from dataclasses import dataclass, field
from pathlib import Path

_TOKEN_RE = re.compile(
    rb"\x1bPtmux;(.*?)(?<!\x1b)\x1b\\"
    rb"|\x1b_G([^;\x1b]*)(?:;([^\x1b]*))?\x1b\\"
    rb"|\x1b\[(\d+);(\d+)H",
    re.S,
)


@dataclass
class _Image:
    width: int
    height: int
    frames: dict[int, bytearray] = field(default_factory=dict)
    current_frame: int = 1
    placed: bool = False

    def storage_bytes(self) -> int:
        return self.width * self.height * 4 * len(self.frames)


class KittyWireVerifier:
    """Strict Kitty Graphics Protocol wire verifier & framebuffer replayer."""

    def __init__(
        self,
        *,
        storage_limit: int = 0,
        max_escape_bytes: int = 0,
        expect_tmux: bool = False,
        record_history: bool = False,
    ) -> None:
        self.storage_limit = storage_limit
        self.max_escape_bytes = max_escape_bytes
        self.expect_tmux = expect_tmux
        self.record_history = record_history
        self.images: dict[int, _Image] = {}
        self.live_id: int | None = None
        self.last_live_frame: tuple[int, int, bytes] | None = None
        self.frame_history: list[tuple[int, int, bytes]] = []
        self.peak_storage = 0
        self.max_apc_len = 0
        self.counts = {"a=T": 0, "a=t": 0, "a=f": 0, "a=c": 0, "a=a": 0, "a=p": 0, "a=d": 0, "a=q": 0, "tmux": 0}
        self._chunk_hdr: dict[str, str] | None = None
        self._chunk_payload = bytearray()

    def resident_bytes(self) -> int:
        return sum(img.storage_bytes() for img in self.images.values())

    def _check_storage(self) -> None:
        used = self.resident_bytes()
        if used > self.peak_storage:
            self.peak_storage = used
        if self.storage_limit > 0 and used > self.storage_limit:
            raise AssertionError(f"ENOSPC: resident {used:,} B > storage_limit {self.storage_limit:,} B")

    def _decode_rgba(self, raw: bytes, fmt: int, w: int, h: int, compressed: bool) -> bytearray:
        data = zlib.decompress(raw) if compressed else raw
        bpp = 4 if fmt == 32 else 3
        need = w * h * bpp
        if len(data) < need:
            raise AssertionError(f"short payload: {len(data)} < {need} ({w}x{h} f={fmt})")
        if bpp == 4:
            return bytearray(data[:need])
        out = bytearray(w * h * 4)
        out[0::4] = data[0:need:3]
        out[1::4] = data[1:need:3]
        out[2::4] = data[2:need:3]
        out[3::4] = b"\xff" * (w * h)
        return out

    def feed(self, stream: bytes) -> None:
        for m in _TOKEN_RE.finditer(stream):
            if m.group(1) is not None:
                self.counts["tmux"] += 1
                inner = m.group(1).replace(b"\x1b\x1b", b"\x1b")
                for im in _TOKEN_RE.finditer(inner):
                    if im.group(2) is not None:
                        self._handle_apc(im.group(2), im.group(3) or b"", len(im.group(0)))
            elif m.group(2) is not None:
                if self.expect_tmux:
                    raise AssertionError(f"unwrapped Kitty APC leaked in tmux mode: {m.group(0)[:80]!r}")
                self._handle_apc(m.group(2), m.group(3) or b"", len(m.group(0)))

    def _handle_apc(self, hdr_bytes: bytes, payload_b64: bytes, total_len: int) -> None:
        if total_len > self.max_apc_len:
            self.max_apc_len = total_len
        if self.max_escape_bytes > 0 and total_len > self.max_escape_bytes:
            raise AssertionError(f"APC length {total_len:,} exceeds limit {self.max_escape_bytes:,}")
        kv: dict[str, str] = {}
        if hdr_bytes:
            for item in hdr_bytes.decode("ascii").split(","):
                if "=" in item:
                    k, v = item.split("=", 1)
                    kv[k] = v

        more = kv.get("m") == "1"
        if self._chunk_hdr is not None:
            self._chunk_payload.extend(payload_b64)
            if more:
                return
            kv = self._chunk_hdr
            payload_b64 = bytes(self._chunk_payload)
            self._chunk_hdr = None
            self._chunk_payload.clear()
        elif more:
            self._chunk_hdr = kv
            self._chunk_payload = bytearray(payload_b64)
            return

        action = kv.get("a", "t")
        if f"a={action}" in self.counts:
            self.counts[f"a={action}"] += 1

        if action == "q":
            return

        if action in ("T", "t"):
            iid = int(kv.get("i", "1"))
            w = int(kv["s"])
            h = int(kv["v"])
            fmt = int(kv.get("f", "32"))
            raw = base64.b64decode(payload_b64) if payload_b64 else b""
            rgba = self._decode_rgba(raw, fmt, w, h, kv.get("o") == "z")
            self.images[iid] = _Image(width=w, height=h, frames={1: rgba}, current_frame=1, placed=(action == "T"))
            if w > 16 and h > 16:
                self.live_id = iid
            self._check_storage()
            if self.record_history and self.live_id == iid:
                img = self.images[iid]
                self.frame_history.append((img.width, img.height, bytes(img.frames[img.current_frame])))

        elif action == "f":
            iid = int(kv["i"])
            if iid not in self.images:
                return
            img = self.images[iid]
            w = int(kv["s"])
            h = int(kv["v"])
            fmt = int(kv.get("f", "32"))
            raw = base64.b64decode(payload_b64) if payload_b64 else b""
            rgba = self._decode_rgba(raw, fmt, w, h, kv.get("o") == "z")
            if "r" not in kv:
                frame_num = max(img.frames) + 1
                img.frames[frame_num] = bytearray(img.width * img.height * 4)
            else:
                frame_num = int(kv["r"])
                if frame_num not in img.frames:
                    img.frames[frame_num] = bytearray(img.width * img.height * 4)
            dst_x = int(kv.get("x", "0"))
            dst_y = int(kv.get("y", "0"))
            dst = img.frames[frame_num]
            row_bytes = w * 4
            for row in range(h):
                if 0 <= dst_y + row < img.height:
                    d_off = ((dst_y + row) * img.width + dst_x) * 4
                    s_off = row * row_bytes
                    dst[d_off : d_off + row_bytes] = rgba[s_off : s_off + row_bytes]
            self._check_storage()
            if self.record_history and self.live_id == iid:
                self.frame_history.append((img.width, img.height, bytes(img.frames[img.current_frame])))

        elif action == "c":
            iid = int(kv["i"])
            img = self.images[iid]
            src_f = int(kv.get("r", "1"))
            dst_f = int(kv.get("c", "1"))
            cw = int(kv.get("w", str(img.width)))
            ch = int(kv.get("h", str(img.height)))
            dst_x = int(kv.get("x", "0"))
            dst_y = int(kv.get("y", "0"))
            src_x = int(kv.get("X", "0"))
            src_y = int(kv.get("Y", "0"))
            if dst_x + cw > img.width or dst_y + ch > img.height:
                raise AssertionError(f"a=c dst OOB: ({dst_x},{dst_y}) {cw}x{ch} in {img.width}x{img.height}")
            if src_x + cw > img.width or src_y + ch > img.height:
                raise AssertionError(f"a=c src OOB: ({src_x},{src_y}) {cw}x{ch} in {img.width}x{img.height}")
            if src_f == dst_f:
                x_ov = max(src_x, dst_x) < min(src_x, dst_x) + cw
                y_ov = max(src_y, dst_y) < min(src_y, dst_y) + ch
                if x_ov and y_ov:
                    raise AssertionError(
                        f"EINVAL a=c r==c overlap: src=({src_x},{src_y}) dst=({dst_x},{dst_y}) {cw}x{ch}"
                    )
            src = img.frames[src_f]
            dst = img.frames[dst_f]
            row_bytes = cw * 4
            for row in range(ch):
                s_off = ((src_y + row) * img.width + src_x) * 4
                d_off = ((dst_y + row) * img.width + dst_x) * 4
                dst[d_off : d_off + row_bytes] = src[s_off : s_off + row_bytes]

        elif action == "a":
            iid = int(kv["i"])
            if iid in self.images and "c" in kv:
                self.images[iid].current_frame = int(kv["c"])
                if self.record_history and self.live_id == iid:
                    img = self.images[iid]
                    self.frame_history.append((img.width, img.height, bytes(img.frames[img.current_frame])))

        elif action == "d":
            if self.live_id is not None and self.live_id in self.images:
                img = self.images[self.live_id]
                self.last_live_frame = (img.width, img.height, bytes(img.frames[img.current_frame]))
            mode = kv.get("d", "a")
            if mode in ("I", "i"):
                iid = int(kv.get("i", "0"))
                self.images.pop(iid, None)
            elif mode in ("a", "A"):
                self.images.clear()


def _decode_png_rgb(path: Path) -> tuple[int, int, bytes]:
    """Minimal stdlib PNG decoder (8-bit RGB/RGBA, filters 0-4) for F10 capture verification."""
    data = path.read_bytes()
    assert data[:8] == b"\x89PNG\r\n\x1a\n", "not a PNG"
    pos = 8
    w = h = color_type = 0
    idat = bytearray()
    while pos < len(data):
        ln = struct.unpack(">I", data[pos : pos + 4])[0]
        ctype = data[pos + 4 : pos + 8]
        chunk = data[pos + 8 : pos + 8 + ln]
        pos += 12 + ln
        if ctype == b"IHDR":
            w, h, bit_depth, color_type = struct.unpack(">IIBB", chunk[:10])
            assert bit_depth == 8 and color_type in (2, 6), f"unsupported PNG ({bit_depth}, {color_type})"
        elif ctype == b"IDAT":
            idat.extend(chunk)
        elif ctype == b"IEND":
            break
    raw = zlib.decompress(bytes(idat))
    bpp = 4 if color_type == 6 else 3
    stride = w * bpp
    out = bytearray(h * stride)
    src_i = 0
    for y in range(h):
        flt = raw[src_i]
        src_i += 1
        row = bytearray(raw[src_i : src_i + stride])
        src_i += stride
        prev_off = (y - 1) * stride
        if flt == 1:
            for i in range(bpp, stride):
                row[i] = (row[i] + row[i - bpp]) & 0xFF
        elif flt == 2 and y > 0:
            for i in range(stride):
                row[i] = (row[i] + out[prev_off + i]) & 0xFF
        elif flt == 3:
            for i in range(stride):
                a = row[i - bpp] if i >= bpp else 0
                b = out[prev_off + i] if y > 0 else 0
                row[i] = (row[i] + ((a + b) >> 1)) & 0xFF
        elif flt == 4:
            for i in range(stride):
                a = row[i - bpp] if i >= bpp else 0
                b = out[prev_off + i] if y > 0 else 0
                c = out[prev_off + i - bpp] if (y > 0 and i >= bpp) else 0
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                row[i] = (row[i] + pr) & 0xFF
        out[y * stride : (y + 1) * stride] = row
    if bpp == 4:
        return w, h, bytes(out)
    rgba = bytearray(w * h * 4)
    rgba[0::4] = out[0::3]
    rgba[1::4] = out[1::3]
    rgba[2::4] = out[2::3]
    rgba[3::4] = b"\xff" * (w * h)
    return w, h, bytes(rgba)


def run_pty_session(
    bin_path: str,
    args: list[str],
    *,
    xtversion: str,
    fb: tuple[int, int],
    env_extra: dict[str, str],
    duration: float = 2.6,
    actions: list[tuple[float, bytes]] | None = None,
    resizes: list[tuple[float, tuple[int, int]]] | None = None,
    answer_af_probe: bool = True,
) -> tuple[int, bytes, float]:
    master, slave = pty.openpty()
    w, h = fb
    cell_w, cell_h = 10, 20
    cols, rows = max(20, w // cell_w), max(10, h // cell_h)
    fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", rows, cols, w, h))

    env = os.environ.copy()
    for k in ("REX_SESSION", "KITTY_WINDOW_ID", "GHOSTTY_RESOURCES_DIR", "WEZTERM_EXECUTABLE", "ITERM_SESSION_ID", "TMUX", "SDL_KITTY_TMUX"):
        env.pop(k, None)
    env.update(
        {
            "SDL_VIDEO_DRIVER": "kitty",
            "SDL_RENDER_DRIVER": "software",
            "SDL_KITTY_ALTSCREEN": "0",
            "SDL_KITTY_MOUSE": "0",
            "SDL_KITTY_TRANSMIT": "zlib",
            "SDL_KITTY_FB_FIXED": f"{w}x{h}",
            "SDL_KITTY_HUD": "0",
            "TERM": "xterm-256color",
        }
    )
    env.update(env_extra)

    p = subprocess.Popen(
        [bin_path] + args,
        stdin=slave,
        stdout=slave,
        stderr=subprocess.PIPE,
        env=env,
        start_new_session=True,
    )
    os.close(slave)

    buf = bytearray()
    t0 = time.monotonic()
    sent_q = False
    pending_actions = list(actions or [])
    pending_resizes = list(resizes or [])
    cur_w, cur_h = w, h

    while True:
        now = time.monotonic()
        elapsed = now - t0
        while pending_actions and elapsed >= pending_actions[0][0]:
            _, payload = pending_actions.pop(0)
            try:
                os.write(master, payload)
            except OSError:
                pass
        while pending_resizes and elapsed >= pending_resizes[0][0]:
            _, (nw, nh) = pending_resizes.pop(0)
            cur_w, cur_h = nw, nh
            nc, nr = max(20, nw // cell_w), max(10, nh // cell_h)
            try:
                fcntl.ioctl(master, termios.TIOCSWINSZ, struct.pack("HHHH", nr, nc, nw, nh))
                os.killpg(os.getpgid(p.pid), signal.SIGWINCH)
            except OSError:
                pass
        if not sent_q and elapsed >= duration:
            try:
                os.write(master, b"q")
            except OSError:
                pass
            sent_q = True
        if elapsed > duration + 4.0:
            p.kill()
            break

        r, _, _ = select.select([master], [], [], 0.015)
        if r:
            try:
                chunk = os.read(master, 65536)
            except OSError:
                break
            if not chunk:
                break
            buf.extend(chunk)
            if b"\x1b[>0q" in chunk:
                os.write(master, f"\x1bP>|{xtversion}\x1b\\\x1b[?62;c".encode())
            if b"\x1b[16t" in chunk:
                os.write(master, f"\x1b[6;{cell_h};{cell_w}t".encode())
            if b"\x1b[14t" in chunk:
                os.write(master, f"\x1b[4;{cur_h};{cur_w}t".encode())
            if b"\x1b[?u" in chunk:
                os.write(master, b"\x1b[?1u")
            for m in re.finditer(rb"a=([qtf])[^;\x1b]*i=(\d+)", chunk):
                act = m.group(1)
                if b"q=2" in m.group(0):
                    continue
                if act == b"f" and not answer_af_probe:
                    continue
                os.write(master, b"\x1b_Gi=" + m.group(2) + b";OK\x1b\\\x1b[?62;c")
            if b"\x1b[c" in chunk:
                os.write(master, b"\x1b[?62;c")
        if p.poll() is not None and not r:
            break

    os.close(master)
    rc = p.wait(timeout=2.0)
    return rc, bytes(buf), max(0.1, time.monotonic() - t0)


def main() -> int:
    if len(sys.argv) < 3:
        print("usage: kitty_e2e_matrix_test.py <repo_root> <sdl_kitty_ask_bin>", file=sys.stderr)
        return 2
    repo_root = Path(sys.argv[1]).resolve()
    ask_bin = sys.argv[2]
    chart_args = ["--chart", "--live", "--chart-type", "area", "--style", "omarchy", "--theme", "omarchy", "Live"]

    # 1. Rex Retina 1788x1186 (10 MB cap -> single-frame disjoint-strip A=C 1F)
    rc, wire, dur = run_pty_session(
        ask_bin,
        chart_args,
        xtversion="rex 0.1.0",
        fb=(1788, 1186),
        env_extra={"REX_SESSION": "session:e2e", "TERM_PROGRAM": "rex", "SDL_KITTY_HUD": "1"},
        duration=2.6,
    )
    assert rc == 0, f"rex-retina rc={rc}"
    v = KittyWireVerifier(storage_limit=10_000_000)
    v.feed(wire)
    mbps = len(wire) / 1024.0 / 1024.0 / dur
    print(f"  [PASS] rex-retina 1788x1186 (10MB cap): {mbps:.2f} MB/s, peak={v.peak_storage/1e6:.2f}MB, counts={v.counts}")
    assert v.counts["a=c"] > 100, f"expected single-frame A=C 1F strips, got {v.counts}"
    assert v.counts["a=a"] == 0, f"1F mode must not emit a=a, got {v.counts}"
    assert mbps < 2.0, f"rex-retina wire rate too high: {mbps:.2f} MB/s"

    # 2. Rex Standard 1080x672 (10 MB cap -> 2-frame ROI A=C +F)
    rc, wire, dur = run_pty_session(
        ask_bin,
        chart_args,
        xtversion="rex 0.1.0",
        fb=(1080, 672),
        env_extra={"REX_SESSION": "session:e2e", "TERM_PROGRAM": "rex"},
        duration=2.4,
    )
    assert rc == 0, f"rex-std rc={rc}"
    v = KittyWireVerifier(storage_limit=10_000_000)
    v.feed(wire)
    mbps = len(wire) / 1024.0 / 1024.0 / dur
    print(f"  [PASS] rex-std    1080x672  (10MB cap): {mbps:.2f} MB/s, peak={v.peak_storage/1e6:.2f}MB, counts={v.counts}")
    assert v.counts["a=c"] > 20 and v.counts["a=a"] > 10, f"expected 2F ROI A=C +F, got {v.counts}"
    assert mbps < 1.2, f"rex-std wire rate too high: {mbps:.2f} MB/s"

    # 3. Ghostty 1.4.0 (1280x720, 320 MB cap)
    rc, wire, dur = run_pty_session(
        ask_bin,
        chart_args,
        xtversion="ghostty 1.4.0",
        fb=(1280, 720),
        env_extra={"TERM_PROGRAM": "ghostty"},
        duration=2.2,
    )
    assert rc == 0, f"ghostty-1.4 rc={rc}"
    v = KittyWireVerifier(storage_limit=320_000_000)
    v.feed(wire)
    mbps = len(wire) / 1024.0 / 1024.0 / dur
    print(f"  [PASS] ghostty1.4 1280x720 (320MB cap): {mbps:.2f} MB/s, counts={v.counts}")
    assert v.counts["a=c"] > 10 and v.counts["a=a"] > 5, f"expected a=c on ghostty 1.4, got {v.counts}"

    # 4. Ghostty 1.3.1 (1280x720, frame_edit=false -> full-frame fallback)
    rc, wire, dur = run_pty_session(
        ask_bin,
        ["--chart", "--style", "aqua", "Static"],
        xtversion="ghostty 1.3.1",
        fb=(1280, 720),
        env_extra={"TERM_PROGRAM": "ghostty"},
        duration=0.9,
        answer_af_probe=False,
    )
    assert rc == 0, f"ghostty-1.3 rc={rc}"
    v = KittyWireVerifier(storage_limit=320_000_000)
    v.feed(wire)
    print(f"  [PASS] ghostty1.3 1280x720 (no a=f):    counts={v.counts}")
    assert v.counts["a=T"] >= 1 or v.counts["a=t"] >= 1

    # 5. Kitty 0.50.0 (256 KiB chunk cap)
    rc, wire, dur = run_pty_session(
        ask_bin,
        chart_args,
        xtversion="kitty(0.50.0)",
        fb=(1280, 720),
        env_extra={"KITTY_WINDOW_ID": "1", "TERM": "xterm-kitty"},
        duration=1.6,
    )
    assert rc == 0, f"kitty-0.50 rc={rc}"
    v = KittyWireVerifier(storage_limit=335_544_320, max_escape_bytes=262_144)
    v.feed(wire)
    print(f"  [PASS] kitty 0.50 1280x720 (256KiB cap): max_apc={v.max_apc_len:,}B, counts={v.counts}")

    # 6. iTerm2 3.7.9 (1 MiB chunk cap)
    rc, wire, dur = run_pty_session(
        ask_bin,
        ["--chart", "--style", "tufte", "Static"],
        xtversion="iTerm2 3.7.9",
        fb=(1280, 720),
        env_extra={"TERM_PROGRAM": "iTerm.app", "TERM_PROGRAM_VERSION": "3.7.9"},
        duration=0.9,
        answer_af_probe=False,
    )
    assert rc == 0, f"iterm2 rc={rc}"
    v = KittyWireVerifier(max_escape_bytes=1_048_576)
    v.feed(wire)
    print(f"  [PASS] iterm2 3.7 1280x720 (1MiB cap):   max_apc={v.max_apc_len:,}B, counts={v.counts}")

    # 7. tmux DCS passthrough (every Kitty APC strictly wrapped in \x1bPtmux;...\x1b\\)
    rc, wire, dur = run_pty_session(
        ask_bin,
        ["--chart", "--style", "omarchy", "--theme", "omarchy", "Tmux"],
        xtversion="ghostty 1.4.0",
        fb=(960, 600),
        env_extra={"TERM_PROGRAM": "ghostty", "SDL_KITTY_TMUX": "1"},
        duration=1.0,
    )
    assert rc == 0, f"tmux rc={rc}"
    v = KittyWireVerifier(expect_tmux=True)
    v.feed(wire)
    print(f"  [PASS] tmux DCS passthrough:            tmux_apcs={v.counts['tmux']}, counts={v.counts}")
    assert v.counts["tmux"] >= 2 and (v.counts["a=T"] >= 1 or v.counts["a=t"] >= 1)

    # 8. End-to-end pixel-exact fidelity: F10 lossless PNG == replayed Kitty terminal framebuffer!
    with tempfile.TemporaryDirectory(prefix="sdlk-e2e-cap-") as cap_dir:
        # Press F10 (\x1b[21~) after chart settles, then quit
        rc, wire, dur = run_pty_session(
            ask_bin,
            ["--chart", "--style", "omarchy", "--theme", "omarchy", "Exact"],
            xtversion="rex 0.1.0",
            fb=(800, 500),
            env_extra={
                "REX_SESSION": "session:e2e",
                "TERM_PROGRAM": "rex",
                "SDL_KITTY_CAPTURE_DIR": cap_dir,
            },
            duration=1.5,
            actions=[(0.7, b"\x1b[21~")],
        )
        assert rc == 0, f"exact-png rc={rc}"
        v = KittyWireVerifier(storage_limit=10_000_000, record_history=True)
        v.feed(wire)
        pngs = sorted(Path(cap_dir).glob("*.png"))
        assert pngs, "F10 lossless capture did not produce a PNG"
        pw, ph, png_rgba = _decode_png_rgb(pngs[0])
        assert v.frame_history, "no live Kitty frames captured on wire"
        best_diff = pw * ph
        for rw, rh, replayed in v.frame_history:
            if (rw, rh) != (pw, ph):
                continue
            if replayed == png_rgba:
                best_diff = 0
                break
            diff_px = 0
            for y in range(ph):
                r0 = y * pw * 4
                r1 = r0 + pw * 4
                if replayed[r0:r1] != png_rgba[r0:r1]:
                    for x in range(pw):
                        o = r0 + x * 4
                        if replayed[o : o + 3] != png_rgba[o : o + 3]:
                            diff_px += 1
            if diff_px < best_diff:
                best_diff = diff_px
        print(
            f"  [PASS] pixel-exact F10 vs wire replay:  {pw}x{ph} "
            f"(100% full-frame {pw*ph:,} px, diff_px={best_diff}, snapshots={len(v.frame_history)})"
        )
        assert best_diff == 0, f"replayed Kitty terminal differed from F10 ground truth by {best_diff} pixels"

    # 9. SIGWINCH rapid resize soak under 10 MB cap
    rc, wire, dur = run_pty_session(
        ask_bin,
        chart_args,
        xtversion="rex 0.1.0",
        fb=(1080, 672),
        env_extra={"REX_SESSION": "session:e2e", "TERM_PROGRAM": "rex"},
        duration=2.4,
        resizes=[(0.7, (1440, 900)), (1.4, (960, 600))],
    )
    assert rc == 0, f"resize-soak rc={rc}"
    v = KittyWireVerifier(storage_limit=10_000_000)
    v.feed(wire)
    print(f"  [PASS] SIGWINCH resize soak (10MB cap): peak={v.peak_storage/1e6:.2f}MB, counts={v.counts}")

    # 10. macOS Swift trackpad helper compile + stdin-EOF lifecycle smoke
    swift_src = repo_root / "tools" / "sdlk-scroll-helper.swift"
    if sys.platform == "darwin" and swift_src.exists() and shutil.which("swiftc"):
        with tempfile.TemporaryDirectory(prefix="sdlk-swift-", dir="/tmp") as tdir:
            helper = Path(tdir) / "sdlk-scroll-helper"
            mod_cache = Path(tdir) / "modcache"
            mod_cache.mkdir()
            subprocess.run(
                [
                    "swiftc",
                    "-O",
                    "-module-cache-path",
                    str(mod_cache),
                    str(swift_src),
                    "-o",
                    str(helper),
                ],
                check=True,
            )
            hp = subprocess.Popen([str(helper)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
            assert hp.stdout is not None and hp.stdin is not None
            r, _, _ = select.select([hp.stdout], [], [], 3.0)
            assert r, "scroll helper did not emit scale line"
            line = hp.stdout.readline().strip()
            assert line.startswith("scale "), f"unexpected helper header: {line!r}"
            hp.stdin.close()
            assert hp.wait(timeout=3.0) == 0, "scroll helper did not exit cleanly on stdin EOF"
            print(f"  [PASS] macOS trackpad helper smoke:     {line} (clean EOF exit)")

    print("kitty_e2e_matrix_test: ALL 10 MULTI-TERMINAL & PIXEL-EXACT ASSERTIONS PASSED")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
