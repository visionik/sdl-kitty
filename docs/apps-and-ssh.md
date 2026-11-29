# Running Real SDL2 & SDL3 Apps (and SDL over SSH)

`sdlk run` injects `sdl-kitty`'s private `libSDL3` **and** bundled `sdl2-compat` (`libSDL2-2.0`) via `SDL3_DYNAMIC_API`, `SDL_DYNAMIC_API`, and `SDL_RENDER_DRIVER=software`, so unmodified SDL2 and SDL3 binaries render straight into your terminal with zero recompilation.

## Verified Real-World Apps

| App | SDL ABI | How to run | Notes |
| --- | --- | --- | --- |
| **MAME** | SDL2 / SDL3 | `sdlk mame robby` or `sdlk mame --hud mslug` | Full 1080p software framebuffer, 60 fps, `F1` controls toast, `F12` live HUD, `F10` PNG capture |
| **FFplay** (`ffmpeg`) | SDL2 (`sdl2-compat`) | `sdlk run ffplay -autoexit video.mp4` | Verified unmodified Homebrew `ffplay` through bundled `sdl2-compat` → `libSDL3` Kitty driver |
| **Dear ImGui** | SDL3 `SDL_Renderer` | `sdlk demo` → `imgui_sdlrenderer3` | 0.047 ms/f dirty present, -93% wire, full mouse + text input + OSC 52 clipboard |
| **Nuklear** | SDL3 `SDL_Renderer` | `sdlk demo` → `nuklear_sdl3_renderer` | Software `SDL_Renderer` immediate-mode UI |
| **Crispy / Chocolate Doom** | SDL2 (`sdl2-compat`) | `sdlk run crispy-doom -iwad freedoom1.wad` | Software framebuffer + CSI-u keyboard press/release |
| **DOSBox Staging / ScummVM** | SDL2 (`sdl2-compat`) | `sdlk run scummvm` | Uses `SDL_RENDER_DRIVER=software` fallback automatically |
| **Pygame / Love2D** | SDL2 (`sdl2-compat`) | `sdlk run python3 my_game.py` | Works when `pygame` dynamically links system `libSDL2` (`SDL_DYNAMIC_API`) |

> **Tip:** If an app statically bundles its own `libSDL2` without `SDL_DYNAMIC_API` enabled, point it at a dynamically linked build (e.g. Homebrew `ffplay`, `mame`, or distro packages on Linux).

### Built-in Hotkeys (Every `sdlk run` App)
- **`F12`**: Toggle the live glassmorphic performance HUD (FPS, frame time sparkline, transport mode, wire KB/f, dirty %).
- **`F10`**: Save a lossless PNG screenshot to `~/Pictures/sdl-kitty` (`SDL_KITTY_CAPTURE_DIR`).
- **`Shift+F10`**: Record live MP4 video via `ffmpeg` (with pulsing `● REC` indicator).

---

## SDL over SSH (Without X11 Forwarding)

Because Kitty graphics escape codes travel right over the SSH PTY stream, you can run SDL3/SDL2 graphical apps on a remote Linux or macOS box directly inside your local **Ghostty**, **Kitty**, **WezTerm**, **iTerm2**, or **Rex** terminal — no XQuartz, no VNC, no port forwarding.

### What `sdl-kitty` does automatically over `SSH_CONNECTION`
1. **XTVERSION identification:** Queries the *local* terminal over the PTY (`CSI > 0 q`), so remote `sdl-kitty` knows your exact local terminal + version even when `TERM_PROGRAM` isn't forwarded by `sshd`.
2. **Direct compressed transport (`o=z`, level 4):** Disables local POSIX SHM (`t=s`) over SSH and automatically raises zlib compression level (`SDL_KITTY_ZLIB_LEVEL=4`) for ~2× smaller wire payloads.
3. **Non-blocking latest-frame drop (`SDL_KITTY_ASYNC_DROP=1`):** Auto-enabled over `SSH_CONNECTION` so a slow WAN link never stalls the app's game/UI loop; if the PTY is still draining an old full frame, intermediate full frames are dropped while incremental `a=f` dirty edits stay lossless.
4. **GPU-side scroll-compose (`a=c`):** On scrolling games or UIs, `libkittyops` copies unchanged pixels inside the local terminal's GPU memory (`a=c`) and transmits only the newly exposed edge strip — cutting SSH bandwidth by **4–50×**.
5. **OSC 52 clipboard:** Copy/paste inside remote SDL/ImGui apps syncs directly with your local system clipboard over the PTY.

### Quick SSH Test
```bash
# On the remote host (Linux x86_64/arm64 or macOS):
curl -fsSL https://raw.githubusercontent.com/visionik/sdl-kitty/main/scripts/install.sh | sh

# From your local Kitty / Ghostty / Rex / WezTerm:
ssh user@remote-host -t "sdlk demo"
# Or run a remote SDL app with live bandwidth HUD:
ssh user@remote-host -t "sdlk run --hud ffplay -an sample.mp4"
```

### Tuning Knobs for Slow Links
- `SDL_KITTY_ZLIB_LEVEL=6` — tighter compression on high-latency WAN links.
- `SDL_KITTY_FB_MAX=960x540` — cap internal framebuffer resolution to reduce wire bytes further.
- `SDL_KITTY_HUD=1` — monitor real-time `WIRE KB/f · MB/s` and frame drops live.
