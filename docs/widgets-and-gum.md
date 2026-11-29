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

## Themes, Live Switching & Environment
Press **`Ctrl+T`** inside any interactive widget to cycle through all 5 themes live, and **`Ctrl+S`** to persist the chosen theme to `~/.config/sdl-kitty/env`.

Set `--theme NAME` or `SDL_KITTY_ASK_THEME=NAME` to any of:
- `tokyo` *(default — midnight indigo + periwinkle/cyan)*
- `catppuccin` *(Mocha — dark slate + mauve/sky)*
- `nord` *(polar night + frost/aurora)*
- `amber` *(warm obsidian + amber/gold)*
- `light` *(crisp macOS-style light surface + royal/sky)*

Override font via `SDL_KITTY_ASK_FONT=/path/to/font.ttf` or pixel size via `SDL_KITTY_ASK_FONT_SIZE=28`.
