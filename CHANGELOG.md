# Changelog

All notable changes to this project are documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/).

## [0.9.0] — 2026-12-01

### Added
- **20 UI design languages, OS Time Machine, live Retina charts & `a=c` scroll-compose:** full style library (`sdlk styles`, `sdlk chart --live`), `terminal-facts` sync, `sdlk --split` / `--ssh` helpers, zero-TTY `--export-png`, AX JSON/schema/facts CLI endpoints, and automated multi-terminal PTY E2E & pixel-exact matrix testing.
- **Era-authentic fonts & 1:1 physical Retina ImGui demo (`examples/imgui_sdlrenderer3_main.cpp`):** live theme and style switching with crisp 1:1 physical pixel rendering.
- **SHM-fallback zlib profiles (`config/sdl-kitty.toml`):** enabled `prefer_zlib = true` fallback on Kitty, Ghostty, and iTerm2 when local SHM is unavailable (local SHM still takes priority; prevents multi-MB uncompressed Base64 fallback over SSH/containers/sandboxes — up to `99×` faster MAME / `23×` faster `ffplay` in SHM-fallback mode).

### Performance
- **Parallel multi-band `libdeflate` `a=f` pipeline (`third_party/SDL`, `third_party/libkittyops`):** zero-copy contiguous bands, adaptive raw bypass on incompressible bands, full-frame multi-band updates (including over `pingpong` with per-worker `m=1..0` chunking, halving Kitty GPU RAM), large single-rect splitting (`>= 128 KB`), 2+ multi-rect parallel waves, NEON `libdeflate_adler32`, and full-core slice scaling (`>= 1 MiB`, `KITTY_MR_MAX=24`) — cutting `ffplay` Mandelbrot `present_ms` `2.2×` on Rex and `7.7×–8.5×` on Kitty SSH.
- **4 MiB async PTY staging & multi-chunk `a=T` (`third_party/SDL`):** raised async stage cap from `1 MiB → 4 MiB` with atomic pingpong `a=d` batching, eliminating 1080p/Retina blocking PTY stalls (`5.2×` faster 1080p Mandelbrot).
- **1-frame zero-RAM in-place `a=c` scroll & wide temporal scroll hints (`third_party/libkittyops`, `third_party/SDL`):** 2-slot wide temporal shift-hint (`±1, 2×, /2, ±2`, `16×–30×` faster), sub-phase de-aliased shift verification, 2-half multi-segment fallback, inline NEON64 row-major shifted diff (6 P-core cap), cost-gated 2200-strip 1F cap (cutting 1080p scrolling `21.4×` faster / `36.4×` smaller wire under 10 MB caps), and contiguous vertical-band `prev_rgb_scratch` snapshots (`-27.4%` mean / `-41.1%` p95 on Retina live charts).
- **NEON64 SIMD & parallel primitives (`third_party/libkittyops`, `third_party/SDL`):** 8-lane parallel `kops_fast_hash64` (`2.8×`), 4..6-worker parallel NEON64 Base64 (`2.27×` at 2 MiB), parallel NEON RGB/RGBA surface convert & `CheckChanged`/`CheckAndPack` (`2.1×–2.45×`), single-pass NEON64 tmux DCS wrapping (`21×`), and zero-alloc coalesced tmux writes.

### Fixed
- **Live `SIGWINCH` pane resize for panels & `extends` resolution in `sdlk facts`.**

## [0.8.2] — 2026-11-29

### Added
- **`sdlk play` (`scripts/sdlk`):** play any local video/audio/GIF (`sdlk play movie.mp4`), direct media URL (with optional `yt-dlp` resolution), live terminal webcam (`sdlk play webcam` — macOS `avfoundation` / Linux `v4l2`), or zero-download procedural visuals (`mandelbrot`, `life`, `testsrc`) straight inside your terminal via unmodified `ffplay` → bundled `sdl2-compat` → `SDL_VIDEO_DRIVER=kitty`. Supports `--hud`, `--mute`/`-an` (auto-enabled over SSH), `--loop`, `--ss`, `--timeout`, `--dry-run`, interactive Retina picker when invoked with no args, and bash/zsh/fish completions.

### Fixed
- **Bundled `starfield` and `dvd_bounce` demos (`examples/starfield.c`, `examples/dvd_bounce.c`):** removed hardcoded `setenv("SDL_KITTY_TRANSMIT", "direct", 1)` (which broke SHM/zlib negotiation), removed raw `STDOUT_FILENO` `"ASCII:"` writes and black waiting screens (`phase = 0`), enabled `SDL_WINDOW_RESIZABLE`, and switched `starfield` to `SDL_MapSurfaceRGB()` + live surface dimensions.

## [0.8.1] — 2026-11-29

### Fixed
- **Cross-terminal verification across Ghostty, Kitty, WezTerm, iTerm2, and Rex:**
  - **Kitty (macOS OpenGL 4.1):** auto-enable `SDL_KITTY_PINGPONG=1` in `scripts/sdlk` to eliminate same-ID `(i=1, p=1)` SHM replacement flicker while keeping full SHM speed; skip unnecessary 2× pixel doubling when `TIOCGWINSZ` already reports true 2× Retina (`px_w >= 2000`).
  - **iTerm2 (3.7.9):** default `SDL_KITTY_TRANSMIT=shm` locally (`~0.13ms` mean presents!) and `zlib` over SSH so missed SHM probes never fall back to raw 2 MiB `t=d` base64 (which overflows iTerm2's escape buffer).
  - **WezTerm & nested terminal launches:** scrub stale parent-terminal env vars (`REX_SESSION`, `KITTY_WINDOW_ID`, `GHOSTTY_RESOURCES_DIR`, `WEZTERM_EXECUTABLE`, `ITERM_SESSION_ID`) at `sdlk` startup when `TERM_PROGRAM` identifies the active terminal — preventing WezTerm/iTerm2 spawned from Rex/Kitty/Ghostty from matching the parent's profile and sending unsupported `a=f` dirty edits; cap WezTerm inline strip width at `1280px` for snappy full-frame zlib updates.
  - **Rex `TIOCGWINSZ` guard:** keep `CSI 14t` pixel queries on Rex (honoring `terminals.toml` `window.ioctl_pixels = false`) while using fast zero-round-trip kernel `TIOCGWINSZ` on Kitty, Ghostty, WezTerm, and iTerm2.
  - **Inline Retina typography & proportions:** target `1.15 × cell_h` (floor `22px`) in `responsive_font_size()` and cap inline strip width at `1800px / 132 cols` so cards stay crisp and balanced even on 240-column ultrawide terminals.

## [0.8.0] — 2026-11-29

### Added
- **6 live-switchable UI design languages (`Ctrl+Y`, `--style`, `sdlk config set style`):**
  - `mica` *(default)*: Fluent/Mica aesthetic with right `— □ ×` caption strip, short left accent pill on focus rows, crisp 5px beveled buttons, thin progress rail, and double-ring slider thumb.
  - `aqua`: Liquid Glass translucent frosted sheet over an 18-ring Gaussian aurora bokeh backdrop, 3 left colored traffic-light dots, glossy capsule focus, and liquid pill CTA.
  - `platinum`: Classic 90s desktop chrome with 6-line titlebar pinstripes, top-left close box + top-right zoom & collapse boxes, sunken 3D well, double-ringed default Confirm button, and barber-pole striped progress bar.
  - `cube`: NeXTSTEP-inspired workstation look with solid jet-black titlebar (`_` miniaturize, `×` close), chiseled 0px 2-tone bevels, and return-key `↩` mark on primary CTA.
  - `minimal`: Swiss / Dieter Rams editorial layout with zero chrome, hairline rules, and bare typographic shortcuts.
  - `neon`: Perspective floor grid, scanlines, 45° chamfered octagonal HUD, 3-pass additive bloom, corner targeting brackets, diamond reticle, and laser `>` focus rail.
  - Orthogonal to all 5 color themes (`Ctrl+T`); `Ctrl+S` persists both active style (`SDL_KITTY_ASK_STYLE`) and theme (`SDL_KITTY_ASK_THEME`).
- **Inline 1:1 physical Retina strip default (`scripts/sdlk`):** interactive widgets (`ask`, `confirm`, `input`, `slider`, `progress`, `file`, `table`, `write`, `pager`) now flow inline directly below terminal text via `CSI 14t` + `DSR \033[6n`, render at exact 1:1 physical Retina pixels matching native terminal glyph size, and cleanly reclaim only their strip on exit without wiping scrollback (`SDLK_CENTER=1` or `SDLK_FULLSCREEN=1` to opt out).
- **6-panel style showcase (`docs/assets/styles-showcase.png`)** and automated `test_ui_styles` assertions in `tests/kitty_sdlk_widgets_test.py` verifying all 6 distinct renders and live `Ctrl+Y` CSI-u morphing.

### Fixed
- **Cached backdrop vector strokes (`GlassFrameCache::blit()`):** call `bg_dl._SetPixelDensity(1.0f)` after `_ResetForNewFrame()` so all `AddLine`/`AddPolyline`/`AddRect` strokes in cached style backdrops render crisply.
- **Cross-terminal Retina scaling & flicker elimination:** use `SDL_KITTY_PLACE_CELLS=1` with exact 1:1 `fb_w = vp_cols * cell_w` capping, double 1× macOS `CSI 14t` logical dimensions to 2× Retina pixels, and align `responsive_font_size()` (`0.96 × cell_h`) and table cell sizes (`0.90×` / `0.82×`) to match surrounding terminal text across Ghostty, Kitty, WezTerm, iTerm2, and Rex.
- **macOS bash 3.2 `CSI 14t` / `DSR 6n` escape parsing:** read with `IFS= read -r -d 't'` / `-d 'R'` to eliminate 100ms stalls and stray `\033` bytes.

## [0.7.1] — 2026-11-29

### Added
- **Zero-dependency multi-language syntax highlighting (`examples/sdl_kitty_gum_widgets.hpp`):** tokenizes keywords, strings, numbers, preprocessor directives, `@decorators`, types, function calls, and comments across C/C++, Rust, Go, Python, Swift, JS/TS, Shell, SQL, and JSON/TOML — wired into `sdlk file` source previews, `sdlk pager` (with unified diff `+`/`-`/`@@` auto-detection), and `sdlk format` code cards & fenced blocks.
- **Rich Markdown rendering in `sdlk format`:** inline `` `code` `` pills (including inside `##`/`###` headings), `**bold**` emphasis, emerald vector `- [x]` / `- [ ]` checkboxes, and proportional glass Markdown tables.
- **Live `SIGWINCH` terminal resize & fill-horizontal / vertical-optimized layout:** removed static `SDL_KITTY_FB_FIXED`/`SDL_KITTY_VIEWPORT` locks from interactive `sdlk` runners, enabled `SDL_WINDOW_RESIZABLE` with 40ms `SDL_KITTY_RESIZE_SETTLE_MS`, added `responsive_font_size()` (`16–28px`), and updated `compute_glass_card_bounds()` + `GlassFrameCache` so every widget always fills horizontally while optimizing vertical card height for its content and centering cleanly inside the ambient backdrop.
- **Click-to-caret mouse editing in `sdlk write`:** clicking anywhere inside the editor well places the cursor at the exact proportional-font row and column.
- **README & hero showcase refresh:** added 6-panel Retina showcase (`docs/assets/gum-suite.png`) and expanded `tests/kitty_sdlk_widgets_test.py` to **50 automated assertions** including live `SIGWINCH` resize tests (`1000×640 → 1560×920 → 760×480`).

### Fixed
- **macOS bash 3.2 `sdlk upgrade` exit warning (`scripts/sdlk`):** shell-escape literal `tmpdir` at trap registration time and clear `trap - RETURN` in `cmd_upgrade` and `_progress_wrap_cmd`, preventing `tmpdir: unbound variable` under `set -u`.
- **Python 3.12 test compatibility (`tests/kitty_sdlk_widgets_test.py`):** clear `p.stdin = None` after `p.stdin.close()` prior to `communicate()`.

## [0.7.0] — 2026-11-29

### Added
- **100% standalone, zero-dependency Retina `sdlk gum` drop-in suite (14/14 Charm `gum` subcommands — `alias gum='sdlk gum'`):**
  - **Tier 1 (Full Interactive Retina Glass Panels — `examples/sdl_kitty_gum_widgets.hpp`):**
    - `sdlk file` / `gum file`: Finder-style file browser with vector folder/image/code/file icons, breadcrumb header, `.` hidden toggle, `/` fuzzy filter, `h`/`l` navigation, `--all`/`--directory`/`--file`, and live right-pane PNG/BMP artwork, syntax-tinted code, and directory previews.
    - `sdlk table` / `gum table`: RFC-4180 CSV/TSV data table (`--separator`, `--return-column`, `--print`) with clickable numeric/lexicographic sortable column headers, proportional auto-widths, `/` cross-column filter, and `O(visible)` viewport culling.
    - `sdlk write` / `gum write`: multi-line Retina glass editor (`--show-line-numbers`, `--char-limit`, `--placeholder`, `--value`, `Ctrl+V` clipboard paste, `Ctrl+D` / `Ctrl+Enter` / `Submit` pill).
    - `sdlk pager` / `gum pager`: smooth-scrolling `O(visible)` document & diff viewer (`--show-line-numbers`, git-diff & Markdown syntax coloring, live `/` search with match-count pill and `n`/`N` jump, `j`/`k`/`Space`/`g`/`G`, glass scrollbar & fade vignettes).
    - `sdlk confirm` / `gum confirm`: centered Yes/No glass modal (`--affirmative`, `--negative`, `--default`, `--json`, instant `Y`/`N` keys).
    - `sdlk input` / `gum input`: Raycast-style single-line glass input (`--placeholder`, `--value`, `--password`, `--char-limit`, `Ctrl+V` paste).
    - `sdlk spin` / `gum spin`: liquid-gradient indeterminate comet spinner wrapping any command (`--title`, `--show-output`, `--show-error`).
    - `sdlk ask` / `gum choose` / `gum filter`: `--limit N`, `--selected A,B`, `Ctrl+A` select-all / `Ctrl+D` clear-all in `--multi` mode, `--print`, `--json`, `--stdin`, `--default`, and `255 → 130` cancel exit code parity.
    - `sdlk slider`: liquid-gradient numeric range slider (`--min`, `--max`, `--step`, `--value`, `--unit`).
    - `sdlk progress -- <cmd...>`: one-liner command wrapper with automatic CMake/Ninja/CTest progress parsing, `--indeterminate` sliding comet bar, `--auto-close`, and `j`/`k`/`PgUp`/`PgDn` scrollable activity log with auto-follow pause pill.
  - **Tier 2 (Inline Scrollback Retina Cards via `SDL_KITTY_LEAVE_IMAGES=1`):**
    - `sdlk format` / `gum format`: renders Markdown & code as crisp inline glass cards on Kitty TTYs (or clean ANSI/text when piped; `--ansi` / `--retina`).
    - `sdlk style` / `gum style`: renders glass banner cards (`--border rounded|double|thick|normal|none`) on TTYs, or exact UTF-8 Unicode boxes when captured inside `$(...)` for composition.
    - `sdlk join` / `gum join`: UTF-8 + ANSI-aware horizontal/vertical block stitcher (`--horizontal`, `--vertical`, `--retina`).
  - **Tier 3 (Fast Native Text):**
    - `sdlk log` / `gum log`: zero-dependency structured logger with colored level tags, `--time`, `--structured` `k=v` pairs, and `--file`.
    - `gum version`: prints `sdlk gum <version> (Retina drop-in)`.
- **Live theme switching & CLI ergonomics:**
  - Press **`Ctrl+T`** in any interactive Retina widget to live-cycle all 5 themes (`tokyo`, `catppuccin`, `nord`, `amber`, `light`) and **`Ctrl+S`** to persist to `~/.config/sdl-kitty/env`.
  - `sdlk config` (`show`/`get`/`set`/`unset`/`path`), `sdlk mame --last`/`--recent`/`--list --json`, `sdlk doctor --json` with MAME snapshot coverage checks & actionable fixes, `sdlk env --json/--fish`, `sdlk run --timeout`, `sdlk completions bash|zsh|fish`, and typo suggestions (`Did you mean: ...`).
- **Docs & testing:** new [docs/widgets-and-gum.md](docs/widgets-and-gum.md) and [docs/sdlk-cli.md](docs/sdlk-cli.md); expanded `tests/kitty_sdlk_widgets_test.py` to **48 automated CLI + Kitty PTY assertions** verified under both Release and ASan+UBSan.

### Performance
- **550× lower idle CPU** in interactive Retina widgets via event-driven `poll()` wakeup (`wait_for_input_ms`) + 530ms caret-blink sleep (`-96.5%` in `--filter`).
- **`GlassFrameCache`:** caches the static ambient glow + frosted card + drop shadow in an offscreen `SDL_Texture`, skipping per-frame gradient/shadow recomputation.
- **`O(visible)` viewport culling** in `progress` log (2000-line ring buffer), `table`, and `pager`.
- **Fast CLI startup & ROM scanning:** eliminated `O(N²)` dedup and process-substitution forks (`-45.9%` at 1,000 ROMs) and pre-indexed flat/subdir snapshot directories (`-27.0%` `doctor`, `-15.2%` `mame --list`).

### Fixed
- **Clean TTY exit on fast 1-frame inline cards:** drain late-arriving terminal probe replies (`XTVERSION`, `DA1`, `XTWINOPS`, Kitty APC) + `tcflush(TCIFLUSH)` while still in raw no-echo mode before `SDL_Quit()`, and disable mouse probing (`SDL_KITTY_MOUSE=0`) on static inline cards so escape replies never leak onto the caller's shell prompt.

## [0.6.2] — 2026-11-29

### Added
- **Retina pixel-GUI overhaul for `sdlk ask` and `sdlk progress` (`examples/sdl_kitty_ask.cpp`):**
  - Layered glassmorphic card chrome with top specular sheen hairline, balanced **Geist** typographic hierarchy, and refreshed 5-theme palettes (`tokyo`, `catppuccin`, `nord`, `amber`, `light`).
  - **Custom `ImDrawList` option cards (`sdlk ask`):** spring-animated sliding focus card, vector radio/checkbox controls, keycap badges (`1`–`9`), segmented pill tabs with sliding active indicator, `Select all` / `Clear` multi-select pills, tactile footer keycap legend, and `--subtitle` support.
  - **Instant `/` fuzzy search:** live-filters options with glowing cyan matched-character highlights and `N / M` match count.
  - **Live Retina image preview pane:** pipe-delimited `"Label|Subtitle|/path/to/image.png"` options (or `--preview`) render crisp pre-scaled PNG/BMP previews via SDL3's built-in `SDL_LoadPNG` with smooth cross-fades; wired into `sdlk` launcher & `sdlk mame-roms` with automatic MAME snapshot discovery (`-snapshot_directory`).
  - **Liquid-gradient progress & live sparkline (`sdlk progress`):** anti-aliased gradient pill bars with animated shimmer, glowing leading tip, dedicated non-clipping header rows, `Elapsed` & `ETA` pills, live throughput/velocity area sparkline (`rate <num> [unit]` or automatic `%/s`), emerald completion ring pulse, and 100% vector status icons (eliminating missing-glyph `?` tofu).

### Fixed
- **Repo-mode demo asset resolution (`scripts/sdlk`):** `sdlk demo` now runs in-repo binaries from the repo root so `fireworks` and `dvd` locate `examples/assets/*.png` regardless of current working directory.

## [0.6.1] — 2026-11-29

### Fixed
- **SSH full-frame compression (`o=z`):** force `KITTY_TRANSMIT_DIRECT_ZLIB` when `SSH_CONNECTION` is set (unless `SDL_KITTY_TRANSMIT` overrides it), fixing a fallback to uncompressed `t=d` on terminals whose local profile defaults to SHM (Ghostty/Kitty). Cuts SSH wire up to **125×** (`imgui_sdlrenderer3`: 3,759 KB → 30 KB across 46 frames; `fireworks`: 3,750 KB → 556 KB).

### Documentation
- Radical honesty audit across `README.md`, `docs/apps-and-ssh.md`, and `docs/blog-0.3ms-terminal-presents.md`: explicit **Honest Limitations** section, verified-vs-untested app table, and measured `SSH_CONNECTION` numbers.

## [0.6.0] — 2026-11-28

### Performance
- **Shared `libkittyops` C99 kernel (`third_party/libkittyops` v0.2.0):** delegates SIMD multi-rect tile-diff (ARM64 NEON + x86_64 AVX2/SSSE3), `kops_fast_hash64`, `kops_coalesce_rects`, `kops_pack_rect`, and scroll detection to the shared MIT-licensed C99 library (also powering `pixcell` and Deft Console).
- **Terminal-side `a=c` scroll-compose ping-pong (`r=1 ↔ r=2`) with zero-memcpy adaptive backoff:** detects 1D vertical & horizontal scrolling via edge-transition row/column hashing, shifts surviving pixels inside terminal GPU memory via `a=c`, sends `a=f` patches only for newly exposed strips + foreground sprites/HUD ghosts, and backs off with zero shadow-buffer `memcpy` overhead on non-scrolling workloads.
- **10-ROM 1080p MAME optimization campaign:** raised default framebuffer cap to `1920×1080`, cut present time 34–37% (`0.28 ms/f` on Metal Slug), HUD overhead 77%, wire 21–27%, and host terminal CPU 57–81%.
- **x86_64 SSSE3 / AVX2 SIMD parity:** runtime-dispatched (`__attribute__((target(...)))` + `__builtin_cpu_supports`) vectorized Base64, RGB/RGBA pixel swizzle, clean-row diff, and 128B/iter `KITTY_FindFirstDiff` on Intel/AMD x86_64 macOS & Linux while keeping baseline x86-64 binary portability.
- **Optional `libdeflate` fast backend:** statically links `libdeflate.a` when available (enabled in CI & release builds, graceful fallback to system `zlib`), speeding up `a=f` dirty rects & serial deflate by ~22% while cutting wire bytes up to 27% (e.g. `fireworks_rgba` 0.052 ms/f, `imgui_dirty` 0.038 ms/f).
- **Non-blocking async latest-frame drop (`SDL_KITTY_ASYNC_DROP=1` / `SDL_KITTY_ASYNC=drop`, auto-on over `SSH_CONNECTION`):** swaps newest full `a=T` frames into a pending mailbox instead of stalling the app loop on slow WAN/SSH drains (never drops incremental `a=f` edits).
- **Background POSIX SHM slot pool (`KITTY_ShmPool`):** pre-creates, `ftruncate`s, and `mmap`s the next unique SHM buffer off the main thread and retires `munmap`/`close` asynchronously, while submitting SHM APCs through the async writer.

### Added
- **Live glassmorphic performance HUD (`sdlk run --hud`, `SDL_KITTY_HUD=1`, or `F12` toggle):** embedded **Geist-Regular** TTF typography (`stb_truetype` + zlib), glowing FPS status orb, 96-sample anti-aliased frame-time & TX sparkline with vertical gradient fill & 60 Hz reference line, transport badge (`SHM`, `A=F · ZLIB`, `ZLIB`, `DIRECT`, drop counter), `TX TIME`, `WIRE KB/f · MB/s`, and gradient `DIRTY %` bar (`tokyo`, `amber`, `nord`, `light` themes).
- **Retina-sharp overlay toasts:** upgraded `SDL_KITTY_OVERLAY` to render with embedded `Geist-Regular` TTF + glassmorphic SDF cards with soft drop shadows and top specular sheen.
- **Built-in lossless PNG screenshot (`F10`) & live MP4 video capture (`Shift+F10`):** zero-dep PNG encoder (Sub filter + `libdeflate`/`zlib` + CRC32) saving clean game frames to `SDL_KITTY_CAPTURE_DIR` (default `~/Pictures/sdl-kitty`) with transient toast feedback; `Shift+F10` pipes raw RGB24 to `ffmpeg` (`.mp4`, or PNG burst fallback) with a pulsing crimson `● REC` pill.
- **OSC 52 terminal clipboard:** `SDL_SetClipboardText` / `SDL_GetClipboardText` / `SDL_HasClipboardText` emit & query OSC 52 (`\033]52;c;...`) so copy/paste works seamlessly in SDL/ImGui apps even over SSH.
- **Bundled `sdl2-compat` (`third_party/sdl2-compat`):** installs `libSDL2-2.0` next to `libSDL3` in `lib/sdl-kitty/` and auto-configures `SDL_DYNAMIC_API` + `SDL2COMPAT_SDL3_LIBRARY` + `SDL_RENDER_DRIVER=software` + `SDL_VIDEODRIVER=kitty` so `sdlk run` runs existing **SDL2** apps & games (`ffplay`, Doom, ScummVM, etc.) in the terminal with zero recompilation.
- **`sdlk bench [--quick] [--apply]`** (backed by `sdl_kitty_bench`): benchmarks your live terminal across transport modes and recommends/saves the fastest settings.
- **`sdlk upgrade [--check] [--version vX.Y.Z]`:** self-updates tarball installs from GitHub Releases with strict `SHA256SUMS` verification.
- **CI ASan + UBSan sanitizer job & PTY benchmark smoke** in `.github/workflows/ci.yml`.
- **Docs & showcase:** `docs/apps-and-ssh.md`, `docs/upstream-sdl-diff.md`, `docs/blog-0.3ms-terminal-presents.md`, and `docs/assets/showcase.png`.

## [0.5.0] — 2026-11-26

### Performance (40-pass optimization campaign — see `docs/perf-journal.md`)

- **5×–163× end-to-end PTY speedups** and **93–97% wire reduction** on multi-region sparse/UI workloads (0.029 ms/f static 720p, 0.046–0.075 ms/f sparse/ImGui/Fireworks, 0.423 ms/f scrolling 720p zlib, 0.758 ms/f scrolling 1080p zlib).
- **Portable multi-core parallelism (`SDL_kittyparallel`):** Apple GCD on macOS and persistent `pthread` worker pool on Linux powering:
  - Up to 16-slice parallel RFC 1950 `o=z` zlib (`deflateInit2` raw `-15` + `adler32_combine()`), verified bit-exact by new permanent CTest `kitty_zlib_roundtrip_test`.
  - Parallel fused NEON/scalar convert + multi-rect tile-diff with exact 2D pixel trimming (dropped `rgb_back`, halving scratch RAM).
  - Parallel multi-rect `a=f` pack + zlib + Base64.
- **Depth-1 double-buffered async PTY writer** (`KITTY_AsyncWriter`, up to 1 MiB stage buffer) overlapping frame N+1 CPU work with frame N kernel PTY drain, with strict flush barriers on control/delete/SHM/resize/teardown.
- **Zero per-frame heap allocations** and once-per-init cached env/profile policy (`SDL_KITTY_ZLIB_LEVEL=1..9`, auto-picking level 4 over `SSH_CONNECTION` for ~2× smaller wire).
- **ARM64 NEON & low-level optimizations:** 16-px NEON convert, 64-px clean-row scan, branchless 4-bit nibble movemask, 8-lane `KITTY_FastHash64` (39× vs FNV-1a), 2× unrolled NEON64 Base64 + L1/L2 streaming Base64, single-syscall `writev()` APC framing, and zero-copy `KITTY_PumpEvents` + inline SGR mouse parser.

### Added (`sdlk`, HUD overlay & packaging)

- **`sdlk` CLI & relocatable packaging (`scripts/install.sh`, `packaging/homebrew/sdl-kitty.rb`, `.github/workflows/release.yml`, `.github/workflows/ci.yml`):**
  - Persistent interactive launcher (`sdlk`) returning to the menu after actions and refreshing installed ROMs.
  - `sdlk mame-roms` downloading free legal non-commercial ROMs directly from mamedev.org with graphical progress.
  - `sdlk ask` upgraded with embedded anti-aliased **Geist** font, `tokyo` midnight default theme (`catppuccin`, `nord`, `amber`, `light` presets), `1:1` HiDPI card scaling, `--tab` collections, and `1.` numbering.
  - **`sdlk progress`** reusable graphical ImGui progress card (dual smooth-interpolated bars, shimmer sweep + rotating spinner, color-coded vector-icon log, `Esc` cancel, plain-TTY fallback).
- **Driver-level HUD toast overlay (`SDL_KITTY_OVERLAY`):**
  - Renders translucent anti-aliased rounded multi-line overlays (`\n`, `\r`, `\r\n`, `\n\r`) over any SDL3 app with configurable `pos`, `delay`, `duration`, `fade`, `theme`, `scale`, `toggle=<key>` (e.g. `F1`), and live `file=/path` trigger.
  - Wired into `sdlk mame` as a 30-second bottom controls toast (`F1` toggles visibility mid-game).
- **`tests/kitty_perf_bench`** (11 microbenchmarks + 8 real `openpty()` PTY E2E benchmarks) and **`tests/kitty_zlib_roundtrip_test`** CTest.

### Changed

- Terminal profiles split into **facts** and **tuning**:
  - `config/terminals.toml` is now the shared facts file from
    [terminal-facts](https://github.com/visionik/terminal-facts) (schema 1, shared with pixcell),
    vendored unchanged by `scripts/update_facts.py`.
  - `config/sdl-kitty.toml` holds sdl-kitty's own tuning as `[defaults]` and `[terminal.<id>]`.
  - Facts decide `silent_af_ok`, `ignore_ioctl_pixels`, `apc_chunk_bytes`, `prefer_direct`
    (no SHM) and skipping the `a=f` probe; the WezTerm keyboard warning comes from
    `keyboard.kitty_protocol_config`.
  - Both files are compiled in (`SDL_kittyprofile_data.h`); the per-terminal C tables are gone.
  - `SDL_KITTY_PROFILES` now names tuning files; `SDL_KITTY_FACTS` names a facts file.
- The terminal is recognised by **XTVERSION** right after raw mode (`SDL_KITTY_XTVERSION=0`
  to skip), so WezTerm started from a Rex pane is no longer treated as Rex, and Ghostty's
  version comes from the terminal itself.
- Version and OS rows stack on their terminal (`ghostty` then `ghostty-1.3`; `wezterm` then
  `wezterm-macos`) instead of first-match; profile `name` is the terminal's id (`ghostty`)
  and `rows` lists what applied.
- WezTerm `default_fb_max` **960×540 → 1280×720**
- Docs: IFDEF debug/PERF_ACK; WezTerm `enable_kitty_keyboard`; keyboard probe/fallback; capability matrix WezTerm columns filled from soaks

### Added

- `SDL_KITTY_PLACE_ASPECT=1`: with `place_cells` and no `SDL_KITTY_VIEWPORT`, the FB is placed in the
  largest centred cell box with its aspect ratio (letterbox) instead of stretched over the pane, and
  refitted on every resize. Uses the card viewport for placement and mouse mapping.
- `SDL_KITTY_RESIZE_SETTLE_MS=N`: handle a resize only once no SIGWINCH has arrived for N ms, so
  dragging a divider refits once. Default 0 (each resize at the next pump).
- `KITTY_FitAspectCells` in `SDL_kittyrect.c`, with a unit test.
- Compressed `a=f` edits (`o=z`): tuning `af_zlib`, decided by the new fact `kitty.frame_edit_zlib`
  where it's known (Rex, Kitty 0.50 and Ghostty 1.4, checked by eye with `scripts/check_af_zlib.py`), `SDL_KITTY_AF_ZLIB=0`/`1` to force. Apps can read the
  choice from the boolean window property `SDL.window.kitty.af_zlib`, to size their updates: a
  desktop's changed rectangles shrink several times over with zlib.

- iTerm2 is recognised, from the shared facts: SHM (checked by eye on 3.7.7, `dvd_sprite`), and no
  sparse `a=f`, so that probe is skipped. Settings are otherwise `[defaults]`.
- Fact: Kitty answers `a=f` (`kitty.frame_edit_reply`), so its probe needs an OK.
- Compile-time gates for runtime debug and PERF_ACK waits (default **OFF** for release perf):
  - `-DSDL_KITTY_RUNTIME_DEBUG=ON` + `SDL_KITTY_DEBUG=1` for present/probe/init/key/mouse logs
  - `-DSDL_KITTY_PERF_ACK=ON` + `SDL_KITTY_PERF_ACK=1` for optional `Gi=;OK` wait after full `a=T`
- Quiet Kitty APC on the hot path: `q=2` on `a=T` place keys, `a=f`, `a=p`, and deletes (no OK replies to drain)
- Skip `a=f` capability probe when `SDL_KITTY_DIRTY_BW` is forced on or off
- Kitty keyboard probe: after `CSI > 11 u`, query `CSI ? u` → `kitty_keyboard_ok`
  - WezTerm with no reply: one `SDL_LogWarn` + legacy arrow auto-up (~400 ms)
  - With reply: wait for real `:3` press/release
- `LICENSE.txt` (zlib, same terms as SDL 3) and this changelog

### Fixed

- Punctuation keys (`- = [ ] \ ; ' , . /` and backquote, plus their shifted forms) reach the app as key events; they were dropped as unknown, so chords such as `ctrl-]` never arrived.
- WezTerm MAME arrows “dying”: root cause was **`enable_kitty_keyboard=false`** (Xterm encoding, no PTY key-ups), not PTY/graphics load. Set `enable_kitty_keyboard = true` in `wezterm.lua` for smooth holds.

## [0.1.0] — 2026-10-24

Initial public snapshot of the sdl-kitty worktree.

### Features

- SDL3 Kitty graphics protocol video driver (`SDL_VIDEO_DRIVER=kitty`)
- Window surface / software present (RGB24 or optional RGBA `f=32`)
- Transmit: SHM (`t=s`), zlib (`o=z`), direct base64 (`t=d`) with host probes
- Dirty presents: CPU convert, probe-gated `a=f` frame edit, tile-diff for full soft redraws
- Per-terminal profiles (`config/terminals.toml`): Rex, Kitty.app, Ghostty, WezTerm
- Keyboard: CSI-u + legacy CSI/SS3; mouse: SGR 1006 / 1016
- Experiments: `prefer_zlib`, `upload_skip`, `coalesce_gap_px` (Exp 3 overlays killed on WezTerm)
- Examples: `solid_present`, `mouse_paint`, `dvd_sprite`, `fireworks`, `alpha_blit`, `key_probe`, and more
- Unit tests: `ctest -R kitty_(probe|rect|profile)_utils_test`

### Known host limits

- **WezTerm:** no usable sparse `a=f` until ImageData.hash invalidate; macOS SHM pending [#8063](https://github.com/wezterm/wezterm/pull/8063); requires `enable_kitty_keyboard = true` for press/release (driver warns + OS-repeat fallback otherwise)
- **Rex:** SHM medium often unsupported (`prefer_direct` / `prefer_zlib`)
- **Ghostty 1.3.1:** `a=f` unimplemented; tip+ works with sparse dirty_bw
