# Running Real SDL2 & SDL3 Apps (and SDL over SSH)

`sdlk run` injects `sdl-kitty`'s private `libSDL3` **and** bundled `sdl2-compat` (`libSDL2-2.0`) via `SDL3_DYNAMIC_API`, `SDL_DYNAMIC_API`, and `SDL_RENDER_DRIVER=software`, so dynamically linked SDL2 and SDL3 binaries render into your terminal with zero recompilation.

## Verified Apps (Tested Directly)

| App | SDL ABI | Command | Verified behavior |
| --- | --- | --- | --- |
| **MAME** | SDL2 / SDL3 | `sdlk mame robby` or `sdlk mame --hud mslug` | Tested across 10 arcade ROMs at 1920×1080 in Rex/Ghostty/Kitty: 60 fps, `F1` controls toast, `F12` live HUD, `F10` PNG capture |
| **FFplay** (`ffmpeg`) | SDL2 (`sdl2-compat`) | `sdlk play video.mp4` / `sdlk play webcam` / `sdlk play mandelbrot` | Tested unmodified Homebrew `ffplay` through bundled `sdl2-compat` → `libSDL3` Kitty driver (local MP4 with audio, live `avfoundation` webcam, 60 FPS procedural `lavfi` filters) |
| **Dear ImGui** | SDL3 `SDL_Renderer` | `sdlk demo` → `imgui_sdlrenderer3` | 0.047 ms/f dirty present, -93% wire, full mouse + text input + OSC 52 clipboard |
| **Nuklear** | SDL3 `SDL_Renderer` | `sdlk demo` → `nuklear_sdl3_renderer` | Software `SDL_Renderer` immediate-mode UI, `o=z` + `a=f` dirty edits |
| **Bundled demos** | SDL3 | `sdlk demo` (`fireworks`, `mouse_paint`, `alpha_blit`, `dvd_sprite`, `sdlk ask`, `sdlk progress`) | Full RGBA/RGB software framebuffer, CSI-u keyboard, SGR mouse |

## Expected to Work (Not Yet Verified by Us)

Any dynamically linked SDL2 or SDL3 app that can run on a 2D software framebuffer / `SDL_RENDER_DRIVER=software` should work via `sdlk run`, including software-rendered SDL2 engines such as **Crispy/Chocolate Doom**, **DOSBox Staging**, **ScummVM**, and dynamically linked **Pygame** builds. We have **not** tested these ourselves yet — PRs or issue reports with real results are welcome.

### What Will NOT Work
- **3D / GPU apps:** Anything requiring OpenGL, Vulkan, Metal, or `SDL_GPU` contexts (e.g. modern 3D games, hardware-only shaders).
- **Statically linked SDL2 binaries:** `sdlk run` relies on `SDL_DYNAMIC_API` / `DYLD_LIBRARY_PATH` / `LD_LIBRARY_PATH`; binaries that statically embed SDL2 without dynamic API hooks bypass `sdl-kitty`.
- **Non-Kitty terminals:** Apple Terminal, Windows Terminal, and plain xterm cannot display Kitty graphics.

### Built-in Hotkeys (Every `sdlk run` App)
- **`F12` / `Shift+F12`**: Toggle the live glassmorphic performance HUD (FPS, frame time sparkline, transport mode, wire KB/f + MB/s, dirty %, async drops) and cycle it through all 4 screen corners.
- **`F10`**: Save a lossless PNG screenshot to `~/Pictures/sdl-kitty` (`SDL_KITTY_CAPTURE_DIR`).
- **`Shift+F10`**: Record live MP4 video via `ffmpeg` (with pulsing `● REC` indicator).

---

## SDL over SSH (Without X11 Forwarding)

Because Kitty graphics escape codes travel right over the SSH PTY stream, SDL3/SDL2 graphical apps on a remote Linux or macOS host can render directly inside your local **Ghostty**, **Kitty**, **WezTerm**, **iTerm2**, or **Rex** terminal — no XQuartz, no VNC, no port forwarding.

### What `sdl-kitty` does automatically when `SSH_CONNECTION` is set
1. **XTVERSION identification:** Queries your *local* terminal over the PTY (`CSI > 0 q`), so remote `sdl-kitty` identifies the terminal and version even when `TERM_PROGRAM` is stripped by `sshd`.
2. **Forces compressed direct transport (`o=z`, level 4):** Skips local POSIX SHM (`t=s`) and switches full-frame transmit to parallel RFC 1950 zlib level 4 instead of uncompressed base64.
3. **Non-blocking latest-frame drop (`SDL_KITTY_ASYNC_DROP=1`):** Swaps the newest full `a=T` frame into a pending mailbox so a slow WAN link never stalls the app's simulation loop, while keeping sparse `a=f` dirty edits lossless.
4. **OSC 52 clipboard:** Copy/paste inside remote SDL/ImGui apps syncs with your local clipboard over the PTY.

### Measured `SSH_CONNECTION` PTY Verification
Tested with `SSH_CONNECTION` set and `TERM_PROGRAM` stripped (`TERM=xterm-256color`, XTVERSION → `ghostty 1.4.0`, 1200×800 framebuffer):
- `imgui_sdlrenderer3`: **30 KB total wire across 46 frames (~0.65 KB/frame)** (`XTVERSION=yes`, `SHM=off`, `full o=z=on`, `a=f=on`)
- `nuklear_sdl3_renderer`: **35 KB total wire across 3 frames** (`XTVERSION=yes`, `SHM=off`, `full o=z=on`, `a=f=on`)

### Honest SSH Caveats
- **Audio is local to the remote host:** SDL audio does not tunnel over SSH; pass `-an` to `ffplay` or mute remote games.
- **`a=c` scroll-compose over SSH:** Automatically disabled when `SDL_KITTY_ASYNC_DROP=1` is active (dropping a full frame during ping-pong compose would desync frame buffers). On fast LAN/Tailscale links, pass `SDL_KITTY_ASYNC_DROP=0` to enable `a=c` scroll-compose over SSH.
- **High-latency WAN links:** For full-motion video or full-screen 1080p scrolling over slow WAN connections, cap resolution (`SDL_KITTY_FB_MAX=960x540`) and raise compression (`SDL_KITTY_ZLIB_LEVEL=6`).

### Quick SSH Test
```bash
# On the remote host (Linux x86_64/arm64 or macOS):
curl -fsSL https://raw.githubusercontent.com/visionik/sdl-kitty/main/scripts/install.sh | sh

# From your local Kitty / Ghostty / Rex / WezTerm / iTerm2:
ssh user@remote-host -t "sdlk demo"
ssh user@remote-host -t "sdlk play --hud sample.mp4"    # auto-mutes over SSH
```
