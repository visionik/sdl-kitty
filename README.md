# sdl-kitty

[![CI](https://github.com/visionik/sdl-kitty/actions/workflows/ci.yml/badge.svg)](https://github.com/visionik/sdl-kitty/actions/workflows/ci.yml)
[![Release](https://img.shields.io/github/v/release/visionik/sdl-kitty)](https://github.com/visionik/sdl-kitty/releases)
[![License: Zlib](https://img.shields.io/badge/License-Zlib-blue.svg)](LICENSE.txt)

SDL3 (and SDL2 via bundled `sdl2-compat`) video driver that presents through the [Kitty graphics protocol](https://sw.kovidgoyal.net/kitty/graphics-protocol/) — **only 42 lines added to upstream SDL3 core**.

![Live Ghostty capture of sdl-kitty: 60 FPS Mandelbrot zoom with SHM latency HUD, inline Aqua Retina picker, interactive Dear ImGui with live theme/style switching, and alpha-blended fireworks](docs/assets/demo.webp)

<sub>Unedited Ghostty terminal recording: `sdlk play --hud mandelbrot` (60 FPS SHM) · `sdlk ask --style aqua` · interactive `sdlk demo imgui` (SGR-1016 pixel mouse + live themes) · `sdlk demo fireworks` — [download full 60 FPS MP4](https://github.com/visionik/sdl-kitty/releases/download/v0.8.2/sdl-kitty-show-hn.mp4).</sub>

Run real SDL3 and SDL2 apps (**MAME**, **FFplay**, **Dear ImGui**, **Nuklear**, and bundled demos) inside **Ghostty**, **Kitty**, **WezTerm**, **iTerm2**, or **Rex** — locally or **over SSH without X11 forwarding**:

```bash
brew tap visionik/tap
brew install visionik/tap/sdl-kitty
sdlk setup
```

Or via the standalone installer (macOS arm64/x86_64 & Linux x86_64/arm64):

```bash
curl -fsSL https://raw.githubusercontent.com/visionik/sdl-kitty/main/scripts/install.sh | sh
```

### Quick try with `sdlk`

The installer drops `sdlk` into your `PATH` (with private `libSDL3` + `sdl2-compat` `libSDL2` so it never conflicts with Homebrew or system SDL), offers to install **MAME** if missing, and lets you pick free legal arcade ROMs directly from [mamedev.org/roms](https://www.mamedev.org/roms/):

```bash
sdlk                         # persistent interactive launcher (tabbed glass card with live previews)
sdlk demo                    # bundled demos: fireworks, Dear ImGui, mouse_paint, alpha_blit...
sdlk mame-roms               # download free non-commercial arcade ROMs from mamedev.org (graphical progress)
sdlk mame --hud robby        # play Robby Roto in your terminal (F1 controls toast, F12 perf HUD, F10 PNG)
sdlk play video.mp4          # play local videos, URLs, live webcam (`sdlk play webcam`), or `mandelbrot` via ffplay
sdlk run ffplay video.mp4    # run unmodified SDL2/SDL3 binaries with SDL_VIDEO_DRIVER=kitty
sdlk ask "Pick?" "A|Sub|a.png" "B|Sub"  # Retina picker card (Geist font, '/' fuzzy search, live PNG previews)
job | sdlk progress "Title"  # Retina progress card (liquid-gradient dual bars, throughput sparkline, vector icons)
sdlk styles                  # OS Time Machine: browse & live-preview all 20 UI eras (1968-2026) with Auto-Tour
ping -i 0.35 1.1.1.1 | awk -F'time=' '/time=/{print $2+0; fflush()}' | sdlk chart --live --unit ms "Live Ping"
sdlk bench --quick           # benchmark your live terminal across transports
sdlk doctor                  # probe Kitty graphics & keyboard support + MAME linkage
```

![sdlk ask with '/' fuzzy search & live Retina preview pane alongside sdlk progress with liquid-gradient bars and live throughput sparkline](docs/assets/widgets.png)

### Standalone Retina `gum` Drop-In (`alias gum='sdlk gum'`) + 20 Live UI Styles

`sdlk` includes a **100% standalone, zero-external-dependency** Retina pixel-GUI replacement for all **14 Charm `gum` subcommands** — flowing **inline directly below your terminal text at exact 1:1 physical Retina pixels** without wiping scrollback (`SDLK_CENTER=1` or `SDLK_FULLSCREEN=1` to center/fullscreen). Every widget features syntax highlighting, live PNG/code previews, rich Markdown cards, sortable CSV/TSV tables, click-to-caret multi-line editing, automatic plain-TTY / piped fallback, and **orthogonal live switching**:
- **`Ctrl+Y`** cycles **20 unmistakable UI design languages** (`mica`, `aqua`, `platinum`, `cube`, `minimal`, `neon`, `beos`, `teenage`, `brutal`, `lcars`, `sgi`, `eink`, `motif`, `blueprint`, `scope`, `amiga`, `win95`, `tufte`, `gem`, `omarchy`) — or pass `--style <name>` / `sdlk config set style <name>`
- **`Ctrl+T`** cycles **6 color themes** (`tokyo`, `catppuccin`, `nord`, `amber`, `light`, `omarchy`)
- **`Ctrl+S`** saves your active style + theme to `~/.config/sdl-kitty/env`

![20 live-switchable sdlk UI styles: Mica, Aqua, Platinum, Cube, Minimal, Neon, BeOS, Teenage, Brutal, LCARS, SGI IRIX, E-Ink, Motif CDE, Blueprint, Scope CRT, Amiga WB, Win95, Tufte, Atari GEM, and Omarchy](docs/assets/styles-showcase.png)

```bash
alias gum='sdlk gum'

FILE=$(gum file ./examples)                       # Finder-style browser with live syntax-highlighted code & PNG previews
ROW=$(cat metrics.csv | gum table)                # Sortable CSV/TSV table with '/' cross-column filter
NOTES=$(gum write --show-line-numbers)            # Multi-line Retina editor (click-to-caret, Ctrl+D submit)
git diff | gum pager --show-line-numbers          # Smooth-scrolling syntax-highlighted diff/code viewer with '/' search
cat README.md | gum format                        # Inline scrollback Markdown card (checkboxes, `code` pills, tables)
gum style --border double "Shipped v0.8!"         # Inline styled banner (or exact UTF-8 box when captured for `gum join`)
gum log --level info --structured "Done" ok true  # Fast native structured logging
```

![sdlk gum Retina suite: file browser with syntax-highlighted C preview, sortable benchmark table, rich Markdown format card, syntax-highlighted pager with search and diff, amber multi-line write editor, and light-theme PNG artwork preview](docs/assets/gum-suite.png)

See [docs/widgets-and-gum.md](docs/widgets-and-gum.md) for the full 14/14 subcommand matrix and [docs/sdlk-cli.md](docs/sdlk-cli.md) for the complete `sdlk` CLI reference.

### Shared Ecosystem

`sdl-kitty` shares its core C99 graphics kernel and terminal capability database across projects:
- **[`visionik/libkittyops`](https://github.com/visionik/libkittyops)** (`pip install kittyops`): standalone C99 + Python library (ARM64 NEON + x86_64 AVX2/SSSE3 tile-diff, `a=c` ping-pong scroll-compose, hybrid `libdeflate` + 24-slice parallel zlib).
- **[`visionik/terminal-facts`](https://github.com/visionik/terminal-facts)**: shared `terminals.toml` capability database used by `sdl-kitty` and `pixcell`.
- **[`visionik/pixcell`](https://github.com/visionik/pixcell)** & **[Deft Console](https://github.com/deftai/console)**: Python/Textual inline images, documents, and live browser scrolling powered by the same `libkittyops` kernel.

This repo is a meta-project: the `sdlk` CLI, examples, docs, terminal profiles, `third_party/libkittyops`, `third_party/sdl2-compat`, and an SDL3 submodule (`third_party/SDL` on branch `sdl-kitty-v0`) that contains the driver under `src/video/kitty/` (**42 lines across 4 upstream files**; see [docs/upstream-sdl-diff.md](docs/upstream-sdl-diff.md)).

## Architecture

```mermaid
flowchart LR
    subgraph Apps["Apps & Retina CLI"]
        A1["SDL2 Apps (MAME, ffplay)"]
        A2["SDL3 Apps (Dear ImGui, Nuklear, Demos)"]
        A3["sdlk CLI (14/14 gum drop-ins, sdlk play, 20 live UI styles)"]
    end

    subgraph Intercept["Zero-Modification Interception"]
        S2["Bundled sdl2-compat (SDL_DYNAMIC_API)"]
        S3["Private libSDL3 + src/video/kitty (42-line upstream diff)"]
    end

    subgraph Kernel["Present & Input Engine"]
        TF["terminal-facts + sdl-kitty.toml (XTVERSION & capability probe)"]
        KO["libkittyops (NEON/AVX2 tile-diff, a=c scroll, parallel zlib)"]
        TX["Async PTY Writer (POSIX SHM t=s, o=z zlib, a=f dirty edits)"]
        IN["TTY Input Parser (CSI-u keys, SGR 1006/1016 mouse, SIGWINCH, OSC 52)"]
    end

    subgraph Hosts["Kitty-Graphics Terminals (Local or SSH)"]
        T1["Ghostty"]
        T2["Kitty"]
        T3["iTerm2 3.7+"]
        T4["WezTerm"]
        T5["Rex"]
    end

    A1 --> S2 --> S3
    A2 --> S3
    A3 --> S3
    TF -.-> S3
    S3 --> KO --> TX
    TX -->|"Kitty APC graphics"| Hosts
    Hosts -->|"Keys, Mouse, Resize, Clipboard"| IN --> S3
```

### Frame Present Hot Path

```mermaid
flowchart TD
    F["SDL_UpdateWindowSurface / SDL_RenderPresent"] --> D["SIMD Tile-Diff (ARM64 NEON / x86_64 AVX2)"]
    D -->|"0 changed tiles"| SKIP["Skip Present (0.029 ms)"]
    D -->|"Scrolled + a=c capable"| SC["ROI / Ping-Pong / Single-Frame Disjoint-Strip a=c + Edge Patch (-85-92% wire)"]
    D -->|"Sparse dirty + a=f capable"| AF["Multi-Rect a=f Dirty Edit (0.046 ms, -93% wire)"]
    D -->|"Full frame"| FULL{"Local SHM available?"}
    FULL -->|"Yes (Ghostty, Kitty, iTerm2)"| SHM["POSIX SHM t=s (0.13-0.30 ms; ping-pong on macOS Kitty)"]
    FULL -->|"No (SSH, Rex, WezTerm)"| ZLIB["Hybrid libdeflate / 24-Slice Parallel RFC 1950 zlib (0.42 ms)"]
    SC --> AW["Double-Buffered Async PTY Writer"]
    AF --> AW
    SHM --> AW
    ZLIB --> AW
```

## Status

Software-framebuffer path only (`GetWindowSurface` / `UpdateWindowSurface`). No OpenGL, Vulkan, Metal, or GPU backends yet.

| Feature | Status |
|---|---|
| `SDL_VIDEO_DRIVER=kitty` | yes (forced; never auto-selected) |
| Window surface / software present | yes |
| Transmit: SHM (`t=s`) / zlib (`o=z`) / direct (`t=d`) | yes (probed + profile defaults) |
| Sparse dirty BW (`a=f`) | yes when host probe OK |
| Tile-diff for full soft presents (e.g. MAME) | yes (`SDL_KITTY_FB_DIFF`, default on) |
| Keyboard (CSI-u + legacy) | yes (games + text via flag 16 / `SDL_StartTextInput`) |
| Mouse (SGR 1006 / 1016) | yes |
| Resize (`SIGWINCH`) | yes |
| Per-terminal facts + tuning (TOML, compiled in) | yes (`config/terminals.toml` from [terminal-facts](https://github.com/visionik/terminal-facts), `config/sdl-kitty.toml`) |
| Parallel RFC 1950 zlib + fused diff + async PTY | yes (Apple GCD on macOS, persistent pthread pool on Linux) |
| Driver-level HUD toast (`SDL_KITTY_OVERLAY`) | yes (multi-line, fade, `toggle=F1`, live `file=` trigger) |
| OpenGL / Vulkan / Metal / 3D GPU | **no** (software framebuffer & 2D `SDL_RENDER_DRIVER=software` only) |

### Honest Limitations (What Doesn't Work Yet)

- **No 3D GPU / OpenGL / Vulkan / Metal:** Only software framebuffers (`GetWindowSurface`) and 2D `SDL_Renderer` software rendering (`SDL_RENDER_DRIVER=software`) work. 3D games and apps requiring an OpenGL/Vulkan/Metal context will not run.
- **Kitty-graphics terminal required:** Works in **Ghostty**, **Kitty**, **WezTerm**, **iTerm2**, and **Rex**. Does not work in Apple Terminal, Windows Terminal, or plain xterm/VT100.
- **Terminal-specific quirks:** **WezTerm** lacks `a=f` display refresh until upstream [#8281](https://github.com/wezterm/wezterm/issues/8281) (falls back to full-frame updates); **Ghostty** requires 1.4+ for `a=f` dirty edits; **Rex** has a 10 MiB image storage cap and uses direct `o=z` (no SHM).
- **Over SSH:** Graphics, keyboard/mouse, and OSC 52 clipboard work over SSH (auto-switching to parallel `o=z` level 4 + non-blocking `async_drop`). **Audio is not tunneled over SSH** (plays on the remote host running SDL), and `a=c` scroll-compose auto-disables when `async_drop` is active (pass `SDL_KITTY_ASYNC_DROP=0` to force `a=c` on fast LAN links).
- **SDL2 interception (`sdl2-compat`):** `sdlk run` works on dynamically linked SDL2 binaries via `SDL_DYNAMIC_API` (verified on Homebrew `ffplay` and MAME); statically linked SDL2 binaries cannot be intercepted.

### Performance

40-pass optimization campaign ([docs/perf-journal.md](docs/perf-journal.md)) measured end-to-end over a real `openpty()` PTY (Apple Silicon macOS, Release):

| Workload | Baseline | Optimized | Speedup | Wire Saved |
|---|---:|---:|---:|---:|
| Static 720p (`tile-diff` skip) | 0.146 ms/f | **0.029 ms/f** | **5×** | — |
| Sparse MAME 720p (`a=f` + `o=z`) | 5.244 ms/f | **0.046 ms/f** | **114×** | **-41%** |
| 2-corner MAME 720p (multi-rect `a=f`) | 7.517 ms/f | **0.053 ms/f** | **142×** | **-97%** |
| Scrolling MAME 720p (`o=z` parallel) | 7.481 ms/f | **0.423 ms/f** | **18×** | — |
| Scrolling MAME 1080p (`o=z` parallel) | 16.881 ms/f | **0.758 ms/f** | **22×** | — |
| Dear ImGui dirty 720p (`a=f` + `o=z`) | 7.473 ms/f | **0.048 ms/f** | **156×** | **-93%** |
| Fireworks RGBA 720p (`a=f`) | 12.212 ms/f | **0.075 ms/f** | **163×** | **-97%** |

See [CHANGELOG.md](CHANGELOG.md) for recent changes.

## Docs

- [Retina Shell Widgets & Standalone `sdlk gum` Drop-In Guide](docs/widgets-and-gum.md) — full 14/14 `gum` drop-in matrix, themes & keyboard shortcuts
- [`sdlk` CLI Reference](docs/sdlk-cli.md) — `config`, `doctor --json`, `mame`, `completions`, and automation flags
- [How We Hit 0.3 ms 1080p Terminal Presents](docs/blog-0.3ms-terminal-presents.md) — technical architecture & benchmark deep-dive
- [Running Real SDL2/SDL3 Apps & SDL over SSH](docs/apps-and-ssh.md) — verified apps (`MAME`, `ffplay`, Dear ImGui, Nuklear) and X11-free SSH guide
- [Upstream SDL3 Diff & Integration Notes](docs/upstream-sdl-diff.md) — 42-line upstream footprint & driver map
- [Performance optimization journal](docs/perf-journal.md) — 40-pass benchmark & architecture log
- [Framebuffer placement, mouse, and Rex lessons](docs/framebuffer-placement-and-mouse.md)
- [Terminal features & fixes](docs/terminals.md) — per-host matrix
- [Terminal profiles](docs/terminal-profiles.md) — facts (`config/terminals.toml`, shared) and tuning (`config/sdl-kitty.toml`)
- [Capability optimizations](docs/optimizations.md) — dirty rects, probes, transmit
- [Keyboard](docs/keyboard.md)
- [Design notes](docs/design.md)
- [TODO](TODO.md) — living backlog

## Build

Requires CMake ≥ 3.16, a C toolchain, zlib, and a Kitty-capable terminal to run demos.

```bash
git clone --recurse-submodules https://github.com/visionik/sdl-kitty.git
cd sdl-kitty
cmake -S . -B build
cmake --build build -j
```

If you already cloned without submodules:

```bash
git submodule update --init --recursive
```

### CMake options

| Option | Default | Meaning |
|---|---|---|
| `SDL_KITTY_BUILD_EXAMPLES` | `ON` | Build in-tree demos |
| `SDL_KITTY_BUILD_IMGUI` | `ON` | Build Dear ImGui `imgui_sdlrenderer3` (needs `third_party/imgui`) |
| `SDL_KITTY_BUILD_NUKLEAR` | `ON` | Build Nuklear `nuklear_sdl3_renderer` (needs `third_party/Nuklear`) |
| `SDL_KITTY_BUILD_SDL2_COMPAT` | `ON` | Build bundled `sdl2-compat` (`libSDL2`) so `sdlk run` supports SDL2 apps |
| `SDL_KITTY_RUNTIME_DEBUG` | `OFF` | Compile present/probe/key/mouse debug logs (`SDL_KITTY_DEBUG=1` at run) |
| `SDL_KITTY_PERF_ACK` | `OFF` | Compile optional wait for `Gi=;OK` after full `a=T` (`SDL_KITTY_PERF_ACK=1`) |

Release builds leave both debug options **OFF** so env debug flags are no-ops and presents stay quiet (`q=2` on the APC hot path).

```bash
cmake -S . -B build -DSDL_KITTY_RUNTIME_DEBUG=ON -DSDL_KITTY_PERF_ACK=ON
```

### Tests

```bash
ctest --test-dir build -R kitty --output-on-failure
```

## Run examples

Must run in a real terminal (stdout is a TTY):

```bash
./scripts/run-with-kitty-sdl.sh ./build/solid_present
./scripts/run-with-kitty-sdl.sh ./build/mouse_paint
./scripts/run-with-kitty-sdl.sh ./build/fireworks
./scripts/run-with-kitty-sdl.sh ./build/key_probe

# Interactive soak menu (any Kitty-capable host); quit each demo to return:
./scripts/kitty_soak.sh
./scripts/kitty_soak.sh --once dirty
./scripts/kitty_soak.sh --list
```

Or, when linked to the built lib:

```bash
SDL_VIDEO_DRIVER=kitty ./build/solid_present
```

| Demo | Notes |
|---|---|
| `solid_present` | Full-frame color smoke |
| `static_present` | Identical frames (upload_skip / tile-diff) |
| `dirty_rects_demo` | Sparse dirty rects + periodic full tint |
| `mouse_paint` | Left-drag paints; q/Esc quits |
| `dvd_sprite` / `dvd_bounce` | Motion + dirty presents |
| `fireworks` | Rockets over `examples/assets/lake_night.png` |
| `alpha_blit` | RGBA `f=32` translucent discs |
| `atlas_sprites` | Multi-placement APC demo (not the FB driver path) |
| `key_probe` | Physical keyboard CSI-u check |
| `imgui_sdlrenderer3` | Official Dear ImGui SDL3 + SDL_Renderer demo (software under kitty) |
| `nuklear_sdl3_renderer` | Official Nuklear SDL3 + SDL_Renderer demo (software under kitty) |

Working paint snapshots: `examples/mouse_paint_fullpane/`, `examples/mouse_paint_1to1/`.

### Immediate-mode UI under kitty (ImGui / Nuklear)

Only the **SDL_Renderer** path works (`SDL_RENDER_DRIVER=software`). GPU backends need a real graphics context.

```bash
cmake --build build --target imgui_sdlrenderer3 nuklear_sdl3_renderer
./scripts/run-imgui-kitty.sh     # stderr → /tmp/imgui-kitty.err
./scripts/run-imgui-card.sh      # ImGui in TUI card (VIEWPORT; docs/tui-card.md)
./scripts/sdl-kitty-ask.sh [--multi] "Question?" "A" "B" ...
                             # radio/checkbox card → exit status = choice
./scripts/run-nuklear-kitty.sh   # stderr → /tmp/nuklear-kitty.err
```

- ImGui: `third_party/imgui/examples/example_sdl3_sdlrenderer3` (+ other GPU examples unused here)
- Nuklear: `third_party/Nuklear/demo/sdl3_renderer`

## DynAPI override

Point an existing SDL3 binary at this build:

```bash
export SDL3_DYNAMIC_API=/absolute/path/to/build/third_party/SDL/libSDL3.dylib  # or .so
export SDL_VIDEO_DRIVER=kitty
./some-sdl3-app
```

On macOS, `DYLD_LIBRARY_PATH=…/build/third_party/SDL` also works for apps that load `libSDL3` by name (e.g. a local MAME soft build).

## Useful env

| Env | Effect |
|---|---|
| `SDL_VIDEO_DRIVER=kitty` | Select this driver |
| `SDL_KITTY_TRANSMIT=shm\|zlib\|direct` | Force transmit medium |
| `SDL_KITTY_ZLIB_LEVEL=1..9` | Override zlib/libdeflate level (auto: 3 parallel / 1 serial; auto-picks 4 over `SSH_CONNECTION`) |
| `SDL_KITTY_ASYNC_DROP=0\|1` | Non-blocking latest-frame drop mailbox for full `a=T` frames (auto-on over `SSH_CONNECTION`) |
| `SDL_KITTY_HUD=1\|SPEC` | Show live glassmorphic performance HUD (`F12` toggles, `Shift+F12` cycles corners; `pos=top-right\|top-left\|bottom-left\|bottom-right;theme=tokyo\|catppuccin\|amber\|nord\|light`) |
| `SDL_KITTY_CAPTURE_DIR=DIR` | Output directory for `F10` lossless PNG screenshots & `Shift+F10` MP4 video capture (default `~/Pictures/sdl-kitty`) |
| `SDL_KITTY_OVERLAY=SPEC` | Translucent Geist-TTF HUD toast over any SDL app: `pos=bottom\|top\|center\|...;delay=0.3s;duration=30s;fade=0.6s;toggle=F1;file=/path;theme=tokyo\|amber\|nord\|light;text=Line 1\nLine 2` |
| `SDL_KITTY_ASK_THEME` / `STYLE` / `FONT_SIZE` / `FONT` | Customize `sdlk` widgets: 6 themes (`tokyo`, `catppuccin`, `nord`, `amber`, `light`, `omarchy`), 20 UI styles (`mica`, `aqua`, `platinum`, `cube`, `minimal`, `neon`, `beos`, `teenage`, `brutal`, `lcars`, `sgi`, `eink`, `motif`, `blueprint`, `scope`, `amiga`, `win95`, `tufte`, `gem`, `omarchy`), default embedded Geist font |
| `SDLK_CENTER=1` / `SDLK_FULLSCREEN=1` | Override default inline 1:1 physical Retina strip positioning for interactive `sdlk` widgets |
| `SDL_KITTY_PINGPONG=0\|1` | Double-buffer image IDs (`i=1 <-> i=2`) on full `a=T` frames (auto-enabled on macOS Kitty) |
| `SDL_KITTY_FB_MAX` / `FB_FIXED` | Cap or fix framebuffer size |
| `SDL_KITTY_PLACE_ASPECT=1` | Letterbox the stretched FB in the pane, keeping its aspect ratio |
| `SDL_KITTY_RESIZE_SETTLE_MS=N` | Refit after a resize only once the size has been still for N ms |
| `SDL_KITTY_DIRTY_BW=0\|1` | Force sparse `a=f` off/on |
| `SDL_KITTY_PROFILES` | Tuning file(s) in `sdl-kitty.toml` format, `:`-separated |
| `SDL_KITTY_FACTS` | A `terminals.toml` instead of the compiled-in facts |
| `SDL_KITTY_XTVERSION=0` | Recognise the terminal from the environment only |
| `SDL_KITTY_DEBUG=1` | Logs (needs `-DSDL_KITTY_RUNTIME_DEBUG=ON`) |

Profiles and more overrides: [docs/terminal-profiles.md](docs/terminal-profiles.md).

## Layout

- `third_party/SDL` — SDL3 fork with `src/video/kitty/` (branch `sdl-kitty-v0`)
- `config/terminals.toml` — facts about terminals, vendored from [terminal-facts](https://github.com/visionik/terminal-facts) (`scripts/update_facts.py`)
- `config/sdl-kitty.toml` — sdl-kitty's tuning, keyed by the same terminal ids
- `examples/` — smoke demos
- `tests/` — unit tests for kitty helpers
- `scripts/` — runners and probes
- `docs/` — design and host notes

## Host notes (short)

- **Ghostty ≥1.4 / tip** — full SHM + `a=f` dirty edits (100% Kitty graphics in 1.4.0); ≤1.3.1 uses full `a=T`
- **Kitty** — full SHM + `a=f`; `sdlk` enables `SDL_KITTY_PINGPONG=1` on macOS OpenGL 4.1 for zero-flash SHM presents
- **iTerm2 ≥3.7.7** — local SHM full frames (`~0.13 ms` presents verified on 3.7.9) and `o=z` over SSH; no sparse `a=f`
- **Rex** — `o=z` parallel zlib + `a=f` dirty edits + `a=c` scroll-compose (`CSI 14t` pixel queries; 10 MiB storage cap)
- **WezTerm** — `o=z` zlib (no macOS SHM `#8063`, no `a=f` display refresh `#8281`); set `enable_kitty_keyboard = true` in `wezterm.lua` for full game key press/release events

## License

[zlib License](LICENSE.txt) — same terms as [SDL 3](https://github.com/libsdl-org/SDL/blob/main/LICENSE.txt).

SDL 3 itself remains Copyright (C) 1997-2026 Sam Lantinga; see `third_party/SDL/LICENSE.txt`.
