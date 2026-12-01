# `sdlk` CLI & Agent Reference

`sdlk` is the launcher, widget toolkit, diagnostic CLI, and environment wrapper for `sdl-kitty` — running dynamically linked SDL2/SDL3 apps, MAME, and Retina pixel-GUI cards inside Kitty-graphics terminals (**Ghostty**, **Kitty**, **WezTerm**, **iTerm2**, **Rex**).

## Quick Commands

| Command | Purpose |
|---|---|
| `sdlk [--hud[=SPEC]] [--split right\|down]` | Open the Retina tabbed launcher, or launch any subcommand in an adjacent split pane (`tmux`, `kitty`, `wezterm`, `rex`) |
| `sdlk mame [--hud] [game\|--last]` | Launch MAME (`--last` / `-` relaunches your most recent game) |
| `sdlk mame --list [--json]` | List all locally discovered playable ROMs (`ROMS_DIR`, `MAME_ROMPATH`, standard MAME dirs) |
| `sdlk mame --recent [--json]` | Show recently played arcade games in MRU order |
| `sdlk mame-roms [--list [--json]\|--all]` | Browse or download official free non-commercial ROMs from `mamedev.org` |
| `sdlk demo [--list [--json]\|name]` | Run or list bundled SDL3 demos (`fireworks`, `starfield`, `imgui`, `mouse_paint`, ...) |
| `sdlk play [opts] <target>` | Play local video/GIF, URL, live `webcam`, or procedural presets (`mandelbrot`, `life`, `testsrc`) via unmodified `ffplay` (`--hud`, `--mute`, `--loop`, `--ss`; auto-mutes over SSH) |
| `sdlk ask [opts] "Question?" Opt...` | Render an inline 1:1 Retina picker card (`--print`, `--json`, `--stdin`, `--filter`, `--default`, `--multi`, `--limit N`, `--selected A,B`, `--tab`, `--preview`, `--theme`, `--style`; plain-TTY fallback) |
| `sdlk confirm [opts] "Question?"` | Render an inline Yes/No Retina confirmation dialog (`--default yes\|no`, `--yes-label`, `--no-label`, `--theme`, `--style`, `--json`; exit `0`/`1`/`255`; `[Y/n]` TTY fallback) |
| `producer \| sdlk progress [opts] "Title"` | Render a live inline Retina progress card (`--indeterminate` comet bar, sparkline, ETA, 2000-line timestamped log, `--theme`, `--style`) |
| `sdlk progress [opts] ["Title"] -- <cmd...>` | Wrap any command in a live progress card (auto-parses CMake/Ninja/CTest/`%`; exact exit code; plain passthrough outside Kitty) |
| `sdlk gum <subcmd> ...` | 100% standalone Retina drop-in for all 14 Charm `gum` subcommands (`alias gum='sdlk gum'`) |
| `sdlk styles` | Interactive OS Time Machine (1968–2026) to browse, auto-tour (`A`/`Space`), and save any of the 20 UI styles |
| `sdlk chart [opts] ["Title"]` | Pipable Retina Area/Line/Bar/Histogram charts (`--live`, `--type`, `--unit`, `--smooth`/`--no-smooth`, `--latest-point`/`--no-latest-point`, `--window N`, `--ssh user@host -- <cmd>`, `--print`/`--static`) |
| `sdlk run [--hud] [--timeout SEC] <cmd...>` | Run any dynamically linked SDL2/SDL3 binary with the Kitty driver (`exit 124` on timeout) |
| `sdlk env [--json\|--fish]` | Print `SDL_*` / `DYLD_LIBRARY_PATH` exports (`eval "$(sdlk env)"`) |
| `sdlk config [show\|get\|set\|unset\|path]` | Persist defaults to `~/.config/sdl-kitty/env.sh` (auto-loaded; explicit env overrides) |
| `sdlk bench [--quick\|--frames N\|--apply\|--json]` | Benchmark live terminal transport modes and save fastest config |
| `sdlk doctor [--json]` | Single-shot native Kitty graphics/keyboard probe, SDL2/3, MAME, ROMs & actionable `fixes[]` |
| `sdlk completions <bash\|zsh\|fish>` | Print dynamic shell tab completions |

## Persistent Config (`sdlk config`)

`sdlk` automatically loads `~/.config/sdl-kitty/env.sh` on startup without overriding variables already set in your environment:

```bash
sdlk config set rompath "/path/to/MAME ROMs (merged)"
sdlk config set snap-dir "/path/to/mame/snap"
sdlk config set theme omarchy           # tokyo | catppuccin | nord | amber | light | omarchy
sdlk config set style omarchy           # 20 styles: mica, aqua, platinum, cube, minimal, neon, beos, teenage, brutal, lcars, sgi, eink, motif, blueprint, scope, amiga, win95, tufte, gem, omarchy
sdlk config show --json
```

You can also cycle UI styles live with **`Ctrl+Y`**, cycle color themes live with **`Ctrl+T`**, and save both directly to `env.sh` with **`Ctrl+S`**. Interactive widgets default to an **inline 1:1 physical Retina strip** directly below your terminal text without wiping scrollback (set `SDLK_CENTER=1` or `SDLK_FULLSCREEN=1` to center or fill the terminal).

## Play Video, Webcam & Procedural Visuals (`sdlk play`)

Play local media, direct URLs (with optional `yt-dlp` resolution), live webcam (`avfoundation` on macOS / `v4l2` on Linux), or zero-download procedural patterns via unmodified `ffplay`:

```bash
sdlk play movie.mp4             # local video/audio/GIF (auto-mutes over SSH)
sdlk play --hud webcam          # live terminal webcam with perf HUD
sdlk play mandelbrot            # 60 FPS procedural Mandelbrot fractal zoom
sdlk play life                  # Neon Conway's Game of Life with decay trails
sdlk play                       # interactive Retina picker
```

## Pipe-Friendly Picker (`sdlk ask --stdin --print`)

```bash
branch="$(git branch --format='%(refname:short)' | sdlk ask --print 'Switch branch?')"
echo "Selected: $branch"

# Rich rows with subtitles and live preview PNGs:
printf 'Metal Slug|1996 SNK|/path/mslug.png\n1942|1984 Capcom|/path/1942.png\n' \
  | sdlk ask --print 'Pick arcade game'
```

## One-Liner Command Progress (`sdlk progress -- <cmd...>`)

Wrap any build, test, or download command in a live Retina progress card — starts with a sliding comet bar + live activity sparkline, automatically switches to determinate percentages when CMake (`[ 42%]`), Ninja (`[12/48]`), CTest (`3/8 Test #...`), or `%` lines appear, preserves the exact exit code, and runs the command directly untouched outside Kitty terminals:

```bash
sdlk progress "Building sdl-kitty" -- cmake --build build -j8
sdlk progress --theme nord --wait "Running tests" -- ctest --test-dir build -R kitty
```

## Confirmation Dialog (`sdlk confirm`)

Drop-in Yes/No confirmation modal with single-key `Y` / `N` shortcuts, customizable labels/subtitles, structured `--json`, and automatic `[Y/n]` fallback outside Kitty:

```bash
if sdlk confirm --default no --subtitle "Irreversible" "Purge build cache?"; then
  rm -rf build
fi
```

## Agent & CI Integration (`--json` & `--timeout`)

All discovery and diagnostic commands support deterministic `--json` output with zero ANSI escapes (and `sdlk doctor --json` still probes `/dev/tty` when a controlling terminal is attached):

```bash
sdlk doctor --json          # terminal, probes, lib_sdl3/2, mame, roms, snaps, fixes[], ok
sdlk env --json             # exact SDL3/SDL2 env var dictionary
sdlk demo --list --json     # available demos + preview paths
sdlk mame --list --json     # installed ROMs with titles, snapshots, and recent flag
sdlk mame --recent --json   # MRU recently played games
sdlk bench --quick --json   # 4-mode FPS/median/p95 + recommended transport
sdlk run --timeout 3 ./my-sdl3-smoke-test
```

## Interactive Hotkeys

- **In `sdlk` / `sdlk ask`:** `↑`/`↓` or `j`/`k` move, `PageUp`/`PageDown` (±5), `Home`/`End` or `g`/`G` top/bottom, `Tab` or `h`/`l` switch tabs, `/` fuzzy filter, `1`–`9` quick pick, `Space` toggle / `Ctrl+A` select all visible / `Ctrl+D` clear all (`--multi`), `Ctrl+Y` cycle UI style, `Ctrl+T` cycle theme, `Ctrl+S` save style + theme, `Enter` confirm, `Esc` cancel.
- **In `sdlk progress`:** `↑`/`↓` or `j`/`k` / `PageUp`/`PageDown` / `g`/`G` scroll the 2,000-line Activity Log (scrolling up pauses auto-follow; `End`/`G` resumes follow), `Ctrl+Y` cycle UI style, `Ctrl+T` cycle theme, `Ctrl+S` save style + theme, `Esc` cancel.
- **In `sdlk styles`:** `↑`/`↓` or `j`/`k` browse eras (1968–2026), `A` or `Space` toggle Auto-Tour, `←`/`→` or `T` cycle theme, `Enter` save & apply, `Esc`/`q` quit.
- **In `sdlk chart`:** `1`–`4` switch Area / Line / Bar / Histogram+p95, `M` toggle smooth conveyor scrolling, `P` toggle live lead beacon + edge tag, mouse hover for crosshair readout, `Ctrl+Y` style, `Ctrl+T` theme, `Ctrl+S` save, `Esc`/`q`/`Enter` quit.
- **In every SDL app (`sdlk mame` / `sdlk demo` / `sdlk run`):** `F12` toggle live HUD, `Shift+F12` cycle HUD corner, `F10` lossless PNG screenshot (`SDL_KITTY_CAPTURE_DIR`), `Shift+F10` record MP4, `F1` toggle help overlay.
