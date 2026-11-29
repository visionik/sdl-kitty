# Retina Shell Widgets & `sdlk gum` Drop-In Guide

`sdl-kitty` includes a suite of **non-terminal Retina pixel-GUI cards** rendered inside Ghostty, Kitty, WezTerm, iTerm2, and Rex via the embedded **Geist** proportional sans font, `ImDrawList` vector primitives, and SDL3's built-in `SDL_LoadPNG` loader — with automatic plain-TTY fallback when Kitty graphics are unavailable.

## Drop-In `gum` Upgrade (`alias gum='sdlk gum'`)

Add one line to your `.zshrc` or `.bashrc`:

```bash
alias gum='sdlk gum'
```

Existing scripts written for [Charm's `gum`](https://github.com/charmbracelet/gum) automatically upgrade to Retina glass cards on Kitty-graphics terminals while preserving piped stdin, `$(...)` stdout capture, and exit codes (`0`, `1`, `130` on Esc):

```bash
# Works identically to `gum`, including piped stdin + $(...) capture
ENV=$(printf "dev\nstaging\nproduction\n" | gum choose --header "Deploy target")
BRANCH=$(gum input --header "New branch" --placeholder "feat/my-change")
gum confirm --affirmative "Deploy" --negative "Abort" "Ship ${BRANCH} to ${ENV}?" && \
  gum spin --title "Deploying ${BRANCH}..." --show-output -- ./deploy.sh "$ENV"
```

### Opt-In Retina Extensions Inside `gum choose` / `gum filter`
Even through `sdlk gum`, pipe-delimited options unlock two-line subtitles and live PNG/BMP artwork previews:

```bash
GAME=$(printf '%s\n' \
  "Metal Slug|1996 Nazca / SNK|./snap/mslug/0000.png" \
  "1942|1984 Capcom|./snap/1942/0000.png" \
  "Galaga|1981 Namco|./snap/galaga/0000.png" \
  | gum filter --header "Pick an arcade game")
```

### Fallback Guarantee
1. **Kitty-graphics terminal + supported subcommand (`choose`, `filter`, `confirm`, `input`, `spin`)** → renders Retina glass card over `/dev/tty`.
2. **Unsupported `gum` subcommand (`style`, `table`, `format`, `pager`, `write`, `join`, `file`, `log`)** or **non-Kitty terminal** → transparently `exec`s real upstream `gum` on `PATH` (safely skipping any shim pointing to `sdlk`).
3. **Neither Kitty graphics nor upstream `gum` available** → clean built-in plain-TTY prompts so scripts never crash.

---

## Native `sdlk` Widgets

| Command | Purpose | Output / Exit Code |
|---|---|---|
| `sdlk ask [opts] "Q" "A" "B"...` | Tabbed picker with `/` fuzzy search & live PNG previews (`Label\|Subtitle\|img.png`) | Exit `0..n-1` / bitmask (`--multi`), or `--out FILE` / `--print` to stdout; `255` cancel |
| `sdlk confirm [opts] "Q"` | Centered Yes/No glass modal (`--affirmative`, `--negative`, `--default-no`) | Exit `0` (yes), `1` (no), `255` (cancel) |
| `sdlk input [opts] "Prompt"` | Raycast-style text input (`--placeholder`, `--value`, `--password`, `--char-limit`, `Ctrl+V` paste) | Prints value to stdout; exit `0` or `255` |
| `sdlk slider [opts] "Prompt"` | Liquid-gradient numeric slider (`--min`, `--max`, `--step`, `--value`, `--unit`) | Prints number to stdout; exit `0` or `255` |
| `sdlk spin [opts] -- <cmd...>` | Indeterminate comet spinner card while running `<cmd...>` (`--title`, `--show-output`) | Returns `<cmd...>`'s exit code |
| `sdlk progress [opts] "Title"` | Dual liquid-gradient bars + live throughput sparkline (`rate <num> [unit]`) + vector log | Exit `0` (`done`), `1` (`error`), `255` (cancel) |

## Themes & Environment
Set `--theme NAME` or `SDL_KITTY_ASK_THEME=NAME` to any of:
- `tokyo` *(default — midnight indigo + periwinkle/cyan)*
- `catppuccin` *(Mocha — dark slate + mauve/sky)*
- `nord` *(polar night + frost/aurora)*
- `amber` *(warm obsidian + amber/gold)*
- `light` *(crisp macOS-style light surface + royal/sky)*

Override font via `SDL_KITTY_ASK_FONT=/path/to/font.ttf` or pixel size via `SDL_KITTY_ASK_FONT_SIZE=28`.
