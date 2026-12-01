#!/usr/bin/env python3
"""End-to-end automated CLI & headless-PTY tests for sdlk and sdl_kitty_ask.

Uses Python standard library only so it runs cleanly in CI (macOS + Linux + ASan/UBSan).
"""

import fcntl
import glob
import json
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

        # 8. Live Ctrl+T theme switch + Ctrl+S env.sh persistence + PageDown (+5)
        opts_many = [f"Game {i}|198{i % 10} Arcade" for i in range(1, 13)]
        out_theme = os.path.join(tmp, "theme_out.txt")
        cfg_save = os.path.join(tmp, "saved_env.sh")
        open(cfg_save, "w").write('export MAME_ROMPATH="/tmp/preserved"\n')
        old_cfg_env = os.environ.get("SDLK_CONFIG_FILE")
        os.environ["SDLK_CONFIG_FILE"] = cfg_save
        try:
            rc, err = run_ask_pty(
                bin_path,
                ["--out", out_theme, "Theme test"] + opts_many,
                [(0.15, b"\x1b[6~"), (0.18, b"\x1b[116;5u"), (0.18, b"\x1b[115;5u"), (0.20, b"\r")],
            )
        finally:
            if old_cfg_env is None:
                os.environ.pop("SDLK_CONFIG_FILE", None)
            else:
                os.environ["SDLK_CONFIG_FILE"] = old_cfg_env
        assert rc == 0, f"Ctrl+T/Ctrl+S/PageDown failed: rc={rc} err={err}"
        assert open(out_theme).read().strip() == "5", open(out_theme).read()
        saved_txt = open(cfg_save).read()
        assert 'export MAME_ROMPATH="/tmp/preserved"' in saved_txt, saved_txt
        assert 'export SDL_KITTY_ASK_THEME="catppuccin"' in saved_txt, saved_txt

        # 9. Native C++ --probe-caps on live controlling PTY
        master, slave = pty.openpty()
        def _ctty():
            os.setsid()
            fcntl.ioctl(slave, termios.TIOCSCTTY, 0)
        p_cap = subprocess.Popen(
            [bin_path, "--probe-caps"],
            stdin=slave, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
            preexec_fn=_ctty,
        )
        os.close(slave)
        pbuf = b""
        replied = False
        t_end = time.time() + 2.5
        while p_cap.poll() is None and time.time() < t_end:
            r, _, _ = select.select([master], [], [], 0.02)
            if r:
                try:
                    chunk = os.read(master, 4096)
                except OSError:
                    break
                pbuf += chunk
                if not replied and b"a=q" in pbuf and b"\x1b[?u" in pbuf:
                    replied = True
                    safe_write(master, b"\x1b_Gi=31;OK\x1b\\\x1b[?1u\x1b[?62;c")
        cap_out, _ = p_cap.communicate(timeout=3.0)
        os.close(master)
        assert p_cap.returncode == 0 and cap_out.decode().strip() == "gfx=1 kb=1", cap_out

        # 10. Pipe-friendly `sdlk ask --print` reading options from stdin over live CTTY
        sdlk = os.path.join(repo_root, "scripts", "sdlk")
        master, slave = pty.openpty()
        fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", 32, 100, 1280, 720))
        def _ctty_pipe():
            os.setsid()
            fcntl.ioctl(slave, termios.TIOCSCTTY, 0)
        p_pipe = subprocess.Popen(
            [sdlk, "ask", "--print", "Pick branch"],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
            env=env, preexec_fn=_ctty_pipe, pass_fds=(slave,),
        )
        os.close(slave)
        p_pipe.stdin.write(b"main|Prod\nfeat/sdlk-accretive|Bets\nfeat/gum-drop-in|Wave2\n")
        p_pipe.stdin.close()
        p_pipe.stdin = None
        drain_pty(master, 0.50)
        safe_write(master, b"\x1b[B")
        drain_pty(master, 0.20)
        safe_write(master, b"\r")
        drain_pty(master, 0.30)
        pipe_out, pipe_err = p_pipe.communicate(timeout=3.0)
        os.close(master)
        assert p_pipe.returncode == 0 and pipe_out.decode().strip() == "feat/sdlk-accretive", (
            p_pipe.returncode, pipe_out, pipe_err
        )

        # 11. --filter (immediate fuzzy search) & --default (pre-selected label)
        rc_flt, err_flt = run_ask_pty(
            bin_path, ["--filter", "Pick", "1942", "Galaga", "Metal Slug"],
            [(0.18, b"ms"), (0.20, b"\r")],
        )
        assert rc_flt == 2, f"--filter expected rc=2, got {rc_flt}: {err_flt}"

        rc_def, err_def = run_ask_pty(
            bin_path, ["--default", "Galaga", "Pick", "1942", "Galaga", "Metal Slug"],
            [(0.20, b"\r")],
        )
        assert rc_def == 1, f"--default expected rc=1, got {rc_def}: {err_def}"

        # 12. Plain-TTY fallback for `sdlk ask --print` outside Kitty (SDLK_NO_GUI_PROMPT=1)
        master, slave = pty.openpty()
        def _ctty_plain():
            os.setsid()
            fcntl.ioctl(slave, termios.TIOCSCTTY, 0)
        p_plain = subprocess.Popen(
            [sdlk, "ask", "--print", "Pick one"],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
            env={**os.environ, "SDLK_NO_GUI_PROMPT": "1", "TERM": "xterm-256color"},
            preexec_fn=_ctty_plain, pass_fds=(slave,),
        )
        os.close(slave)
        p_plain.stdin.write(b"Alpha|First\nBeta|Second\nGamma|Third\n")
        p_plain.stdin.close()
        p_plain.stdin = None
        tty_buf = b""
        sent_choice = False
        t_dead = time.time() + 2.5
        while time.time() < t_dead and p_plain.poll() is None:
            r, _, _ = select.select([master], [], [], 0.03)
            if r:
                try:
                    tty_buf += os.read(master, 4096)
                except OSError:
                    break
                if not sent_choice and b"Choice" in tty_buf:
                    safe_write(master, b"2\n")
                    sent_choice = True
        plain_out, plain_err = p_plain.communicate(timeout=3.0)
        os.close(master)
        assert p_plain.returncode == 0 and plain_out.decode().strip() == "Beta", (
            p_plain.returncode, plain_out, plain_err
        )

        # 13. Structured `sdlk ask --json` (Kitty confirm + plain-TTY cancel)
        master, slave = pty.openpty()
        fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", 32, 100, 1280, 720))
        def _ctty_json():
            os.setsid()
            fcntl.ioctl(slave, termios.TIOCSCTTY, 0)
        p_j = subprocess.Popen(
            [sdlk, "ask", "--json", "Deploy?", "Staging|us-west", "Prod|us-east"],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
            env=env, preexec_fn=_ctty_json, pass_fds=(slave,),
        )
        os.close(slave)
        p_j.stdin.close()
        p_j.stdin = None
        drain_pty(master, 0.50)
        safe_write(master, b"\x1b[B")
        drain_pty(master, 0.20)
        safe_write(master, b"\r")
        drain_pty(master, 0.30)
        j_out, j_err = p_j.communicate(timeout=3.0)
        os.close(master)
        j_val = json.loads(j_out.decode())
        assert p_j.returncode == 0 and j_val == {
            "cancelled": False, "indices": [1], "selected": ["Prod"],
            "items": [{"index": 1, "label": "Prod", "subtitle": "us-east"}],
        }, (p_j.returncode, j_val, j_err)

        master, slave = pty.openpty()
        def _ctty_jc():
            os.setsid()
            fcntl.ioctl(slave, termios.TIOCSCTTY, 0)
        p_jc = subprocess.Popen(
            [sdlk, "ask", "--json", "Pick?", "One|1st", "Two|2nd"],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
            env={**os.environ, "SDLK_NO_GUI_PROMPT": "1", "TERM": "xterm-256color"},
            preexec_fn=_ctty_jc, pass_fds=(slave,),
        )
        os.close(slave)
        p_jc.stdin.close()
        p_jc.stdin = None
        jc_buf = b""
        sent_q = False
        t_jc = time.time() + 2.5
        while time.time() < t_jc and p_jc.poll() is None:
            r, _, _ = select.select([master], [], [], 0.03)
            if r:
                try:
                    jc_buf += os.read(master, 4096)
                except OSError:
                    break
                if not sent_q and b"Choice" in jc_buf:
                    safe_write(master, b"q\n")
                    sent_q = True
        jc_out, _ = p_jc.communicate(timeout=3.0)
        os.close(master)
        assert p_jc.returncode == 255 and json.loads(jc_out.decode()) == {
            "cancelled": True, "indices": [], "selected": [], "items": [],
        }, (p_jc.returncode, jc_out)

        # 14. Indeterminate sliding comet bar -> seamless determinate handoff + 600-line culled log burst
        fifo2 = os.path.join(tmp, "comet.fifo")
        os.mkfifo(fifo2)
        cap2 = os.path.join(tmp, "cap2")
        os.makedirs(cap2)
        master, slave = pty.openpty()
        fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", 40, 120, 1920, 1280))
        p_ind = subprocess.Popen(
            [bin_path, "--progress", "--indeterminate", "--feed", fifo2, "Comet & 600-line Burst"],
            stdin=slave, stdout=slave, stderr=subprocess.PIPE,
            env={**env, "SDL_KITTY_CAPTURE_DIR": cap2}, start_new_session=True,
        )
        os.close(slave)
        fw_fd = None
        t_open = time.time() + 4.0
        while fw_fd is None and time.time() < t_open:
            drain_pty(master, 0.04)
            try:
                fw_fd = os.open(fifo2, os.O_WRONLY | os.O_NONBLOCK)
            except OSError:
                pass
        assert fw_fd is not None, "indeterminate FIFO never opened"
        fl = fcntl.fcntl(fw_fd, fcntl.F_GETFL)
        fcntl.fcntl(fw_fd, fcntl.F_SETFL, fl & ~os.O_NONBLOCK)
        with os.fdopen(fw_fd, "w", buffering=1) as fw:
            fw.write("indeterminate Configuring...\nlog -> Starting\n")
            drain_pty(master, 0.25)
            safe_write(master, b"\x1b[21~")  # F10 capture during comet sweep
            drain_pty(master, 0.20)
            fw.write("65 Streaming 600 build lines...\n")
            for c in range(12):
                fw.write("".join(f"log ✓ Built unit_{c*50+i:04d}.o\n" for i in range(50)))
                drain_pty(master, 0.015)
            fw.write("done All 600 built\n")
        drain_pty(master, 0.35)
        rc_ind = p_ind.wait(timeout=4.0)
        os.close(master)
        assert rc_ind == 0 and len(glob.glob(os.path.join(cap2, "*.png"))) >= 1, rc_ind

        # 15. `sdlk progress "Title" -- <cmd...>` wrapper (plain fallback + Kitty PTY, rc=0 & non-zero rc)
        r_wp0 = subprocess.run(
            [sdlk, "progress", "Plain Wrap", "--", "sh", "-c", "echo wrapped-plain-ok"],
            capture_output=True, text=True,
            env={**os.environ, "SDLK_NO_GUI_PROMPT": "1"},
        )
        assert r_wp0.returncode == 0 and r_wp0.stdout.strip() == "wrapped-plain-ok", (r_wp0.returncode, r_wp0.stdout)
        r_wp7 = subprocess.run(
            [sdlk, "progress", "Plain Fail", "--", "sh", "-c", "exit 7"],
            capture_output=True, text=True,
            env={**os.environ, "SDLK_NO_GUI_PROMPT": "1"},
        )
        assert r_wp7.returncode == 7, r_wp7.returncode

        for wrap_cmd, expect_rc in [
            ("printf '[ 40%%] Compiling\\n[100%%] Built target demo\\n'", 0),
            ("printf '[1/2] Step 1\\nerror: failed step\\n'; exit 5", 5),
        ]:
            master, slave = pty.openpty()
            fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", 40, 120, 1920, 1280))
            def _ctty_wrap():
                os.setsid()
                fcntl.ioctl(slave, termios.TIOCSCTTY, 0)
            p_w = subprocess.Popen(
                [sdlk, "progress", "--auto-close", "120", "Wrap Test", "--", "sh", "-c", wrap_cmd],
                stdin=slave, stdout=slave, stderr=slave,
                env={**env, "KITTY_WINDOW_ID": "1"},
                preexec_fn=_ctty_wrap, pass_fds=(slave,),
            )
            os.close(slave)
            t_w = time.time() + 6.0
            while p_w.poll() is None and time.time() < t_w:
                drain_pty(master, 0.04)
            rc_w = p_w.wait(timeout=3.0)
            os.close(master)
            assert rc_w == expect_rc, (wrap_cmd, rc_w, expect_rc)

        # 16. `--multi` Ctrl+A (select all visible) + Ctrl+D (clear all) + `--filter` bare-Esc cancel
        rc_m1, _ = run_ask_pty(
            bin_path, ["--multi", "All?", "Alpha", "Beta", "Gamma", "Delta"],
            [(0.12, b"\x1b[97;5u"), (0.18, b"\r")],
        )
        assert rc_m1 == 15, f"Ctrl+A expected 15, got {rc_m1}"
        rc_m2, _ = run_ask_pty(
            bin_path, ["--multi", "Clear?", "Alpha", "Beta", "Gamma", "Delta"],
            [(0.12, b"\x1b[97;5u"), (0.12, b"\x1b[100;5u"), (0.12, b"\x1b[B"), (0.12, b" "), (0.18, b"\r")],
        )
        assert rc_m2 == 2, f"Ctrl+A/Ctrl+D expected 2, got {rc_m2}"
        rc_m3, _ = run_ask_pty(
            bin_path, ["--multi", "--filter", "FilteredAll?", "Alpha", "Beto", "Gamma", "Delta"],
            [(0.12, b"a"), (0.12, b"\x1b[97;5u"), (0.18, b"\r")],
        )
        assert rc_m3 == 13, f"Filtered Ctrl+A expected 13, got {rc_m3}"
        rc_esc, _ = run_ask_pty(
            bin_path, ["--filter", "EscIdle?", "Alpha", "Beta"],
            [(0.20, b"\x1b")],
        )
        assert rc_esc == 255, f"--filter bare Esc expected 255, got {rc_esc}"

        # 17. Progress keyboard log scrolling (PageUp pauses auto-follow, Shift+G resumes)
        fifo3 = os.path.join(tmp, "scroll.fifo")
        os.mkfifo(fifo3)
        master, slave = pty.openpty()
        fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", 40, 120, 1920, 1280))
        p_sc = subprocess.Popen(
            [bin_path, "--progress", "--feed", fifo3, "Scroll Lock Test"],
            stdin=slave, stdout=slave, stderr=subprocess.PIPE,
            env=env, start_new_session=True,
        )
        os.close(slave)
        fw_fd = None
        t_open = time.time() + 4.0
        while fw_fd is None and time.time() < t_open:
            drain_pty(master, 0.04)
            try:
                fw_fd = os.open(fifo3, os.O_WRONLY | os.O_NONBLOCK)
            except OSError:
                pass
        assert fw_fd is not None, "scroll FIFO never opened"
        fl = fcntl.fcntl(fw_fd, fcntl.F_GETFL)
        fcntl.fcntl(fw_fd, fcntl.F_SETFL, fl & ~os.O_NONBLOCK)
        with os.fdopen(fw_fd, "w", buffering=1) as fw:
            fw.write("50 Running...\n" + "".join(f"log -> Line {i}\n" for i in range(45)))
            drain_pty(master, 0.18)
            safe_write(master, b"\x1b[5~\x1b[5~")  # PageUp x2 (pause auto-follow)
            drain_pty(master, 0.15)
            fw.write("log ✓ Streamed while paused\n")
            drain_pty(master, 0.12)
            safe_write(master, b"G")  # Resume auto-follow
            drain_pty(master, 0.12)
            fw.write("done Scroll test complete\n")
        drain_pty(master, 0.30)
        rc_sc = p_sc.wait(timeout=4.0)
        os.close(master)
        assert rc_sc == 0, f"progress scroll test expected 0, got {rc_sc}"

        # 18. `sdlk confirm` (plain-TTY [Y/n] & [y/N] fallback + live Kitty GUI Y/N instant keys + --json)
        for c_args, c_reply, c_rc, c_ans in [
            (["--json", "Deploy?"], b"\n", 0, "yes"),
            (["--default", "no", "--json", "Purge?"], b"\n", 1, "no"),
            (["--json", "Cancel?"], b"q\n", 255, None),
        ]:
            master, slave = pty.openpty()
            def _ctty_cp():
                os.setsid()
                fcntl.ioctl(slave, termios.TIOCSCTTY, 0)
            p_cp = subprocess.Popen(
                [sdlk, "confirm"] + c_args,
                stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                env={**os.environ, "SDLK_NO_GUI_PROMPT": "1", "TERM": "xterm-256color"},
                preexec_fn=_ctty_cp, pass_fds=(slave,),
            )
            os.close(slave)
            p_cp.stdin.close()
            p_cp.stdin = None
            cbuf = b""
            csent = False
            t_cp = time.time() + 2.5
            while time.time() < t_cp and p_cp.poll() is None:
                r, _, _ = select.select([master], [], [], 0.02)
                if r:
                    try: cbuf += os.read(master, 4096)
                    except OSError: break
                    if not csent and (b"[Y/n]" in cbuf or b"[y/N]" in cbuf):
                        safe_write(master, c_reply)
                        csent = True
            cout, _ = p_cp.communicate(timeout=3.0)
            os.close(master)
            assert p_cp.returncode == c_rc and json.loads(cout.decode())["answer"] == c_ans, (c_args, p_cp.returncode, cout)

        for k_args, k_key, k_rc, k_ans in [
            (["--default", "no", "--json", "Purge?"], b"y", 0, "yes"),
            (["--json", "Continue?"], b"n", 1, "no"),
        ]:
            master, slave = pty.openpty()
            fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", 32, 100, 1280, 720))
            def _ctty_ck():
                os.setsid()
                fcntl.ioctl(slave, termios.TIOCSCTTY, 0)
            p_ck = subprocess.Popen(
                [sdlk, "confirm"] + k_args,
                stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                env={**env, "KITTY_WINDOW_ID": "1"},
                preexec_fn=_ctty_ck, pass_fds=(slave,),
            )
            os.close(slave)
            p_ck.stdin.close()
            p_ck.stdin = None
            drain_pty(master, 0.40)
            safe_write(master, k_key)
            drain_pty(master, 0.25)
            kout, _ = p_ck.communicate(timeout=3.0)
            os.close(master)
            assert p_ck.returncode == k_rc and json.loads(kout.decode())["answer"] == k_ans, (k_args, p_ck.returncode, kout)

        # 19. `--multi --limit N --selected A,B` cap enforcement (Space & Ctrl+A) + `sdlk ask --json`
        rc_lim1, _ = run_ask_pty(
            bin_path, ["--multi", "--limit", "2", "--selected", "Alpha,Gamma", "Max 2", "Alpha", "Beta", "Gamma", "Delta"],
            [(0.12, b"\x1b[B"), (0.12, b" "), (0.18, b"\r")],
        )
        assert rc_lim1 == 5, f"--limit 2 Space cap expected 5, got {rc_lim1}"
        rc_lim2, _ = run_ask_pty(
            bin_path, ["--multi", "--limit", "2", "Ctrl+A cap", "Alpha", "Beta", "Gamma", "Delta"],
            [(0.15, b"\x1b[97;5u"), (0.18, b"\r")],
        )
        assert rc_lim2 == 3, f"--limit 2 Ctrl+A cap expected 3, got {rc_lim2}"

        master, slave = pty.openpty()
        fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", 32, 100, 1280, 720))
        def _ctty_sel():
            os.setsid()
            fcntl.ioctl(slave, termios.TIOCSCTTY, 0)
        p_sel = subprocess.Popen(
            [sdlk, "ask", "--multi", "--limit", "2", "--selected", "0,2", "--json",
             "Preselected?", "Alpha|1st", "Beta|2nd", "Gamma|3rd"],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
            env={**env, "KITTY_WINDOW_ID": "1"},
            preexec_fn=_ctty_sel, pass_fds=(slave,),
        )
        os.close(slave)
        p_sel.stdin.close()
        p_sel.stdin = None
        drain_pty(master, 0.45)
        safe_write(master, b"\r")
        drain_pty(master, 0.25)
        sel_out, _ = p_sel.communicate(timeout=3.0)
        os.close(master)
        sel_j = json.loads(sel_out.decode())
        assert p_sel.returncode == 0 and sel_j["indices"] == [0, 2] and sel_j["selected"] == ["Alpha", "Gamma"], (p_sel.returncode, sel_j)

        # 20. Confirm modal (yes=0, no=1, esc=255)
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

        # 21. Input card + --password mode
        inp_file = os.path.join(tmp, "inp.txt")
        rc, err = run_ask_pty(bin_path, ["--input", "--password", "--out", inp_file, "Secret"], [
            (0.15, b"hunter2"),
            (0.15, b"\x1b[13u"),
        ], fb="1152x448")
        assert rc == 0 and open(inp_file).read().strip() == "hunter2", f"input password failed: rc={rc}"

        # 22. Slider card (+5 step -> 70)
        sl_file = os.path.join(tmp, "sl.txt")
        rc, err = run_ask_pty(bin_path, [
            "--slider", "--out", sl_file, "--min", "0", "--max", "100", "--step", "5", "--value", "65", "Quality"
        ], [
            (0.10, b"\x1b[C"),
            (0.15, b"\x1b[13u"),
        ], fb="1152x448")
        assert rc == 0 and open(sl_file).read().strip() == "70", f"slider failed: rc={rc}"

        # 23. Ask --filter --print
        fp_file = os.path.join(tmp, "fp.txt")
        rc, err = run_ask_pty(bin_path, [
            "--filter", "--print", "--out", fp_file, "Pick",
            "Metal Slug|1996 SNK", "1942|1984 Capcom", "Galaga|1981 Namco"
        ], [
            (0.15, b"gal"),
            (0.15, b"\x1b[13u"),
        ])
        assert rc == 0 and open(fp_file).read().strip() == "Galaga", f"filter --print failed: rc={rc}"

        # 24. Indeterminate spin progress -> done (rc=0)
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


def test_accretive_cli(repo_root: str) -> None:
    sdlk = os.path.join(repo_root, "scripts", "sdlk")

    # 10. Structured --json outputs + fixes[] + run --timeout + AX introspection (styles/facts/schema/version)
    doc = json.loads(subprocess.check_output([sdlk, "doctor", "--json"], text=True))
    assert doc["lib_sdl3"]["ok"] is True and isinstance(doc["fixes"], list), doc
    assert "tmux" in doc["terminal"] and "split_backend" in doc["terminal"], doc["terminal"]

    styles_j = json.loads(subprocess.check_output([sdlk, "styles", "--json"], text=True))
    assert len(styles_j["styles"]) == 20 and len(styles_j["themes"]) == 6, styles_j

    facts_j = json.loads(subprocess.check_output([sdlk, "facts", "--json"], text=True))
    assert facts_j["ok"] is True and len(facts_j["terminals"]) >= 8, facts_j
    facts_rex = json.loads(subprocess.check_output([sdlk, "facts", "--terminal", "rex", "--json"], text=True))
    assert facts_rex["ok"] is True and facts_rex["terminals"][0]["name"].lower() == "rex", facts_rex
    assert facts_rex["terminals"][0]["kitty"]["storage_bytes"] == 10000000, facts_rex
    facts_bad = subprocess.run([sdlk, "facts", "--terminal", "nonexistent-term", "--json"], capture_output=True, text=True)
    assert facts_bad.returncode == 2 and json.loads(facts_bad.stdout)["ok"] is False, facts_bad.stdout
    facts_txt = subprocess.check_output([sdlk, "facts"], text=True)
    assert "TERMINAL" in facts_txt and "10MB" in facts_txt, facts_txt
    assert "kitty-0.47" in facts_txt and "ghostty-1.3" in facts_txt, facts_txt
    assert all(r["name"] for r in facts_j["terminals"]), facts_j

    schema_j = json.loads(subprocess.check_output([sdlk, "schema"], text=True))
    assert schema_j["schema_version"] == "1.0" and "chart" in schema_j["commands"] and len(schema_j["styles"]) == 20, schema_j

    ver_j = json.loads(subprocess.check_output([sdlk, "version", "--json"], text=True))
    assert ver_j["name"] == "sdlk" and bool(ver_j["version"]), ver_j

    # Headless --export-png (zero TTY, zero stdout leak, exact pixel dimensions)
    with tempfile.TemporaryDirectory(prefix="sdlk-export-") as exp_dir:
        exp_chart = os.path.join(exp_dir, "chart.png")
        r_exp = subprocess.run(
            [sdlk, "chart", "--demo", "--area", "--style", "omarchy", "--theme", "omarchy",
             "--export-png", exp_chart, "--size", "800x450", "Headless Export"],
            stdin=subprocess.DEVNULL, capture_output=True, check=True,
        )
        assert r_exp.stdout == b"", f"headless export leaked stdout: {r_exp.stdout[:60]!r}"
        raw_png = open(exp_chart, "rb").read()
        assert raw_png[:8] == b"\x89PNG\r\n\x1a\n" and struct.unpack(">II", raw_png[16:24]) == (800, 450)
        exp_style = os.path.join(exp_dir, "style.png")
        r_st = subprocess.run(
            [sdlk, "styles", "--style", "lcars", "--theme", "tokyo", "--export-png", exp_style, "--size", "800x450"],
            stdin=subprocess.DEVNULL, capture_output=True, check=True,
        )
        assert r_st.stdout == b"" and open(exp_style, "rb").read()[:8] == b"\x89PNG\r\n\x1a\n"
        csv_s = "Term,FPS\nGhostty,1546\nKitty,738\n"
        tbl_j = json.loads(subprocess.check_output([sdlk, "table", "--json"], input=csv_s, text=True))
        assert len(tbl_j) == 2 and tbl_j[0]["Term"] == "Ghostty" and tbl_j[0]["FPS"] == "1546", tbl_j
        exp_tbl = os.path.join(exp_dir, "table.png")
        r_tb = subprocess.run(
            [sdlk, "table", "--style", "omarchy", "--export-png", exp_tbl, "--size", "800x400", "Bench"],
            input=csv_s.encode(), capture_output=True, check=True,
        )
        assert r_tb.stdout == b"" and struct.unpack(">II", open(exp_tbl, "rb").read()[16:24]) == (800, 400)
        exp_md = os.path.join(exp_dir, "md.png")
        r_md = subprocess.run(
            [sdlk, "format", "--style", "tufte", "--theme", "light", "--export-png", exp_md, "--size", "800x360"],
            input=b"# Hello\n\n- Crisp Retina\n", capture_output=True, check=True,
        )
        assert r_md.stdout == b"" and struct.unpack(">II", open(exp_md, "rb").read()[16:24]) == (800, 360)

    demos = json.loads(subprocess.check_output([sdlk, "demo", "--list", "--json"], text=True))
    assert len(demos["demos"]) >= 10, demos

    roms = json.loads(subprocess.check_output([sdlk, "mame-roms", "--list", "--json"], text=True))
    assert len(roms["catalog"]) >= 15 and any(r["id"] == "robby" for r in roms["catalog"]), roms

    envj = json.loads(subprocess.check_output([sdlk, "env", "--json"], text=True))
    assert envj["SDL_VIDEO_DRIVER"] == "kitty" and "libSDL3" in envj["SDL3_DYNAMIC_API"], envj
    eval_out = subprocess.check_output(
        ["/bin/bash", "-c", f'eval "$({sdlk} env)" && printf "%s" "$SDL_VIDEO_DRIVER"'],
        text=True,
    )
    assert eval_out == "kitty", eval_out

    r_to = subprocess.run([sdlk, "run", "--timeout", "0.25", "sleep", "5"])
    assert r_to.returncode == 124, r_to.returncode
    r_ok = subprocess.run([sdlk, "run", "--timeout", "2", "true"])
    assert r_ok.returncode == 0, r_ok.returncode

    # 11. sdlk config persistence, mame --list/--recent/--last & caller override
    tmp = tempfile.mkdtemp(prefix="sdlk-cfg-")
    try:
        cfg_file = os.path.join(tmp, "env.sh")
        rec_file = os.path.join(tmp, "recent-roms")
        rom_dir = os.path.join(tmp, "Arcade ROMs (281)")
        snap_dir = os.path.join(tmp, "snap")
        os.makedirs(rom_dir)
        os.makedirs(snap_dir)
        open(os.path.join(rom_dir, "mslug.zip"), "wb").write(b"PK\x05\x06")
        open(os.path.join(rom_dir, "1942.zip"), "wb").write(b"PK\x05\x06")
        open(os.path.join(snap_dir, "mslug.png"), "wb").write(b"\x89PNG")
        fake_mame = os.path.join(tmp, "fake_mame")
        open(fake_mame, "w").write("#!/bin/sh\nexit 0\n")
        os.chmod(fake_mame, 0o755)

        base_env = os.environ.copy()
        base_env["SDLK_CONFIG_FILE"] = cfg_file
        base_env["SDLK_RECENT_ROMS_FILE"] = rec_file
        base_env["SDLK_MAME_SNAP_DIR"] = snap_dir
        base_env["SDLK_MAME_BIN"] = fake_mame
        base_env["SDLK_QUIET"] = "1"
        base_env["SDLK_DATA_DIR"] = os.path.join(tmp, "empty-data")
        base_env.pop("SDLK_ROMS_DIR", None)
        base_env.pop("MAME_ROMPATH", None)
        base_env.pop("SDL_KITTY_ASK_THEME", None)

        subprocess.run([sdlk, "config", "set", "rompath", rom_dir], env=base_env, check=True, stdout=subprocess.DEVNULL)
        subprocess.run([sdlk, "config", "set", "theme", "catppuccin"], env=base_env, check=True, stdout=subprocess.DEVNULL)
        assert subprocess.check_output([sdlk, "config", "get", "theme"], env=base_env, text=True).strip() == "catppuccin"
        assert subprocess.check_output([sdlk, "config", "get", "rompath"], env=base_env, text=True).strip() == rom_dir

        ov_env = {**base_env, "SDL_KITTY_ASK_THEME": "nord"}
        assert subprocess.check_output([sdlk, "config", "get", "theme"], env=ov_env, text=True).strip() == "nord"

        doc_rom = json.loads(subprocess.check_output([sdlk, "doctor", "--json"], env=base_env, text=True))
        assert doc_rom["roms"]["count"] >= 2, doc_rom
        assert doc_rom["snaps"]["matched"] >= 1 and isinstance(doc_rom["snaps"]["dirs"], list), doc_rom

        # Missing-snap coverage check emits actionable snap-dir fix
        no_snap_env = {**base_env, "SDLK_MAME_SNAP_DIR": os.path.join(tmp, "empty-snap")}
        os.makedirs(no_snap_env["SDLK_MAME_SNAP_DIR"], exist_ok=True)
        os.makedirs(os.path.join(tmp, "only-fake-roms"), exist_ok=True)
        open(os.path.join(tmp, "only-fake-roms", "zztest_nosnap.zip"), "wb").write(b"PK")
        no_snap_env["SDLK_ROMS_DIR"] = os.path.join(tmp, "only-fake-roms")
        no_snap_env["SDLK_CONFIG_FILE"] = os.path.join(tmp, "no-cfg.sh")
        doc_nosnap = json.loads(subprocess.check_output([sdlk, "doctor", "--json"], env=no_snap_env, text=True))
        assert doc_nosnap["snaps"]["matched"] == 0 and doc_nosnap["snaps"]["missing"] >= 1, doc_nosnap
        assert any("snap-dir" in fx for fx in doc_nosnap["fixes"]), doc_nosnap["fixes"]
        # Subdir snapshot (<snap>/<rom>/0000.png) discovery
        os.makedirs(os.path.join(no_snap_env["SDLK_MAME_SNAP_DIR"], "zztest_nosnap"), exist_ok=True)
        open(os.path.join(no_snap_env["SDLK_MAME_SNAP_DIR"], "zztest_nosnap", "0000.png"), "wb").write(b"\x89PNG")
        doc_sub = json.loads(subprocess.check_output([sdlk, "doctor", "--json"], env=no_snap_env, text=True))
        assert doc_sub["snaps"]["matched"] == 1, doc_sub["snaps"]

        subprocess.run([sdlk, "mame", "1942"], env=base_env, check=True)
        subprocess.run([sdlk, "mame", "mslug"], env=base_env, check=True)
        mlist = json.loads(subprocess.check_output([sdlk, "mame", "--list", "--json"], env=base_env, text=True))
        assert any(r["id"] == "mslug" and r["recent"] and r["snap"].endswith("mslug.png") for r in mlist["roms"]), mlist
        mrec = json.loads(subprocess.check_output([sdlk, "mame", "--recent", "--json"], env=base_env, text=True))
        assert [r["id"] for r in mrec["roms"]] == ["mslug", "1942"], mrec
        subprocess.run([sdlk, "mame", "--last"], env=base_env, check=True)

        bad = subprocess.run([sdlk, "config", "set", "theme", "bogus"], env=base_env, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        assert bad.returncode == 2

        subprocess.run([sdlk, "config", "unset", "theme"], env=base_env, check=True, stdout=subprocess.DEVNULL)
        assert subprocess.check_output([sdlk, "config", "get", "theme"], env=base_env, text=True).strip() == ""
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

    # 12. Shell completions (bash syntax check + zsh + fish) & typo suggestions
    bash_comp = subprocess.check_output([sdlk, "completions", "bash"], text=True)
    subprocess.run(["/bin/bash", "-n"], input=bash_comp, text=True, check=True)
    assert "--limit" in bash_comp and "--selected" in bash_comp and "confirm)" in bash_comp
    assert "gum)" in bash_comp and "pager" in bash_comp and "table" in bash_comp
    zsh_comp = subprocess.check_output([sdlk, "completions", "zsh"], text=True)
    assert "#compdef sdlk" in zsh_comp and "gum:" in zsh_comp
    fish_comp = subprocess.check_output([sdlk, "completions", "fish"], text=True)
    assert "complete -c sdlk" in fish_comp and "gum" in fish_comp

    typo = subprocess.run([sdlk, "doctr"], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    assert typo.returncode == 2 and "Did you mean:" in typo.stderr and "sdlk doctor" in typo.stderr, typo.stderr
    typo_conf = subprocess.run([sdlk, "confrm"], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    assert typo_conf.returncode == 2 and "sdlk confirm" in typo_conf.stderr, typo_conf.stderr
    typo_demo = subprocess.run([sdlk, "demo", "firewrok"], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    assert typo_demo.returncode == 1 and "Did you mean:" in typo_demo.stderr and "sdlk demo fireworks" in typo_demo.stderr, typo_demo.stderr


def test_gum_suite(repo_root: str, bin_path: str) -> None:
    """Test 100% standalone Retina gum suite: file, table, write, pager, format, style, join, log, version."""
    sdlk = os.path.join(repo_root, "scripts", "sdlk")
    tmp = tempfile.mkdtemp(prefix="sdlk-gum-suite-")
    try:
        # Prepare test fixtures
        sample_dir = os.path.join(tmp, "files")
        os.makedirs(sample_dir)
        sample_txt = os.path.join(sample_dir, "alpha.txt")
        with open(sample_txt, "w") as f:
            f.write("Hello from Retina file preview\nSecond line\n")
        csv_path = os.path.join(tmp, "metrics.csv")
        with open(csv_path, "w") as f:
            f.write("Service,Backend,FPS\nMAME,SHM,120\nRex,SHM,115\nImGui,Base64,60\n")
        md_path = os.path.join(tmp, "notes.md")
        md_text = "# Release v0.6\n\n- Zero external deps\n- Retina cards\n\n> Crisp glass UI\n"
        with open(md_path, "w") as f:
            f.write(md_text)

        # 13. C++ --file-browser (pick file + Esc cancel -> 255)
        out_file = os.path.join(tmp, "file_pick.out")
        rc, err = run_ask_pty(
            bin_path,
            ["--file-browser", "--input-file", sample_dir, "--out", out_file, "Pick a file"],
            [(0.20, b"j"), (0.20, b"\r")],
        )
        assert rc == 0, f"file-browser pick rc={rc}, err={err}"
        picked = open(out_file).read().strip()
        assert picked.endswith("/alpha.txt"), f"unexpected file pick: {picked!r}"

        rc_c, err_c = run_ask_pty(
            bin_path,
            ["--file-browser", "--input-file", sample_dir, "--out", out_file, "Cancel file"],
            [(0.20, b"\x1b")],
        )
        assert rc_c == 255, f"file-browser cancel rc={rc_c}, err={err_c}"

        # 14. C++ --table (filter + pick row)
        out_tbl = os.path.join(tmp, "table_pick.out")
        rc, err = run_ask_pty(
            bin_path,
            ["--table", "--input-file", csv_path, "--out", out_tbl, "Metrics"],
            [(0.20, b"j"), (0.20, b"\r")],
        )
        assert rc == 0, f"table pick rc={rc}, err={err}"
        row = open(out_tbl).read().strip()
        assert row == "Rex,SHM,115", f"unexpected table row: {row!r}"

        # 15. C++ --write (multi-line text + CSI-u Ctrl+D submit)
        out_wr = os.path.join(tmp, "write.out")
        rc, err = run_ask_pty(
            bin_path,
            ["--write", "--show-line-numbers", "--placeholder", "Notes", "--out", out_wr, "Release Notes"],
            [(0.20, b"line1\rline2"), (0.25, b"\x1b[100;5u")],
        )
        assert rc == 0, f"write rc={rc}, err={err}"
        written = open(out_wr).read()
        assert "line1\nline2" in written, f"unexpected write output: {written!r}"

        # 16. C++ --pager (search + quit)
        rc, err = run_ask_pty(
            bin_path,
            ["--pager", "--show-line-numbers", "--input-file", md_path, "notes.md"],
            [(0.20, b"/Retina\r"), (0.20, b"q")],
        )
        assert rc == 0, f"pager rc={rc}, err={err}"

        # 17. C++ --render (markdown, code, style 1-frame inline scrollback cards)
        for kind, extra in [
            ("markdown", []),
            ("code", ["bash"]),
            ("style", ["--border", "double"]),
        ]:
            rc, err = run_ask_pty(
                bin_path,
                ["--render", "--kind", kind, "--input-file", md_path] + extra,
                [],
                fb="960x420",
            )
            assert rc == 0, f"render kind={kind} rc={rc}, err={err}"

        # 18. Standalone `sdlk gum` CLI (piped/non-TTY: version, log, style+join UTF-8, format, table --print)
        dumb_env = os.environ.copy()
        dumb_env.pop("TERM_PROGRAM", None)
        dumb_env["TERM"] = "dumb"

        r_ver = subprocess.run([sdlk, "gum", "version"], env=dumb_env, text=True, capture_output=True, check=True)
        assert "sdlk gum" in r_ver.stdout, r_ver.stdout

        r_log = subprocess.run(
            [sdlk, "gum", "log", "--level", "warn", "--structured", "Deploying", "env", "prod"],
            env=dumb_env, text=True, capture_output=True, check=True,
        )
        assert "WARN" in r_log.stderr and "env=prod" in r_log.stderr, r_log.stderr

        box1 = subprocess.check_output(
            [sdlk, "gum", "style", "--border", "rounded", "Alpha\n42ms"], env=dumb_env, text=True
        )
        box2 = subprocess.check_output(
            [sdlk, "gum", "style", "--border", "double", "Beta\n99%"], env=dumb_env, text=True
        )
        joined = subprocess.check_output(
            [sdlk, "gum", "join", "--horizontal", box1, box2], env=dumb_env, text=True
        )
        jlines = [ln for ln in joined.splitlines() if ln.strip()]
        assert len(jlines) == 4 and "│ Alpha │  ║ Beta ║" in jlines[1] and "│ 42ms  │  ║ 99%  ║" in jlines[2], jlines

        r_fmt = subprocess.run(
            [sdlk, "gum", "format"], input=md_text, env=dumb_env, text=True, capture_output=True, check=True
        )
        assert "Release v0.6" in r_fmt.stdout and "•" in r_fmt.stdout, r_fmt.stdout

        r_tbl = subprocess.run(
            [sdlk, "gum", "table", "--print"], input=open(csv_path).read(),
            env=dumb_env, text=True, capture_output=True, check=True,
        )
        assert "Service" in r_tbl.stdout and "MAME" in r_tbl.stdout, r_tbl.stdout

        # 19. Live SIGWINCH terminal resize across interactive widgets (1000x640 -> 1560x920 -> 760x480)
        for w_args in [
            ["--styles", "OS Time Machine"],
            ["--file-browser", "--input-file", sample_dir],
            ["--pager", "--input-file", md_path, "notes.md"],
        ]:
            master, slave = pty.openpty()
            cur_ws = [32, 100, 1000, 640]
            fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", *cur_ws))
            r_env = os.environ.copy()
            r_env.update({
                "SDL_VIDEO_DRIVER": "kitty",
                "SDL_RENDER_DRIVER": "software",
                "SDL_KITTY_ALTSCREEN": "0",
                "SDL_KITTY_MOUSE": "0",
                "SDL_KITTY_PLACE_CELLS": "1",
                "SDL_KITTY_RESIZE_SETTLE_MS": "30",
                "SDL_KITTY_TRANSMIT": "zlib",
                "TERM": "xterm-ghostty",
            })
            r_env.pop("SDL_KITTY_FB_FIXED", None)
            r_env.pop("SDL_KITTY_VIEWPORT", None)
            pr = subprocess.Popen(
                [bin_path] + w_args, stdin=slave, stdout=slave, stderr=subprocess.PIPE,
                env=r_env, start_new_session=True,
            )
            os.close(slave)
            seen = []
            def _drain_r(dur: float) -> None:
                end = time.time() + dur
                while time.time() < end:
                    rr, _, _ = select.select([master], [], [], 0.02)
                    if rr:
                        try:
                            d = os.read(master, 262144)
                            if not d: break
                            if b"\x1b[>0q" in d: safe_write(master, b"\x1bP>|ghostty 1.1.3\x1b\\\x1b[?62;c")
                            if b"\x1b[14t" in d: safe_write(master, f"\x1b[4;{cur_ws[3]};{cur_ws[2]}t".encode())
                            if b"\x1b[?u" in d: safe_write(master, b"\x1b[?1u")
                            for m in re.finditer(rb"a=q[^;]*i=(\d+)", d):
                                safe_write(master, b"\x1b_Gi=" + m.group(1) + b";OK\x1b\\\x1b[?62;c")
                            for m in re.finditer(rb"a=T,[^;]*s=(\d+),v=(\d+)", d):
                                sz = (int(m.group(1)), int(m.group(2)))
                                if not seen or seen[-1] != sz:
                                    seen.append(sz)
                        except OSError:
                            break
            _drain_r(0.45)
            cur_ws[:] = [46, 136, 1560, 920]
            fcntl.ioctl(master, termios.TIOCSWINSZ, struct.pack("HHHH", *cur_ws))
            os.killpg(pr.pid, signal.SIGWINCH)
            _drain_r(0.45)
            cur_ws[:] = [24, 76, 760, 480]
            fcntl.ioctl(master, termios.TIOCSWINSZ, struct.pack("HHHH", *cur_ws))
            os.killpg(pr.pid, signal.SIGWINCH)
            _drain_r(0.45)
            safe_write(master, b"\x1b")
            _drain_r(0.45)
            if pr.poll() is None:
                safe_write(master, b"\x1b")
                _drain_r(0.60)
            pr.wait(timeout=6.0)
            os.close(master)
            assert seen == [(1000, 640), (1560, 920), (760, 480)], (w_args, seen)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def test_ui_styles(repo_root: str, bin_path: str) -> None:
    sdlk = os.path.join(repo_root, "scripts", "sdlk")
    tmp = tempfile.mkdtemp(prefix="sdlk-styles-")
    try:
        # 1. All 20 orthogonal UI styles produce visually distinct PNG frames
        all_styles = (
            "mica", "aqua", "platinum", "cube", "minimal", "neon",
            "beos", "teenage", "brutal", "lcars", "sgi", "eink",
            "motif", "blueprint", "scope", "amiga", "win95", "tufte",
            "gem", "omarchy",
        )
        hashes = {}
        for st in all_styles:
            cap = os.path.join(tmp, f"cap_{st}")
            os.makedirs(cap, exist_ok=True)
            rc, err = run_ask_pty(
                bin_path,
                ["--style", st, "--theme", "tokyo", "Choose Style", "Alpha|First", "Beta|Second"],
                [(0.25, b"\x1b[21~"), (0.20, b"\x1b")],
                fb="960x580",
                cap_dir=cap,
            )
            assert rc == 255, (st, rc, err)
            pngs = sorted(glob.glob(os.path.join(cap, "*.png")))
            assert pngs, f"No PNG captured for style={st}"
            with open(pngs[-1], "rb") as f:
                hashes[st] = hash(f.read())
        assert len(set(hashes.values())) == len(all_styles), f"Expected {len(all_styles)} distinct style renders: {hashes}"

        # 2. Live Ctrl+Y cycling (CSI-u \x1b[121;5u) morphs frame live in confirm mode
        cap_live = os.path.join(tmp, "cap_live")
        os.makedirs(cap_live, exist_ok=True)
        rc, err = run_ask_pty(
            bin_path,
            ["--style", "mica", "--confirm", "Ship release?"],
            [(0.20, b"\x1b[21~"), (0.20, b"\x1b[121;5u"), (0.20, b"\x1b[121;5u"), (0.25, b"\x1b[21~"), (0.15, b"\x1b")],
            fb="960x540",
            cap_dir=cap_live,
        )
        assert rc == 255, (rc, err)
        lpngs = sorted(glob.glob(os.path.join(cap_live, "*.png")))
        assert len(lpngs) >= 2, f"Expected >=2 captures before/after Ctrl+Y: {lpngs}"
        with open(lpngs[0], "rb") as f1, open(lpngs[-1], "rb") as f2:
            assert f1.read() != f2.read(), "Ctrl+Y should visually morph confirm card style"

        # 3. sdlk config set/get/unset style & validation
        cfg_env = os.environ.copy()
        cfg_env["XDG_CONFIG_HOME"] = os.path.join(tmp, "xdg")
        cfg_env.pop("SDL_KITTY_ASK_STYLE", None)
        subprocess.run([sdlk, "config", "set", "style", "neon"], env=cfg_env, check=True, capture_output=True)
        got = subprocess.run([sdlk, "config", "get", "style"], env=cfg_env, text=True, check=True, capture_output=True)
        assert got.stdout.strip() == "neon", got.stdout
        bad = subprocess.run([sdlk, "config", "set", "style", "bogus"], env=cfg_env, capture_output=True)
        assert bad.returncode == 2, bad.returncode
        subprocess.run([sdlk, "config", "unset", "style"], env=cfg_env, check=True, capture_output=True)
        got2 = subprocess.run([sdlk, "config", "get", "style"], env=cfg_env, text=True, check=True, capture_output=True)
        assert got2.stdout.strip() == "", got2.stdout

        # 4. OS Time Machine (`--styles`) renders, navigates eras, and saves chosen style
        cap_tm = os.path.join(tmp, "cap_tm")
        os.makedirs(cap_tm, exist_ok=True)
        tm_out = os.path.join(tmp, "tm_choice.txt")
        old_cfg_env = os.environ.get("SDLK_CONFIG_FILE")
        os.environ["SDLK_CONFIG_FILE"] = os.path.join(tmp, "tm_env.sh")
        try:
            rc, err = run_ask_pty(
                bin_path,
                ["--styles", "--out", tm_out],
                [(0.25, b"\x1b[21~"), (0.18, b"\x1b[B"), (0.20, b"\x1b[21~"), (0.18, b"\r")],
                fb="1120x660",
                cap_dir=cap_tm,
            )
        finally:
            if old_cfg_env is None:
                os.environ.pop("SDLK_CONFIG_FILE", None)
            else:
                os.environ["SDLK_CONFIG_FILE"] = old_cfg_env
        assert rc == 0, (rc, err)
        tm_pngs = sorted(glob.glob(os.path.join(cap_tm, "*.png")))
        assert len(tm_pngs) >= 2, tm_pngs
        with open(tm_pngs[0], "rb") as f1, open(tm_pngs[-1], "rb") as f2:
            assert f1.read() != f2.read(), "Down arrow in OS Time Machine should morph preview"
        with open(tm_out, "r") as f:
            chosen_st = f.read().strip()
        assert chosen_st in all_styles, chosen_st

        # 5. Pipable Retina Charts (`--chart`): CSV multi-series, JSON bars, static print
        csv_path = os.path.join(tmp, "metrics.csv")
        with open(csv_path, "w") as f:
            f.write("t,api,db\n1,12,28\n2,18,31\n3,15,24\n4,29,39\n5,14,22\n")
        cap_ch = os.path.join(tmp, "cap_chart")
        os.makedirs(cap_ch, exist_ok=True)
        rc, err = run_ask_pty(
            bin_path,
            ["--chart", "--style", "scope", "--input-file", csv_path, "--unit", "ms", "Latency"],
            [(0.25, b"\x1b[21~"), (0.18, b"3"), (0.20, b"\x1b[21~"), (0.15, b"\x1b")],
            fb="1020x620",
            cap_dir=cap_ch,
        )
        assert rc == 0, (rc, err)
        ch_pngs = sorted(glob.glob(os.path.join(cap_ch, "*.png")))
        assert len(ch_pngs) >= 2, ch_pngs
        with open(ch_pngs[0], "rb") as f1, open(ch_pngs[-1], "rb") as f2:
            assert f1.read() != f2.read(), "Pressing '3' should morph Line chart to Bar chart"

        json_path = os.path.join(tmp, "bars.json")
        with open(json_path, "w") as f:
            f.write('[{"label":"api","ms":12},{"label":"vec","ms":44},{"label":"edge","ms":8}]')
        cap_ch2 = os.path.join(tmp, "cap_chart_static")
        os.makedirs(cap_ch2, exist_ok=True)
        rc, err = run_ask_pty(
            bin_path,
            ["--chart", "--style", "omarchy", "--input-file", json_path, "--unit", "ms", "Services"],
            [(0.25, b"\x1b[21~"), (0.15, b"\x1b")],
            fb="960x560",
            cap_dir=cap_ch2,
        )
        assert rc == 0, (rc, err)
        assert sorted(glob.glob(os.path.join(cap_ch2, "*.png"))), "JSON bar chart should render a PNG"
        rc_st, err_st = run_ask_pty(
            bin_path,
            ["--chart", "--static", "--style", "tufte", "--input-file", json_path, "--unit", "ms", "Services"],
            [],
            fb="960x560",
        )
        assert rc_st == 0, (rc_st, err_st)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def test_play_cli(repo_root: str) -> None:
    """Verify sdlk play CLI (--help, presets, --dry-run, SSH auto-mute, missing file, completions)."""
    sdlk = os.path.join(repo_root, "scripts", "sdlk")
    env = os.environ.copy()
    env.pop("SSH_CONNECTION", None)
    env.pop("SSH_TTY", None)

    r_help = subprocess.run([sdlk, "play", "--help"], env=env, text=True, capture_output=True, check=True)
    assert "webcam" in r_help.stdout and "mandelbrot" in r_help.stdout, r_help.stdout

    r_mb = subprocess.run([sdlk, "play", "--dry-run", "mandelbrot"], env=env, text=True, capture_output=True, check=True)
    assert "lavfi" in r_mb.stdout and "mandelbrot=" in r_mb.stdout and "-an" not in r_mb.stdout, r_mb.stdout

    r_life = subprocess.run([sdlk, "play", "--dry-run", "--mute", "--loop", "life"], env=env, text=True, capture_output=True, check=True)
    assert "-an" in r_life.stdout and "-loop 0" in r_life.stdout and "life=" in r_life.stdout, r_life.stdout

    r_cam = subprocess.run([sdlk, "play", "--dry-run", "webcam"], env=env, text=True, capture_output=True, check=True)
    assert ("avfoundation" in r_cam.stdout or "v4l2" in r_cam.stdout), r_cam.stdout

    ssh_env = env.copy()
    ssh_env["SSH_CONNECTION"] = "10.0.0.1 12345 10.0.0.2 22"
    r_ssh = subprocess.run([sdlk, "play", "--dry-run", "--ss", "00:10", "demo.mp4"], env=ssh_env, text=True, capture_output=True, check=True)
    assert "-an" in r_ssh.stdout and "-ss 00:10" in r_ssh.stdout and "-autoexit" in r_ssh.stdout, r_ssh.stdout

    r_miss = subprocess.run([sdlk, "play", "/nonexistent/sdlk_test_clip.mp4"], env=env, text=True, capture_output=True)
    assert r_miss.returncode in (2, 127), (r_miss.returncode, r_miss.stderr)


def main() -> int:
    if len(sys.argv) < 3:
        print(f"Usage: {sys.argv[0]} <repo_root> <sdl_kitty_ask_bin>", file=sys.stderr)
        return 2
    repo_root, bin_path = sys.argv[1], sys.argv[2]
    test_sdlk_cli(repo_root)
    test_accretive_cli(repo_root)
    test_play_cli(repo_root)
    test_ask_and_progress(repo_root, bin_path)
    test_gum_suite(repo_root, bin_path)
    test_ui_styles(repo_root, bin_path)
    print("kitty_sdlk_widgets_test: all 61 CLI + PTY widget, gum, play, UiStyle & SIGWINCH resize assertions passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
