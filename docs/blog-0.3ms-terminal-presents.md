# How We Hit 0.3 ms 1080p Terminal Presents in SDL3

*Engineering notes from a 40-pass PTY optimization campaign, a 10-ROM 1080p MAME benchmark, and extracting [`libkittyops`](https://github.com/visionik/libkittyops).*

---

## Why Terminal Graphics Usually Feel Sluggish

The Kitty graphics protocol lets a terminal render arbitrary RGBA/RGB bitmaps at full Retina resolution. On paper, pushing 60 fps should be easy. In practice, naive terminal graphics drivers choke at 10–15 fps at 1080p for five compounding reasons:

1. **Full-frame re-uploads on every tick:** A 1920×1080 RGB24 frame is **6.22 MB raw** (~8.3 MB Base64). At 60 fps that's **500 MB/s** through a kernel PTY pipe and a single-threaded terminal VT parser.
2. **4 KiB APC chunk fragmentation:** Slicing a 300 KB frame into 100+ tiny `m=1` escape codes adds syscall, parser, and mutex overhead per chunk — even though Kitty accepts 256 KiB APCs and Ghostty accepts 65 MiB.
3. **Single-threaded compression & pixel swizzle:** Running `XRGB8888 → RGB24`, dirty diffing, `zlib`, and Base64 serially on the app's main thread burns 15–25 ms before a single byte hits the PTY.
4. **Synchronous PTY writes:** Blocking `write()` on the main thread stalls the game loop whenever the terminal emulator takes 4 ms to upload a texture to the GPU.
5. **Scrolling defeats naive dirty-rect diffing:** Scroll a 1080p screen by 8 pixels and 100% of pixels change — turning a 1% dirty update into a 100% full-frame upload.

Here's how we dismantled all five in [`sdl-kitty`](https://github.com/visionik/sdl-kitty) and extracted the core into [`libkittyops`](https://github.com/visionik/libkittyops) (now powering both SDL3 and Python/Textual via [`pixcell`](https://github.com/visionik/pixcell) / Deft Console).

---

## 1. Fused SIMD Convert + Multi-Rect Tile Diff

Games like MAME present a full `SDL_Surface` every frame with no dirty-rect hints. Instead of converting the entire framebuffer and then diffing a second time (burning 2× memory bandwidth):

- We fuse **XRGB8888 → RGB24/RGBA32 conversion + 32×32 tile dirty detection + exact 1-pixel bounding trim** into a **single parallel pass** (Apple GCD on macOS, persistent pthread pool on Linux, Win32 threads on Windows).
- Clean 32×32 tiles are **read-only** — zero writes to the shadow buffer, preserving L1/L2 cache.
- Vectorized with **ARM64 NEON** (`vld4q_u8` / 16-px nibble-mask exact X-trim) and runtime-dispatched **x86_64 AVX2 / SSSE3** (`__builtin_cpu_supports` on GCC/Clang, `__cpuidex` + `_xgetbv` on MSVC).
- Row-major streaming beats tile-major traversal by 2× (0.09 ms vs 0.18 ms on Metal Slug 1080p) because hardware prefetchers stay locked onto contiguous scanlines.
- Up to 16 dirty regions are coalesced with a bloat guard (`coalesce_max_bloat`) and sent as parallel **`a=f` in-place frame edits** (`o=z`), eliminating full-frame uploads on HUDs, cursors, and sparse arcade motion.

**Result:** 1080p static/sparse diff drops to **0.09–0.12 ms**; 2-corner MAME 720p drops from **7.52 ms → 0.057 ms (132× faster, -97% wire)**.

---

## 2. Hybrid `libdeflate` + 24-Slice Parallel RFC 1950 Zlib

Standard `zlib` is single-threaded (~180 MB/s at level 1). We split compression into two regimes:

- **Small & medium dirty rects (`< 224 KiB`) and multi-rect batches:** statically linked **`libdeflate`** (~2× faster than zlib with smaller output).
- **Large frames (`≥ 224 KiB`):** up to **24 parallel raw-deflate slices** (`deflateInit2(..., -15)`), each packing its own strided row band L2-hot directly into deflate, terminated with `Z_SYNC_FLUSH` (`00 00 ff ff`), concatenated into one valid RFC 1950 zlib stream using `adler32_combine()`.
- Every Kitty/Ghostty/Rex/WezTerm terminal decodes this standard RFC 1950 stream natively with zero changes.

**Result:** 1080p scrolling zlib present drops from **16.88 ms → 0.76–0.88 ms (~20× faster)**, and 1080p static document pages in `pixcell` drop from **9.19 ms (Pillow PNG) → 1.15 ms (8× faster, 1 APC)**.

---

## 3. Terminal-Side Scroll Compose (`a=c` Ping-Pong) + Zero-Memcpy Backoff

For scrolling games (Metal Slug, 1942, Gradius) and scrolling browsers/documents (`pixcell.BrowserView`):

1. **Edge-transition 1D scroll detection:** Hash rows (or columns) and match *edge-transition* rows (`hash[y] != hash[y-1]`) outward from `|d| = 1`. Using edge transitions avoids harmonic false positives on periodic 24px/32px arcade tilemaps and blank margins.
2. **Ping-pong GPU compose (`a=c`):** Maintain two frames (`r=1` ↔ `r=2`) inside the terminal's image storage. Emit one 60-byte `a=c` command to shift the surviving rectangle inside the terminal's GPU memory, send `a=f` patches **only** for the newly exposed border strip + moving foreground sprites/HUD ghosts, and flip with `a=a`.
3. **Zero-memcpy adaptive backoff:** On non-scrolling scenes (title screens, Galaga, 3D video), after 4 consecutive misses the detector backs off to probing 1 frame in 30 — **and skips snapshotting `prev_rgb_scratch` during backoff**, yielding **0.00 ms overhead** on non-scrolling workloads.

**Result:** On `pixcell` browser scrolling, `a=c` cuts encode time **4–12×** and wire bandwidth **4–51×**.

---

## 4. Async PTY Writer, SHM Slot Pool, and Terminal Facts

- **Depth-1 double-buffered async PTY writer** overlaps frame N+1 CPU encoding with frame N kernel PTY drain, with strict flush barriers on deletes/resize/teardown. Over `SSH_CONNECTION`, `SDL_KITTY_ASYNC_DROP=1` swaps the latest full frame instead of queuing stale frames behind a slow WAN link.
- **Background POSIX SHM pool (`t=s`)** pre-creates and `mmap`s the next shared-memory buffer off the main thread on terminals that support SHM (Kitty, Ghostty, iTerm2).
- **Shared terminal facts ([`terminal-facts`](https://github.com/visionik/terminal-facts)):** Instead of hardcoding terminal quirks per project, `sdl-kitty` and `pixcell` share one `terminals.toml` recording measured facts (`kitty.max_escape_bytes`, `kitty.storage_bytes`, `kitty.frame_edit`, `kitty.shm`, `kitty.fastest_format`).

Along the way we also filed and documented upstream terminal issues we hit during real soaks:
- WezTerm `a=f` GPU hash invalidation ([#8281](https://github.com/wezterm/wezterm/issues/8281)) & macOS `t=s` SHM `ENXIO` ([#8063](https://github.com/wezterm/wezterm/pull/8063))
- Ghostty 1.3.1 vs 1.4.0 `a=f` support & 65 MiB APC limit
- Kitty's 256 KiB `MAX_ESCAPE_CODE_LENGTH` limit (silently drops longer APCs)
- Rex's 10 MiB image storage cap & silent `a=f` behavior

---

## Measured Results

### End-to-End `openpty()` Suite (Apple Silicon, Release)

| Workload | Baseline | Optimized | Speedup | Wire Saved |
| --- | ---: | ---: | ---: | ---: |
| Static 720p (`tile-diff` skip) | 0.146 ms/f | **0.029–0.042 ms/f** | **5×** | 100% |
| Sparse MAME 720p (`a=f` + `o=z`) | 5.244 ms/f | **0.046–0.087 ms/f** | **60–114×** | **-41%** |
| 2-corner MAME 720p (multi-rect `a=f`) | 7.517 ms/f | **0.053–0.057 ms/f** | **132–142×** | **-97%** |
| Scrolling MAME 720p (`o=z` parallel) | 7.481 ms/f | **0.423–0.442 ms/f** | **17–18×** | **-98.8% vs direct** |
| Scrolling MAME 1080p (`o=z` parallel) | 16.881 ms/f | **0.758–0.879 ms/f** | **19–22×** | **-98.9% vs direct** |
| Dear ImGui dirty 720p (`a=f` + `o=z`) | 7.473 ms/f | **0.047–0.048 ms/f** | **156×** | **-93%** |
| Fireworks RGBA 720p (`a=f`) | 12.212 ms/f | **0.065–0.075 ms/f** | **163–188×** | **-97%** |

### Real 10-ROM 1080p MAME Campaign (Live in Rex)
Across 10 arcade titles (`mslug`, `1942`, `galaga`, `robby`, `dkong`, `pacman`, `sf2`, `outrun`, `rtype`, `gng`) at 1920×1080:
- **Present time:** -34% to -37% (`0.28 ms/f` on Metal Slug)
- **Live HUD overhead:** -77%
- **Wire bytes:** -21% to -27%
- **Host terminal CPU:** -57% to -81%

---

## What Doesn't Work Yet (Honest Limitations)

- **Software framebuffer only:** No OpenGL, Vulkan, Metal, or 3D GPU apps yet — only `GetWindowSurface` and 2D `SDL_RENDER_DRIVER=software`.
- **Requires a Kitty-graphics terminal:** Ghostty, Kitty, WezTerm, iTerm2, or Rex (not Apple Terminal or Windows Terminal).
- **Per-terminal caveats:** WezTerm currently needs upstream [#8281](https://github.com/wezterm/wezterm/issues/8281) before `a=f` dirty edits repaint; Ghostty needs 1.4+ for `a=f`; Rex has a 10 MiB storage limit and direct `o=z` only.
- **Audio over SSH:** Graphics, input, and OSC 52 clipboard work over SSH (auto-switching to parallel `o=z` level 4 + non-blocking `async_drop`), but audio plays on the remote host running SDL.

---

## Try It in 15 Seconds

```bash
brew tap visionik/tap
brew install visionik/tap/sdl-kitty
sdlk demo                  # Fireworks, Dear ImGui, mouse paint
sdlk mame-roms             # Free legal ROMs from mamedev.org
sdlk mame --hud robby      # Play in your terminal with live perf HUD
sdlk run ffplay -an video.mp4  # Run unmodified dynamically-linked SDL2/SDL3 apps
```

Or install the standalone Python accelerator (`pip install kittyops`, wheels for macOS arm64/x86_64, Linux x86_64/aarch64, and Windows x64) used by [`pixcell[fast]`](https://github.com/visionik/pixcell) and [Deft Console](https://github.com/deftai/console).
