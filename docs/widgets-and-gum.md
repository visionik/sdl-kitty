# Retina Shell Widgets & Standalone `sdlk gum` Drop-In Guide

`sdl-kitty` includes a complete **100% standalone, zero-external-dependency** suite of **Retina pixel-GUI widgets** rendered inside Ghostty, Kitty, WezTerm, iTerm2, and Rex via the embedded **Geist** proportional sans font, `ImDrawList` vector primitives, cached glassmorphic surfaces (`GlassFrameCache`), and SDL3's built-in `SDL_LoadPNG` loader — with automatic plain-TTY / piped-text fallbacks when Kitty graphics are unavailable.

## Drop-In `gum` Replacement (`alias gum='sdlk gum'`)

Add one line to your `.zshrc` or `.bashrc` (no `brew install gum` required):

```bash
alias gum='sdlk gum'
```

All **14 Charm `gum` subcommands** are implemented natively in `sdlk` while preserving piped stdin, `$(...)` stdout capture, and `gum` exit codes (`0` confirm, `1` negative/error, `130` on Esc/Ctrl+C):

```bash
# Works identically to upstream `gum`, upgraded to Retina glass panels
ENV=$(printf "dev\nstaging\nproduction\n" | gum choose --header "Deploy target")
BRANCH=$(gum input --header "New branch" --placeholder "feat/my-change")
NOTES=$(gum write --header "Release notes" --show-line-numbers)
FILE=$(gum file --all ./docs)
ROW=$(cat metrics.csv | gum table --return-column 1)
git diff | gum pager --show-line-numbers
echo "# Release Ready" | gum format
gum style --border double "Shipped ${BRANCH} to ${ENV}"
gum log --level info --structured "Deployed" env "$ENV" branch "$BRANCH"
```

### Complete 14/14 Subcommand Matrix

| Tier | `gum` Subcommand | Native `sdlk` Command | Kitty TTY Behavior | Piped / Non-Kitty Behavior |
|---|---|---|---|---|
| **Tier 1 (Interactive Retina Panels)** | `choose` | `sdlk ask --print` | Tabbed glass picker, `/` fuzzy filter, PNG previews | Plain numbered TTY picker |
| | `filter` | `sdlk ask --filter --print` | Opens with live fuzzy search focused | Plain TTY filter |
| | `confirm` | `sdlk confirm` | Centered Yes/No glass modal (`Y`/`N`, arrows, mouse) | `[Y/n]` TTY prompt |
| | `input` | `sdlk input` | Raycast-style single-line input (`--password`, `Ctrl+V`) | `read` TTY prompt |
| | `write` | `sdlk write` | Multi-line glass editor (`--show-line-numbers`, `Ctrl+D` submit) | Multi-line TTY `cat` |
| | `file` | `sdlk file` | Finder-style browser with live PNG/code/dir right-pane preview | Plain numbered directory picker |
| | `table` | `sdlk table` | Sortable CSV/TSV table (`/` filter, `--return-column`, `--print`) | Formatted column table |
| | `pager` | `sdlk pager` | Smooth-scrolling diff/Markdown viewer (`/` search, `n`/`N`, `g`/`G`) | `less -R` / `cat` |
| | `spin` | `sdlk spin` | Liquid-gradient comet spinner card (`--show-output`, `--show-error`) | Terminal spinner |
| **Tier 2 (Inline Scrollback Cards)** | `format` | `sdlk format` | Inline Retina Markdown/code card (`LEAVE_IMAGES=1`, `--ansi`/`--retina`) | Clean ANSI Markdown/text |
| | `style` | `sdlk style` | Inline Retina glass banner (`--border rounded\|double\|thick\|normal\|none`) | Clean UTF-8 Unicode box |
| | `join` | `sdlk join` | Horizontal/vertical UTF-8+ANSI block stitcher (`--retina` glass wrap) | Exact UTF-8 aligned blocks |
| **Tier 3 (Native Fast Text)** | `log` | `sdlk log` | Colored level tags, `--time`, `--structured` `k=v`, `--file` | Same (zero-dep, <5ms) |
| | `version` | `sdlk version` | Prints `sdlk gum <ver> (Retina drop-in)` | Same |

> **Smart composition:** When `gum style` is captured inside `$(...)` for `gum join --horizontal "$(gum style ...)" "$(gum style ...)"`, stdout is not a TTY so `style` emits crisp UTF-8 Unicode boxes automatically, and `join` aligns multi-byte box characters cleanly. Pass `--retina` to wrap the joined output in a Retina glass card!

### Opt-In Retina Extensions Inside `gum choose` / `gum filter`
Pipe-delimited options unlock two-line subtitles and live PNG/BMP artwork previews:

```bash
GAME=$(printf '%s\n' \
  "Metal Slug|1996 Nazca / SNK|./snap/mslug/0000.png" \
  "1942|1984 Capcom|./snap/1942/0000.png" \
  "Galaga|1981 Namco|./snap/galaga/0000.png" \
  | gum filter --header "Pick an arcade game")
```

---

## Additional Native `sdlk` Widgets

| Command | Purpose | Output / Exit Code |
|---|---|---|
| `sdlk slider [opts] "Prompt"` | Liquid-gradient numeric slider (`--min`, `--max`, `--step`, `--value`, `--unit`) | Prints number to stdout; exit `0` or `255` |
| `sdlk progress [opts] "Title"` | Dual liquid-gradient bars + live throughput sparkline (`rate <num> [unit]`) + vector log | Exit `0` (`done`), `1` (`error`), `255` (cancel) |
| `sdlk styles` | **OS Time Machine** — chronological 1968–2026 split-pane browser for all 20 UI design languages with live interactive controls, `A`/`Space` Auto-Tour, `T` theme cycle, `Enter` save | Saves active style + theme to `~/.config/sdl-kitty/env.sh` |
| `sdlk chart [opts] ["Title"]` | **Pipable Retina Charts** — parses CSV, TSV, JSON arrays/objects, `label value` pairs, or live streaming pipes (`--live`); 4 live chart modes (`1–4`: Area, Line, Bar, Histogram+p95), hover crosshairs, `--print`/`--static` inline scrollback | Exit `0` |

### Live Streaming Charts (`sdlk chart --live`)
- **Zero-overshoot monotone cubic splines** (Fritsch–Carlson) with smooth integer-pixel conveyor scrolling (`--smooth` / `--no-smooth`, ON by default, hotkey `M`, `--window N` default `60`).
- **Progressive electron-beam arrival:** ease-out tip reveal, phosphor comet trail, expanding sonar arrival ripple, and a TradingView-style rolling edge price tag (`--latest-point` / `--no-latest-point`, ON by default, hotkey `P`).
- **Era-authentic typography:** dynamically loads system fonts per style (e.g., Georgia Serif for `tufte`, DIN Condensed for `lcars`, SF Mono/JetBrains Mono for `omarchy`/`scope`/`blueprint`/`neon`, Andale Mono for `gem`/`eink`/`amiga`, DIN Alternate for `brutal`, embedded Geist Sans fallback) and switches live on `Ctrl+Y`.
- **Scroll-compose acceleration:** integer-pixel conveyor stepping + ROI-scoped `a=c` (and single-frame disjoint-strip `A=C 1F` on 10 MB storage-capped Retina panes like Rex) cut live scrolling wire bandwidth by **82–92%**.

```bash
# Live ping latency chart with Omarchy style & HUD
ping -i 0.35 1.1.1.1 | awk -F'time=' '/time=/{print $2+0; fflush()}' \
  | sdlk chart --live --style omarchy --theme omarchy --unit ms "1.1.1.1 Live Ping"

# Static inline scrollback bar chart from JSON or CSV
printf 'build 14\ntest 9\nlint 3\ndeploy 11\n' | sdlk chart --type bar --print --unit s "CI Stage Times"
```

## UI Styles, Themes, Inline Strips & Live Switching

Every interactive widget flows **inline directly below your terminal text at exact 1:1 physical Retina pixels** without wiping scrollback (reclaiming only its strip on exit; set `SDLK_CENTER=1` or `SDLK_FULLSCREEN=1` to center or fullscreen).

Press **`Ctrl+Y`** inside any interactive widget to live-cycle **20 orthogonal UI design languages**, **`Ctrl+T`** to live-cycle **6 color themes**, and **`Ctrl+S`** to persist both to `~/.config/sdl-kitty/env`:

![20 live-switchable sdlk UI styles: Mica, Aqua, Platinum, Cube, Minimal, Neon, BeOS, Teenage, Brutal, LCARS, SGI IRIX, E-Ink, Motif CDE, Blueprint, Scope CRT, Amiga WB, Win95, Tufte, Atari GEM, and Omarchy](assets/styles-showcase.png)

### 20 UI Styles (`--style NAME`, `SDL_KITTY_ASK_STYLE`, `sdlk config set style`)
- `mica` *(default)* — crisp Fluent/Mica chrome, right `— □ ×` caption strip, short left accent pill on focus rows, 5px beveled buttons
- `aqua` — translucent Liquid Glass sheet over an 18-ring Gaussian aurora bokeh backdrop, 3 left colored traffic-light dots, liquid pill CTA
- `platinum` — classic Mac OS 8/9 chrome with 6-line titlebar pinstripes, close/zoom/collapse boxes, sunken 3D well, double-ringed default button, barber-pole progress bar
- `cube` — NeXTSTEP workstation chrome with solid jet-black titlebar (`_` miniaturize, `×` close), sharp 0px chiseled bevels, return-key `↩` mark on primary CTA
- `minimal` — Swiss editorial layout with zero chrome, hairline rules, and bare typographic shortcuts
- `neon` — perspective floor grid, scanlines, 45° chamfered octagonal HUD, 3-pass additive bloom, corner targeting brackets, diamond reticle
- `beos` *(aliases: `haiku`, `r5`)* — BeOS R5 / Haiku floating partial-width golden folder-tab titlebar with left close / right zoom boxes and crisp flat bevels
- `teenage` *(aliases: `braun`, `op1`, `rams`)* — Dieter Rams / Teenage Engineering OP-1 anodized chassis with micro-drilled speaker grille, recessed hardware LEDs, and orange keycap CTA
- `brutal` *(aliases: `neobrutal`, `pop`)* — Neo-Brutalist poster chrome with 3px solid black ink borders, 7px hard offset drop shadows, and high-contrast opaque focus bars
- `lcars` *(aliases: `trek`, `starfleet`)* — Star Trek LCARS sweeping curved elbow spine, color-blocked segmented rails, and pill-capped controls
- `sgi` *(aliases: `irix`, `4dwm`, `indigo`)* — Silicon Graphics IRIX 4Dwm Indigo Magic sculpted 6px 3D window frame with mitered corner L-seams
- `eink` *(aliases: `playdate`, `1bit`, `dither`, `system1`)* — pure 1-bit monochrome System 1 / Playdate e-paper with ordered stipple dithering, 5-line stripes, and 2px ink borders
- `motif` *(aliases: `cde`, `solaris`)* — Solaris CDE / OSF Motif chunky 4-sided raised frame with classic **3D beveled diamond radio buttons**
- `blueprint` *(aliases: `cad`, `drafting`)* — architectural Prussian blue / vellum CAD sheet with major/minor engineering grid, corner crosshairs, and title block
- `scope` *(aliases: `crt`, `tektronix`, `phosphor`)* — Tektronix P31 green phosphor CRT oscilloscope with center-axis graticule crosshairs, scanlines, and glowing trace bezel
- `amiga` *(aliases: `workbench`, `wb`)* — Amiga Workbench 2/3 bold 2px embossed bevels, dual drag stripes, and the iconic overlapping-squares Depth Gadget
- `win95` *(aliases: `chicago`, `95`)* — Windows 95 teal desktop, horizontal gradient titlebar, raised `[_][□][×]` caption caps, double bevels, and dotted inner focus rectangles
- `tufte` *(aliases: `editorial`, `academic`, `print`)* — archival book typography with double editorial header rules, warm cotton paper, and left marginalia index column
- `gem` *(aliases: `atari`, `atarist`, `tos`)* — Atari ST GEM / TOS AES with sage-green stippled desktop, 1px razor black lines, horizontal-lined titlebar, right vertical GEM scrollbar + diagonal sizer box, and double-outlined default CTA
- `omarchy` *(aliases: `hypr`, `hyprland`, `dhh`, `arch`, `walker`)* — Arch + Hyprland + Waybar + Walker aesthetic with strictly `0px` sharp corners, flush top Waybar with Arch glyph & workspace strip, inactive tiled background panes, zero OS titlebar, and crimson-rose `#F7768E` → purple `#BB9AF7` active gradient border

### 6 Color Themes (`--theme NAME`, `SDL_KITTY_ASK_THEME`, `sdlk config set theme`)
- `tokyo` *(default — midnight indigo + periwinkle/cyan)*
- `catppuccin` *(Mocha — dark slate + mauve/sky)*
- `nord` *(polar night + frost/aurora)*
- `amber` *(warm obsidian + amber/gold)*
- `light` *(crisp light surface + royal/sky)*
- `omarchy` *(Tokyo Night obsidian-plum + crimson-rose `#F7768E` & electric purple `#BB9AF7`)*

Override font via `SDL_KITTY_ASK_FONT=/path/to/font.ttf` or pixel size via `SDL_KITTY_ASK_FONT_SIZE=28`.
