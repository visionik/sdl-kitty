#!/usr/bin/env python3
"""End-to-end automated CLI & headless-PTY tests for sdlk and sdl_kitty_ask.

Uses Python standard library only so it runs cleanly in CI (macOS + Linux + ASan/UBSan).
"""

import fcntl
import glob
import os
import pty
import re
import select
import shutil
import struct
import subprocess
import sys
import tempfile
import termios
import time


def safe_write(fd: int, data: bytes) -> None:
    try:
        os.write(fd, data)
    except OSError:
        pass


def drain_pty(master: int, dur: float) -> None:
    end = time.time() + dur
    while time.time() < end:
        r, _, _ = select.select([master], [], [], 0.015)
        if r:
            try:
                data = os.read(master, 65536)
                if not data:
                    break
                if b"\x1b[>0q" in data:
                    safe_write(master, b"\x1bP>|ghostty 1.1.3\x1b\\\x1b[?62;c")
                if b"\x1b[14t" in data:
                    safe_write(master, b"\x1b[4;1280;1920t")
                if b"\x1b[?u" in data:
                    safe_write(master, b"\x1b[?1u")
                for m in re.finditer(rb"a=q[^;]*i=(\d+)", data):
                    gid = m.group(1)
                    safe_write(master, b"\x1b_Gi=" + gid + b";OK\x1b\\\x1b[?62;c")
            except OSError:
                break


def run_ask_pty(bin_path: str, args: list[str], actions: list[tuple[float, bytes | None]],
                fb: str = "1280x720", theme: str = "tokyo", cap_dir: str | None = None) -> tuple[int, str]:
    master, slave = pty.openpty()
    fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", 40, 120, 1920, 1280))
    env = os.environ.copy()
    env.update({
        "SDL_VIDEO_DRIVER": "kitty",
        "SDL_RENDER_DRIVER": "software",
        "SDL_KITTY_ALTSCREEN": "0",
        "SDL_KITTY_MOUSE": "0",
        "SDL_KITTY_TRANSMIT": "zlib",
        "SDL_KITTY_FB_FIXED": fb,
        "SDL_KITTY_ASK_THEME": theme,
        "TERM": "xterm-ghostty",
    })
    if cap_dir:
        env["SDL_KITTY_CAPTURE_DIR"] = cap_dir

    p = subprocess.Popen(
        [bin_path] + args,
        stdin=slave,
        stdout=slave,
        stderr=subprocess.PIPE,
        env=env,
        start_new_session=True,
    )
    os.close(slave)

    drain_pty(master, 0.40)
    for delay, data in actions:
        if data:
            safe_write(master, data)
        drain_pty(master, delay)
        if p.poll() is not None:
            break
    if p.poll() is None:
        drain_pty(master, 0.35)
    try:
        p.wait(timeout=3.0)
    except subprocess.TimeoutExpired:
        p.kill()
        p.wait()
    err = p.stderr.read().decode("utf-8", errors="replace") if p.stderr else ""
    os.close(master)
    return p.returncode, err


def test_sdlk_cli(repo_root: str) -> None:
    sdlk = os.path.join(repo_root, "scripts", "sdlk")
    # Syntax check with system bash (including macOS bash 3.2)
    subprocess.run(["bash", "-n", sdlk], check=True)

    ver = subprocess.run([sdlk, "--version"], capture_output=True, text=True, check=True)
    assert ver.stdout.strip().startswith("sdlk "), f"bad --version: {ver.stdout!r}"

    hlp = subprocess.run([sdlk, "--help"], capture_output=True, text=True, check=True)
    assert "sdlk ask" in hlp.stdout and "sdlk progress" in hlp.stdout

    demos = subprocess.run([sdlk, "demo", "--list"], capture_output=True, text=True, check=True)
    assert "fireworks" in demos.stdout

    roms = subprocess.run([sdlk, "mame-roms", "--list"], capture_output=True, text=True, check=True)
    assert "robby" in roms.stdout and "gridlee" in roms.stdout

    # Plain-TTY progress fallback (no Kitty TTY)
    env = os.environ.copy()
    env["SDLK_NO_GUI_PROMPT"] = "1"
    prog = subprocess.run(
        [sdlk, "progress", "Plain test"],
        input="title Building\nlog ✓ Step 1\ndone All good\n",
        capture_output=True,
        text=True,
        env=env,
        check=True,
    )
    assert "Step 1" in prog.stdout and "All good" in prog.stdout

    # Classic ROM metadata resolution check (bash 3.2 safe — no `source <(...)`)
    tmp_src = tempfile.NamedTemporaryFile(mode="w", suffix=".sh", delete=False)
    try:
        with open(sdlk, "r", encoding="utf-8") as fp:
            lines = fp.readlines()
        tmp_src.writelines(lines[:-1])
        tmp_src.close()
        meta_out = subprocess.run(
            ["bash", "-c",
             f'. "{tmp_src.name}" && echo "$(rom_title mslug)|$(rom_meta mslug)|$(rom_title 1942)|$(rom_title galaga)"'],
            capture_output=True, text=True, check=True
        )
    finally:
        os.unlink(tmp_src.name)
    assert meta_out.stdout.strip() == "Metal Slug|1996 Nazca / SNK (Neo Geo)|1942|Galaga", \
        f"unexpected classic ROM metadata: {meta_out.stdout!r}"

    # Wave 2 subcommands help & spin fallback
    for sub in ("confirm", "input", "slider", "spin", "gum"):
        h = subprocess.run([sdlk, sub, "--help"], capture_output=True, text=True, check=True)
        assert sub in h.stdout.lower(), f"missing help for sdlk {sub}"

    sp = subprocess.run(
        [sdlk, "spin", "--title", "Testing", "--show-output", "--", "sh", "-c", "echo spin_ok"],
        capture_output=True, text=True, env=env, check=True
    )
    assert "spin_ok" in sp.stdout, f"spin fallback failed: {sp.stdout!r}"


def test_ask_and_progress(repo_root: str, bin_path: str) -> None:
    tmp = tempfile.mkdtemp(prefix="sdlk-widgets-test-")
    try:
        # 1. Single-select: Down -> index 1 -> Enter -> rc == 1
        rc, err = run_ask_pty(bin_path, ["Pick one?", "Alpha|First", "Beta|Second", "Gamma|Third"], [
            (0.12, b"\x1b[B"),
            (0.15, b"\x1b[13u"),
        ])
        assert rc == 1, f"single-select expected rc=1, got {rc} (stderr={err!r})"

        # 2. Esc cancels -> rc == 255
        rc, err = run_ask_pty(bin_path, ["Cancel?", "A", "B"], [
            (0.15, b"\x1b[27u"),
        ])
        assert rc == 255, f"cancel expected rc=255, got {rc} (stderr={err!r})"

        # 3. Multi-select bitmask: keys '1' and '3' -> bitmask 1 | 4 = 5
        rc, err = run_ask_pty(bin_path, ["--multi", "Pick two?", "One", "Two", "Three"], [
            (0.10, b"1"),
            (0.10, b"3"),
            (0.15, b"\x1b[13u"),
        ])
        assert rc == 5, f"multi bitmask expected 5, got {rc} (stderr={err!r})"

        # 4. Tabbed --out FILE + '/' fuzzy search (verifies '/' doesn't pollute query)
        out_file = os.path.join(tmp, "out.txt")
        rc, err = run_ask_pty(bin_path, [
            "--out", out_file, "--subtitle", "Arcade picker",
            "Games",
            "--tab", "MAME",
            "Metal Slug|1996 SNK",
            "1942|1984 Capcom",
            "Galaga|1981 Namco",
            "--tab", "Demos",
            "fireworks|Night lake",
        ], [
            (0.10, b"/"),
            (0.12, b"gal"),
            (0.15, b"\x1b[13u"),
        ])
        assert rc == 0, f"tabbed fuzzy expected rc=0, got {rc} (stderr={err!r})"
        chosen = open(out_file).read().strip()
        assert chosen == "2", f"expected Galaga index '2', got {chosen!r}"

        # 5. Static-frame F10 PNG capture (must succeed even with zero animation!)
        cap_dir = os.path.join(tmp, "caps")
        os.makedirs(cap_dir, exist_ok=True)
        lake_png = os.path.join(repo_root, "examples", "assets", "lake_night.png")
        rc, err = run_ask_pty(bin_path, [
            "--out", out_file, "Static F10",
            f"fireworks|Night lake|{lake_png}",
            "imgui|Dear ImGui",
        ], [
            (0.40, None),            # let preview fade finish completely (static frame)
            (0.30, b"\x1b[21~"),     # F10 on static frame
            (0.15, b"\x1b[27u"),     # Esc
        ], cap_dir=cap_dir)
        assert rc == 255, f"static F10 expected cancel rc=255, got {rc}"
        pngs = glob.glob(os.path.join(cap_dir, "*.png"))
        assert len(pngs) == 1, f"expected 1 PNG from static-frame F10, got {pngs}"
        with open(pngs[0], "rb") as fp:
            hdr = fp.read(8)
        assert hdr == b"\x89PNG\r\n\x1a\n", f"invalid PNG signature: {hdr!r}"
        assert os.path.getsize(pngs[0]) > 8192, "captured PNG suspiciously small"

        # 6. Progress FIFO feed -> done (rc=0)
        fifo = os.path.join(tmp, "feed_ok")
        os.mkfifo(fifo)
        master, slave = pty.openpty()
        fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", 40, 120, 1920, 1280))
        env = os.environ.copy()
        env.update({
            "SDL_VIDEO_DRIVER": "kitty", "SDL_RENDER_DRIVER": "software",
            "SDL_KITTY_ALTSCREEN": "0", "SDL_KITTY_MOUSE": "0",
            "SDL_KITTY_TRANSMIT": "zlib", "SDL_KITTY_FB_FIXED": "1280x720",
            "TERM": "xterm-ghostty",
        })
        p = subprocess.Popen(
            [bin_path, "--progress", "--feed", fifo, "Downloading"],
            stdin=slave, stdout=slave, stderr=subprocess.PIPE, env=env, start_new_session=True,
        )
        os.close(slave)
        drain_pty(master, 0.35)
        wf = open(fifo, "w", buffering=1)
        wf.write("25 Downloading...\nsub 50 gridlee.zip\nrate 4.2 MB/s\nlog ✓ Verified\ndone All done\n")
        wf.close()
        drain_pty(master, 0.30)
        p.wait(timeout=3.0)
        os.close(master)
        assert p.returncode == 0, f"progress done expected rc=0, got {p.returncode}"

        # 7. Progress FIFO feed -> error (rc=1)
        fifo_err = os.path.join(tmp, "feed_err")
        os.mkfifo(fifo_err)
        master, slave = pty.openpty()
        fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", 40, 120, 1920, 1280))
        p = subprocess.Popen(
            [bin_path, "--progress", "--feed", fifo_err, "Failing"],
            stdin=slave, stdout=slave, stderr=subprocess.PIPE, env=env, start_new_session=True,
        )
        os.close(slave)
        drain_pty(master, 0.35)
        wf = open(fifo_err, "w", buffering=1)
        wf.write("log ✗ Checksum mismatch\nerror Failed\n")
        wf.close()
        drain_pty(master, 0.30)
        p.wait(timeout=3.0)
        os.close(master)
        assert p.returncode == 1, f"progress error expected rc=1, got {p.returncode}"

        # 8. Confirm modal (yes=0, no=1, esc=255)
        rc, err = run_ask_pty(bin_path, ["--confirm", "--affirmative", "Go", "--negative", "Stop", "Proceed?"], [
            (0.15, b"\x1b[13u"),
        ], fb="1152x448")
        assert rc == 0, f"confirm yes expected 0, got {rc} ({err!r})"
        rc, err = run_ask_pty(bin_path, ["--confirm", "Proceed?"], [
            (0.15, b"n"),
        ], fb="1152x448")
        assert rc == 1, f"confirm no expected 1, got {rc} ({err!r})"
        rc, err = run_ask_pty(bin_path, ["--confirm", "Proceed?"], [
            (0.15, b"\x1b[27u"),
        ], fb="1152x448")
        assert rc == 255, f"confirm cancel expected 255, got {rc} ({err!r})"

        # 9. Input card + --password mode
        inp_file = os.path.join(tmp, "inp.txt")
        rc, err = run_ask_pty(bin_path, ["--input", "--password", "--out", inp_file, "Secret"], [
            (0.15, b"hunter2"),
            (0.15, b"\x1b[13u"),
        ], fb="1152x448")
        assert rc == 0 and open(inp_file).read().strip() == "hunter2", f"input password failed: rc={rc}"

        # 10. Slider card (+5 step -> 70)
        sl_file = os.path.join(tmp, "sl.txt")
        rc, err = run_ask_pty(bin_path, [
            "--slider", "--out", sl_file, "--min", "0", "--max", "100", "--step", "5", "--value", "65", "Quality"
        ], [
            (0.10, b"\x1b[C"),
            (0.15, b"\x1b[13u"),
        ], fb="1152x448")
        assert rc == 0 and open(sl_file).read().strip() == "70", f"slider failed: rc={rc}"

        # 11. Ask --filter --print
        fp_file = os.path.join(tmp, "fp.txt")
        rc, err = run_ask_pty(bin_path, [
            "--filter", "--print", "--out", fp_file, "Pick",
            "Metal Slug|1996 SNK", "1942|1984 Capcom", "Galaga|1981 Namco"
        ], [
            (0.15, b"gal"),
            (0.15, b"\x1b[13u"),
        ])
        assert rc == 0 and open(fp_file).read().strip() == "Galaga", f"filter --print failed: rc={rc}"

        # 12. Indeterminate spin progress -> done (rc=0)
        fifo_spin = os.path.join(tmp, "feed_spin")
        os.mkfifo(fifo_spin)
        master, slave = pty.openpty()
        fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", 40, 120, 1920, 1280))
        p = subprocess.Popen(
            [bin_path, "--progress", "--indeterminate", "--feed", fifo_spin, "Spinning"],
            stdin=slave, stdout=slave, stderr=subprocess.PIPE, env=env, start_new_session=True,
        )
        os.close(slave)
        drain_pty(master, 0.35)
        wf = open(fifo_spin, "w", buffering=1)
        wf.write("0 Working...\nlog → Step A\ndone Finished\n")
        wf.close()
        drain_pty(master, 0.30)
        p.wait(timeout=3.0)
        os.close(master)
        assert p.returncode == 0, f"indeterminate spin expected rc=0, got {p.returncode}"
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def main() -> int:
    if len(sys.argv) < 3:
        print(f"Usage: {sys.argv[0]} <repo_root> <sdl_kitty_ask_bin>", file=sys.stderr)
        return 2
    repo_root, bin_path = sys.argv[1], sys.argv[2]
    test_sdlk_cli(repo_root)
    test_ask_and_progress(repo_root, bin_path)
    print("kitty_sdlk_widgets_test: all 8 CLI + PTY widget assertions passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
