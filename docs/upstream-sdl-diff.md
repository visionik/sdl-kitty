# Upstream SDL3 Diff & Integration Notes

`sdl-kitty` tracks upstream [`libsdl-org/SDL`](https://github.com/libsdl-org/SDL) on branch `sdl-kitty-v0` in `third_party/SDL`.

## Minimal Core Footprint

Outside of the self-contained driver directory `src/video/kitty/`, the patch against upstream SDL3 is **42 insertions across 4 files (0 deletions)**:

```text
 CMakeLists.txt                                | 37 +++++++++++++++++++++++++++
 include/build_config/SDL_build_config.h.cmake |  1 +
 src/video/SDL_sysvideo.h                      |  1 +
 src/video/SDL_video.c                         |  3 +++
 4 files changed, 42 insertions(+)
```

### Exact core touchpoints
1. **`CMakeLists.txt`** (+37 lines): adds `SDL_KITTY` CMake option (`OFF` or `ON` under Unix), adds `src/video/kitty/*.c`, links optional static `libkittyops` + `zlib`/`libdeflate`.
2. **`include/build_config/SDL_build_config.h.cmake`** (+1 line): `#cmakedefine SDL_VIDEO_DRIVER_KITTY @SDL_VIDEO_DRIVER_KITTY@`.
3. **`src/video/SDL_sysvideo.h`** (+1 line): `extern VideoBootStrap KITTY_bootstrap;`.
4. **`src/video/SDL_video.c`** (+3 lines): registers `&KITTY_bootstrap` at the end of `bootstrap[]` (never auto-selected unless explicitly requested via `SDL_VIDEO_DRIVER=kitty`).

## Driver Architecture (`src/video/kitty/`)

| Module | Responsibility |
| --- | --- |
| `SDL_kittyvideo.c` | Bootstrap, TTY raw mode, XTVERSION + graphics capability probe, OSC 52 clipboard |
| `SDL_kittywindow.c` | Single/resizable virtual window, `SIGWINCH` cell-to-pixel geometry & aspect fitting |
| `SDL_kittyframebuffer.c` | Framebuffer present pipeline: fused convert+diff, `a=c` scroll-compose, `a=f` multi-rect, SHM pool, async PTY writer |
| `SDL_kittygraphics.c` | Kitty APC framing (`a=T`, `a=t`, `a=f`, `a=c`, `a=a`, `a=p`, `a=d`), parallel RFC 1950 zlib, `libdeflate`, Base64 SIMD |
| `SDL_kittyrect.c` | Rect coalescing, aspect fitting, delegation to shared `libkittyops` C99 kernel |
| `SDL_kittyevents.c` | Kitty keyboard protocol (CSI-u + legacy fallback), SGR 1006/1016 mouse, `F10`/`F12` hotkeys |
| `SDL_kittyprobe.c` | Non-blocking capability probes (`a=q`, `t=s`, `a=f`, `CSI ? u`, `XTVERSION`, `CSI 16t/14t`) |
| `SDL_kittyprofile*.c` | Compiled-in `terminals.toml` (shared `terminal-facts`) + `sdl-kitty.toml` tuning loader |
| `SDL_kittyhud.c` / `SDL_kittyoverlay.c` | Optional glassmorphic Geist-TTF live HUD (`F12`) and driver-level toast overlays |
| `SDL_kittycapture.c` | Zero-dep lossless PNG (`F10`) and live `ffmpeg` MP4 capture (`Shift+F10`) |

## Shared Kernel (`libkittyops`)

The pure-C99 pixel & protocol hot path (ARM64 NEON + x86_64 AVX2/SSSE3 tile-diff, edge-transition 1D scroll detection, `a=c` ping-pong compose, hybrid `libdeflate` + 24-slice parallel zlib, APC framing) lives in the standalone MIT-licensed library [`visionik/libkittyops`](https://github.com/visionik/libkittyops), shared with [`visionik/pixcell`](https://github.com/visionik/pixcell) and Deft Console.

## Path to Upstream `libsdl-org/SDL`

Because core SDL3 changes are strictly additive (42 lines) and the driver is opt-in only (`SDL_VIDEO_DRIVER=kitty`):
- Rebasing onto new SDL3 point releases is trivial (zero conflicts with Cocoa, Wayland, X11, or KMSDRM).
- The core video/framebuffer/event/probe subset (without optional HUD/overlay/capture modules) is self-contained for an upstream SDL3 RFC/PR or a dynamically loaded external driver once SDL3 stabilizes an out-of-tree video driver ABI.
