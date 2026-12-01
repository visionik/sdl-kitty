/*
 * sdl_kitty_ask — Bespoke Retina pixel-GUI picker & live progress card for
 * terminals with Kitty graphics (Ghostty, Kitty, WezTerm, iTerm2, Rex).
 *
 * Designed to feel unmistakably non-terminal: proportional Geist typography,
 * layered glassmorphic cards, spring-animated focus pills, vector icons,
 * instant fuzzy filtering, live image previews, and liquid-gradient progress
 * telemetry with live sparklines.
 *
 * Picker mode (default):
 *   sdl_kitty_ask [--multi|-m] [--out FILE] [--subtitle TEXT] [--preview]
 *                 [--font-size PX] [--theme NAME]
 *                 "Question" [--tab "Name"] "Label[|Subtitle[|image.png]]" ...
 *
 *   - With --out FILE: unlimited options (up to 512) across any number of
 *     --tab groups. Writes 0-based selected indices (one per line) to FILE.
 *     Exit 0 on confirm, 255 on cancel.
 *   - Without --out:
 *       Single-select (2..16 options): exit code = chosen index 0..n-1.
 *       Multi-select  (2..7 options):  exit code = bitmask 0..127.
 *       Cancel / Esc:                  exit code = 255.
 *
 * Progress mode (--progress):
 *   sdl_kitty_ask --progress --feed FILE [--wait] [--auto-close MS]
 *                 [--subtitle TEXT] [--font-size PX] [--theme NAME] "Title"
 *
 *   Reads newline-delimited commands from FILE (FIFO or regular file):
 *     <0..100> [status]      Update main progress bar & optional status text
 *     sub <0..100> [label]   Show/update secondary bar (sub -1 hides it)
 *     rate <num> [unit]      Push explicit throughput sample (e.g. rate 4.2 MB/s)
 *     log <text>             Append line to activity log (vector status icons)
 *     title <text>           Update title
 *     done [status]          Mark complete (100%, emerald ring pulse)
 *     error [status]         Mark failed (crimson badge)
 */

#include <SDL3/SDL.h>
#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_sdlrenderer3.h"
#include "geist_regular_compressed.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <sstream>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <map>
#include <poll.h>
#include <string>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>
#include <vector>

namespace {

static const int kMinOptions = 2;
static const int kMaxExitSingleOptions = 16;
static const int kMaxExitMultiOptions = 7;
static const int kMaxFileOptions = 512;
static const int kExitCancel = 255;
static const int kSparkSamples = 64;

/* Kernel-sleep up to timeout_ms waiting for terminal input (STDIN_FILENO) or an
 * optional feed fd, waking instantly on keypresses, mouse, SIGWINCH, or F10/F12
 * without SDL_WaitEventTimeout's 1ms busy-poll fallback on software renderers. */
static bool wait_for_input_ms(int timeout_ms, SDL_Event *out_ev,
                              bool *saw_tty_or_sig, int extra_fd = -1)
{
    if (saw_tty_or_sig) *saw_tty_or_sig = false;
    if (SDL_PollEvent(out_ev)) return true;
    if (timeout_ms <= 0) return false;

    struct pollfd pfds[2];
    nfds_t nfds = 0;
    pfds[nfds].fd = STDIN_FILENO;
    pfds[nfds].events = POLLIN;
    pfds[nfds].revents = 0;
    ++nfds;
    if (extra_fd >= 0) {
        pfds[nfds].fd = extra_fd;
        pfds[nfds].events = POLLIN | POLLHUP;
        pfds[nfds].revents = 0;
        ++nfds;
    }

    const int pr = poll(pfds, nfds, timeout_ms);
    if (pr < 0 && errno == EINTR) {
        if (saw_tty_or_sig) *saw_tty_or_sig = true;
    } else if (pr > 0 && (pfds[0].revents & POLLIN)) {
        if (saw_tty_or_sig) *saw_tty_or_sig = true;
    }
    SDL_PumpEvents();
    return SDL_PollEvent(out_ev);
}

struct AskOption {
    std::string raw;
    std::string label;
    std::string subtitle;
    std::string image_path;
};

struct AskTab {
    std::string name;
    std::vector<int> indices; /* global indices into AskConfig::options */
};

enum class CardMode {
    Ask,
    Progress,
    Confirm,
    Input,
    Slider,
    File,
    Table,
    Write,
    Pager,
    Render,
    Styles,
    Chart
};

struct AskConfig {
    CardMode mode = CardMode::Ask;
    bool multi = false;
    bool confirm_mode = false;
    bool progress = false;
    bool indeterminate = false;
    bool wait_on_done = false;
    bool force_preview = false;
    bool print_labels = false;
    bool start_filter = false;
    bool password = false;
    bool default_yes = true;
    bool show_hidden = false;
    bool pick_files = true;
    bool pick_dirs = false;
    bool show_line_numbers = false;
    bool static_print = false;
    bool chart_live = false;
    bool chart_demo = false;
    bool chart_smooth = true;
    bool chart_latest_point = true;
    int chart_window = 60;
    int multi_limit = 0; /* 0 = unlimited in --multi */
    int char_limit = 256;
    int auto_close_ms = 0;
    float font_size = 0.0f; /* 0 = auto from framebuffer */
    double slider_min = 0.0;
    double slider_max = 100.0;
    double slider_step = 1.0;
    double slider_val = 50.0;
    bool slider_val_set = false;
    std::string default_sel;
    std::string theme;
    std::string out_path;
    std::string feed_path;
    std::string input_path;
    std::string separator = ",";
    std::string render_kind = "markdown";
    std::string border_style = "rounded";
    std::string ui_style;
    std::string chart_type = "auto"; /* auto|area|line|bar|hist */
    std::string export_png;          /* headless offscreen PNG export path */
    int export_w = 1280;
    int export_h = 720;
    std::string question;
    std::string subtitle;
    std::string placeholder;
    std::string initial_value;
    std::string affirmative = "Yes";
    std::string negative = "No";
    std::string unit;
    std::vector<std::string> preselected;
    std::vector<AskOption> options;
    std::vector<AskTab> tabs;
};

struct AskTheme {
    bool is_light = false;
    ImVec4 bg_top;
    ImVec4 bg_bot;
    ImVec4 card_bg;
    ImVec4 card_border;
    ImVec4 surface;
    ImVec4 surface_hover;
    ImVec4 surface_active;
    ImVec4 well_bg;
    ImVec4 border;
    ImVec4 text;
    ImVec4 text_muted;
    ImVec4 heading;
    ImVec4 accent;
    ImVec4 accent2;
    ImVec4 accent_hover;
    ImVec4 accent_active;
    ImVec4 accent_text;
    ImVec4 ok;
    ImVec4 warn;
    ImVec4 err;
    ImVec4 keycap_bg;
    ImVec4 keycap_border;
};

static inline ImVec4 rgb_hex(unsigned hex, float a = 1.0f)
{
    return ImVec4(
        (float)((hex >> 16) & 0xFF) / 255.0f,
        (float)((hex >> 8) & 0xFF) / 255.0f,
        (float)(hex & 0xFF) / 255.0f,
        a);
}

static inline ImVec4 with_alpha(ImVec4 c, float a)
{
    c.w = a;
    return c;
}

static inline ImVec4 lerp_col(const ImVec4 &a, const ImVec4 &b, float t)
{
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    return ImVec4(
        a.x + (b.x - a.x) * t,
        a.y + (b.y - a.y) * t,
        a.z + (b.z - a.z) * t,
        a.w + (b.w - a.w) * t);
}

static inline ImU32 u32(const ImVec4 &c)
{
    return ImGui::ColorConvertFloat4ToU32(c);
}

static inline float clampf(float v, float lo, float hi)
{
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

static AskTheme resolve_theme(const std::string &name)
{
    AskTheme t;
    if (name == "catppuccin" || name == "mocha") {
        t.is_light       = false;
        t.bg_top         = rgb_hex(0x181827);
        t.bg_bot         = rgb_hex(0x11111B);
        t.card_bg        = rgb_hex(0x1E1E2E);
        t.card_border    = rgb_hex(0x45475A);
        t.surface        = rgb_hex(0x252638);
        t.surface_hover  = rgb_hex(0x2F3147);
        t.surface_active = rgb_hex(0x363954);
        t.well_bg        = rgb_hex(0x161624);
        t.border         = rgb_hex(0x3A3D52);
        t.text           = rgb_hex(0xCDD6F4);
        t.text_muted     = rgb_hex(0x9399B2);
        t.heading        = rgb_hex(0xF5E0DC);
        t.accent         = rgb_hex(0xCBA6F7);
        t.accent2        = rgb_hex(0x89DCEB);
        t.accent_hover   = rgb_hex(0xD8BCFA);
        t.accent_active  = rgb_hex(0xB48BE8);
        t.accent_text    = rgb_hex(0x11111B);
        t.ok             = rgb_hex(0xA6E3A1);
        t.warn           = rgb_hex(0xF9E2AF);
        t.err            = rgb_hex(0xF38BA8);
        t.keycap_bg      = rgb_hex(0x2B2D42);
        t.keycap_border  = rgb_hex(0x4C506B);
    } else if (name == "nord") {
        t.is_light       = false;
        t.bg_top         = rgb_hex(0x282E3B);
        t.bg_bot         = rgb_hex(0x1E232E);
        t.card_bg        = rgb_hex(0x2E3440);
        t.card_border    = rgb_hex(0x4C566A);
        t.surface        = rgb_hex(0x363E4D);
        t.surface_hover  = rgb_hex(0x40495B);
        t.surface_active = rgb_hex(0x475266);
        t.well_bg        = rgb_hex(0x242934);
        t.border         = rgb_hex(0x434C5E);
        t.text           = rgb_hex(0xECEFF4);
        t.text_muted     = rgb_hex(0x9BA6B8);
        t.heading        = rgb_hex(0x88C0D0);
        t.accent         = rgb_hex(0x88C0D0);
        t.accent2        = rgb_hex(0xA3BE8C);
        t.accent_hover   = rgb_hex(0x9BCEDD);
        t.accent_active  = rgb_hex(0x6BAAC0);
        t.accent_text    = rgb_hex(0x1E232E);
        t.ok             = rgb_hex(0xA3BE8C);
        t.warn           = rgb_hex(0xEBCB8B);
        t.err            = rgb_hex(0xBF616A);
        t.keycap_bg      = rgb_hex(0x3B4252);
        t.keycap_border  = rgb_hex(0x566177);
    } else if (name == "amber") {
        t.is_light       = false;
        t.bg_top         = rgb_hex(0x1B1612);
        t.bg_bot         = rgb_hex(0x110E0B);
        t.card_bg        = rgb_hex(0x201A15);
        t.card_border    = rgb_hex(0x4D3D2D);
        t.surface        = rgb_hex(0x29211A);
        t.surface_hover  = rgb_hex(0x362B22);
        t.surface_active = rgb_hex(0x423529);
        t.well_bg        = rgb_hex(0x16120E);
        t.border         = rgb_hex(0x3F3326);
        t.text           = rgb_hex(0xF6EFE4);
        t.text_muted     = rgb_hex(0xB5A38F);
        t.heading        = rgb_hex(0xFFD666);
        t.accent         = rgb_hex(0xF5A623);
        t.accent2        = rgb_hex(0xFFD666);
        t.accent_hover   = rgb_hex(0xFFB84D);
        t.accent_active  = rgb_hex(0xD88912);
        t.accent_text    = rgb_hex(0x16110C);
        t.ok             = rgb_hex(0x7FD18B);
        t.warn           = rgb_hex(0xFFD666);
        t.err            = rgb_hex(0xF26D6D);
        t.keycap_bg      = rgb_hex(0x30261E);
        t.keycap_border  = rgb_hex(0x574636);
    } else if (name == "light") {
        t.is_light       = true;
        t.bg_top         = rgb_hex(0xF4F7FC);
        t.bg_bot         = rgb_hex(0xE8EEF7);
        t.card_bg        = rgb_hex(0xFFFFFF);
        t.card_border    = rgb_hex(0xCBD5E4);
        t.surface        = rgb_hex(0xF3F6FB);
        t.surface_hover  = rgb_hex(0xE6EEF9);
        t.surface_active = rgb_hex(0xDAE6F7);
        t.well_bg        = rgb_hex(0xEDF2F9);
        t.border         = rgb_hex(0xD3DCE9);
        t.text           = rgb_hex(0x161D2B);
        t.text_muted     = rgb_hex(0x5C6B82);
        t.heading        = rgb_hex(0x0B4FB3);
        t.accent         = rgb_hex(0x0969DA);
        t.accent2        = rgb_hex(0x0EA5E9);
        t.accent_hover   = rgb_hex(0x1F7AE6);
        t.accent_active  = rgb_hex(0x0550AE);
        t.accent_text    = rgb_hex(0xFFFFFF);
        t.ok             = rgb_hex(0x1A7F37);
        t.warn           = rgb_hex(0xB45309);
        t.err            = rgb_hex(0xCF222E);
        t.keycap_bg      = rgb_hex(0xEDF1F7);
        t.keycap_border  = rgb_hex(0xC3CEE0);
    } else if (name == "omarchy" || name == "hypr" || name == "hyprland") {
        /* Authentic Omarchy (Tokyo Night obsidian-plum + crimson-rose #F7768E & electric purple #BB9AF7) */
        t.is_light       = false;
        t.bg_top         = rgb_hex(0x160F24);
        t.bg_bot         = rgb_hex(0x1E0D1D);
        t.card_bg        = rgb_hex(0x1A1B26);
        t.card_border    = rgb_hex(0xF7768E);
        t.surface        = rgb_hex(0x211F32);
        t.surface_hover  = rgb_hex(0x2A243D);
        t.surface_active = rgb_hex(0x312848);
        t.well_bg        = rgb_hex(0x14131E);
        t.border         = rgb_hex(0x3D3557);
        t.text           = rgb_hex(0xE2DCF5);
        t.text_muted     = rgb_hex(0x9489B3);
        t.heading        = rgb_hex(0xF7768E);
        t.accent         = rgb_hex(0xF7768E);
        t.accent2        = rgb_hex(0xBB9AF7);
        t.accent_hover   = rgb_hex(0xFF94A8);
        t.accent_active  = rgb_hex(0xDC5570);
        t.accent_text    = rgb_hex(0x14101C);
        t.ok             = rgb_hex(0xBB9AF7);
        t.warn           = rgb_hex(0xE0AF68);
        t.err            = rgb_hex(0xF7768E);
        t.keycap_bg      = rgb_hex(0x221E33);
        t.keycap_border  = rgb_hex(0x493D66);
    } else {
        /* Default: "tokyo" — deep midnight obsidian-indigo + electric periwinkle/cyan */
        t.is_light       = false;
        t.bg_top         = rgb_hex(0x131726);
        t.bg_bot         = rgb_hex(0x0C0F1B);
        t.card_bg        = rgb_hex(0x171C2F);
        t.card_border    = rgb_hex(0x313C62);
        t.surface        = rgb_hex(0x1E243C);
        t.surface_hover  = rgb_hex(0x273052);
        t.surface_active = rgb_hex(0x2E3963);
        t.well_bg        = rgb_hex(0x111524);
        t.border         = rgb_hex(0x2B3455);
        t.text           = rgb_hex(0xECF1FF);
        t.text_muted     = rgb_hex(0x8D9BBF);
        t.heading        = rgb_hex(0x7DCFFF);
        t.accent         = rgb_hex(0x7AA2F7);
        t.accent2        = rgb_hex(0x2AC3DE);
        t.accent_hover   = rgb_hex(0x90B5FF);
        t.accent_active  = rgb_hex(0x5D86E3);
        t.accent_text    = rgb_hex(0x0C1020);
        t.ok             = rgb_hex(0x73DACA);
        t.warn           = rgb_hex(0xE0AF68);
        t.err            = rgb_hex(0xF7768E);
        t.keycap_bg      = rgb_hex(0x232B47);
        t.keycap_border  = rgb_hex(0x3D4B7A);
    }
    return t;
}

static const int kNumThemes = 6;
static const char *const kThemeNames[kNumThemes] = {
    "tokyo", "catppuccin", "nord", "amber", "light", "omarchy"
};
static const char *const kThemeLabels[kNumThemes] = {
    "Tokyo Night", "Catppuccin Mocha", "Nord", "Amber", "Light", "Omarchy"
};

static int theme_index_for_name(const std::string &name)
{
    for (int i = 0; i < kNumThemes; ++i) {
        if (name == kThemeNames[i]) return i;
    }
    return 0;
}

/* Persist SDL_KITTY_ASK_THEME into ~/.config/sdl-kitty/env.sh (respecting
 * SDLK_CONFIG_FILE / XDG_CONFIG_HOME) while preserving all other saved lines. */
enum class UiStyle {
    Mica = 0,     /* Crisp Fluent/Mica-inspired flat elevation + right caption strip */
    Aqua,         /* Translucent Liquid Glass + aurora bokeh + 3-dot left toolbar */
    Platinum,     /* Retro 90s pinstripe titlebar + 3D bevels + double-ringed default CTA */
    Cube,         /* Jet-black titlebar workstation + sharp chiseled 0px 3D bevels */
    Minimal,      /* Swiss editorial: zero chrome, hairline rules, pure typography */
    Neon,         /* Perspective grid + 45-deg chamfered HUD + additive bloom */
    Beos,         /* BeOS R5 / Haiku: partial-width yellow folder-tab titlebar + crisp bevels */
    Teenage,      /* Dieter Rams / OP-1: anodized chassis + speaker dot grille + LED accents */
    Brutal,       /* Neo-Brutalist pop: thick solid ink borders + hard offset shadows */
    Lcars,        /* Star Trek LCARS: sweeping curved elbow spine + segmented pill rails */
    Sgi,          /* IRIX 4Dwm Indigo Magic: sculpted 3D frame + corner L-bracket seams */
    Eink,         /* 1-bit System 1 / Playdate / e-paper: crisp ink + ordered stipple dither */
    Motif,        /* Solaris CDE / OSF Motif: chunky 4-sided frame + 3D diamond radios */
    Blueprint,    /* Architectural CAD: major/minor grid + dimension marks + title block */
    Scope,        /* Tektronix / CRT Oscilloscope: phosphor graticule + curved bezel glow */
    Amiga,        /* Amiga Workbench 2/3: bold 2px embossed bevels + overlapping depth gadget */
    Win95,        /* Windows 95 Chicago: gradient titlebar + double bevels + dotted focus */
    Tufte,        /* Archival book print: double editorial rules + left marginalia column */
    Gem,          /* Atari ST GEM / TOS: stippled desktop + right scrollbar + double-ring CTA */
    Omarchy       /* Arch + Hyprland + Waybar + Walker: floating top bar + gradient border */
};

static const int kNumStyles = 20;
static const char *const kStyleNames[kNumStyles] = {
    "mica", "aqua", "platinum", "cube", "minimal", "neon",
    "beos", "teenage", "brutal", "lcars", "sgi", "eink",
    "motif", "blueprint", "scope", "amiga", "win95", "tufte",
    "gem", "omarchy"
};
static const char *const kStyleLabels[kNumStyles] = {
    "Mica", "Aqua", "Platinum", "Cube", "Minimal", "Neon",
    "BeOS", "Teenage", "Brutal", "LCARS", "SGI IRIX", "E-Ink",
    "Motif CDE", "Blueprint", "Scope CRT", "Amiga WB", "Win95", "Tufte",
    "Atari GEM", "Omarchy"
};

static UiStyle g_ui_style = UiStyle::Mica;
static int g_ui_style_idx = 0;

static bool style_is_sharp(UiStyle s)
{
    switch (s) {
    case UiStyle::Platinum:
    case UiStyle::Cube:
    case UiStyle::Neon:
    case UiStyle::Beos:
    case UiStyle::Brutal:
    case UiStyle::Sgi:
    case UiStyle::Eink:
    case UiStyle::Motif:
    case UiStyle::Blueprint:
    case UiStyle::Scope:
    case UiStyle::Amiga:
    case UiStyle::Win95:
    case UiStyle::Gem:
    case UiStyle::Omarchy:
        return true;
    default:
        return false;
    }
}

static bool style_is_beveled(UiStyle s)
{
    switch (s) {
    case UiStyle::Platinum:
    case UiStyle::Cube:
    case UiStyle::Beos:
    case UiStyle::Sgi:
    case UiStyle::Motif:
    case UiStyle::Amiga:
    case UiStyle::Win95:
        return true;
    default:
        return false;
    }
}

static bool style_is_editorial(UiStyle s)
{
    return s == UiStyle::Minimal || s == UiStyle::Tufte;
}

static int resolve_style_index(const std::string &name)
{
    if (name.empty() || name == "mica" || name == "fluent" || name == "modern" || name == "default") return 0;
    if (name == "aqua" || name == "glass" || name == "frosted" || name == "tahoe") return 1;
    if (name == "platinum" || name == "classic" || name == "retro" || name == "pinstripe") return 2;
    if (name == "cube" || name == "workstation" || name == "chisel" || name == "slate") return 3;
    if (name == "minimal" || name == "swiss" || name == "clean" || name == "paper") return 4;
    if (name == "neon" || name == "grid" || name == "cyber" || name == "hud") return 5;
    if (name == "beos" || name == "haiku" || name == "r5") return 6;
    if (name == "teenage" || name == "braun" || name == "op1" || name == "rams") return 7;
    if (name == "brutal" || name == "neobrutal" || name == "pop" || name == "gumroad") return 8;
    if (name == "lcars" || name == "trek" || name == "starfleet") return 9;
    if (name == "sgi" || name == "irix" || name == "4dwm" || name == "indigo") return 10;
    if (name == "eink" || name == "playdate" || name == "1bit" || name == "dither" || name == "system1") return 11;
    if (name == "motif" || name == "cde" || name == "solaris" || name == "x11") return 12;
    if (name == "blueprint" || name == "cad" || name == "drafting") return 13;
    if (name == "scope" || name == "crt" || name == "tektronix" || name == "oscilloscope" || name == "phosphor") return 14;
    if (name == "amiga" || name == "workbench" || name == "wb" || name == "kickstart") return 15;
    if (name == "win95" || name == "chicago" || name == "95" || name == "classic95") return 16;
    if (name == "tufte" || name == "editorial" || name == "academic" || name == "print" || name == "book") return 17;
    if (name == "gem" || name == "atari" || name == "atarist" || name == "tos" || name == "aes") return 18;
    if (name == "omarchy" || name == "hypr" || name == "hyprland" || name == "dhh" || name == "arch" || name == "walker") return 19;
    return 0;
}

static void set_ui_style_index(int idx)
{
    g_ui_style_idx = ((idx % kNumStyles) + kNumStyles) % kNumStyles;
    g_ui_style = (UiStyle)g_ui_style_idx;
}

/* Era-authentic font bank (zero bloat: loads system TTFs if present, falls back cleanly to embedded Geist) */
struct EraFontBank {
    bool custom_override = false;
    ImFont *sans      = nullptr; /* Geist Sans */
    ImFont *serif     = nullptr; /* Georgia / Charter / DejaVu Serif -> Tufte */
    ImFont *mono      = nullptr; /* SFNSMono / Menlo / JetBrains Mono -> Omarchy, Scope, Blueprint, Neon */
    ImFont *retro     = nullptr; /* Andale Mono / Courier New Bold -> Atari GEM, E-Ink, Amiga */
    ImFont *condensed = nullptr; /* DIN Condensed Bold / Avenir Next Condensed -> LCARS */
    ImFont *bold      = nullptr; /* DIN Alternate Bold / Futura -> Brutal */
    const char *serif_name     = "Geist Sans";
    const char *mono_name      = "Geist Sans";
    const char *retro_name     = "Geist Sans";
    const char *condensed_name = "Geist Sans";
    const char *bold_name      = "Geist Sans";
};

static EraFontBank g_era_fonts;

static ImFont *try_load_era_font(ImGuiIO &io, float px, const char *const *paths,
                                 const char *const *names, const char *&out_name)
{
    ImFontConfig cfg;
    cfg.OversampleH = 2;
    cfg.OversampleV = 1;
    cfg.PixelSnapH = true;
    for (int i = 0; paths[i] != nullptr; ++i) {
        if (access(paths[i], R_OK) == 0) {
            ImFont *f = io.Fonts->AddFontFromFileTTF(paths[i], px, &cfg);
            if (f) {
                out_name = names[i];
                return f;
            }
        }
    }
    return nullptr;
}

static void init_era_fonts(ImGuiIO &io, ImFont *base_font, float font_size, bool custom_override)
{
    g_era_fonts.custom_override = custom_override;
    g_era_fonts.sans = base_font;
    if (custom_override) return;

    static const char *const kSerifPaths[] = {
        "/System/Library/Fonts/Supplemental/Georgia.ttf",
        "/System/Library/Fonts/Supplemental/Charter.ttc",
        "/System/Library/Fonts/Palatino.ttc",
        "/usr/share/fonts/truetype/dejavu/DejaVuSerif.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSerif-Regular.ttf",
        nullptr
    };
    static const char *const kSerifNames[] = {
        "Georgia Serif", "Charter Serif", "Palatino Serif", "DejaVu Serif", "Liberation Serif"
    };
    static const char *const kMonoPaths[] = {
        "/System/Library/Fonts/SFNSMono.ttf",
        "/System/Library/Fonts/Menlo.ttc",
        "/usr/share/fonts/truetype/jetbrains-mono/JetBrainsMono-Regular.ttf",
        "/usr/share/fonts/TTF/JetBrainsMono-Regular.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
        nullptr
    };
    static const char *const kMonoNames[] = {
        "SF Mono", "Menlo Mono", "JetBrains Mono", "JetBrains Mono", "DejaVu Mono"
    };
    static const char *const kRetroPaths[] = {
        "/System/Library/Fonts/Supplemental/Andale Mono.ttf",
        "/System/Library/Fonts/Supplemental/Courier New Bold.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf",
        nullptr
    };
    static const char *const kRetroNames[] = {
        "Andale Mono", "Courier Bold", "DejaVu Mono Bold"
    };
    static const char *const kCondPaths[] = {
        "/System/Library/Fonts/Supplemental/DIN Condensed Bold.ttf",
        "/System/Library/Fonts/Avenir Next Condensed.ttc",
        "/usr/share/fonts/truetype/dejavu/DejaVuSansCondensed-Bold.ttf",
        nullptr
    };
    static const char *const kCondNames[] = {
        "DIN Condensed", "Avenir Condensed", "DejaVu Condensed"
    };
    static const char *const kBoldPaths[] = {
        "/System/Library/Fonts/Supplemental/DIN Alternate Bold.ttf",
        "/System/Library/Fonts/Supplemental/Futura.ttc",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
        nullptr
    };
    static const char *const kBoldNames[] = {
        "DIN Bold", "Futura Bold", "DejaVu Bold"
    };

    g_era_fonts.serif     = try_load_era_font(io, font_size * 1.02f, kSerifPaths, kSerifNames, g_era_fonts.serif_name);
    g_era_fonts.mono      = try_load_era_font(io, font_size * 0.94f, kMonoPaths,  kMonoNames,  g_era_fonts.mono_name);
    g_era_fonts.retro     = try_load_era_font(io, font_size * 0.94f, kRetroPaths, kRetroNames, g_era_fonts.retro_name);
    g_era_fonts.condensed = try_load_era_font(io, font_size * 1.12f, kCondPaths,  kCondNames,  g_era_fonts.condensed_name);
    g_era_fonts.bold      = try_load_era_font(io, font_size * 1.00f, kBoldPaths,  kBoldNames,  g_era_fonts.bold_name);
}

static ImFont *font_for_style(UiStyle st, ImFont *fallback)
{
    if (g_era_fonts.custom_override) return fallback;
    switch (st) {
    case UiStyle::Tufte:
        return g_era_fonts.serif ? g_era_fonts.serif : fallback;
    case UiStyle::Omarchy:
    case UiStyle::Scope:
    case UiStyle::Blueprint:
    case UiStyle::Neon:
        return g_era_fonts.mono ? g_era_fonts.mono : fallback;
    case UiStyle::Gem:
    case UiStyle::Eink:
    case UiStyle::Amiga:
        return g_era_fonts.retro ? g_era_fonts.retro : (g_era_fonts.mono ? g_era_fonts.mono : fallback);
    case UiStyle::Lcars:
        return g_era_fonts.condensed ? g_era_fonts.condensed : fallback;
    case UiStyle::Brutal:
        return g_era_fonts.bold ? g_era_fonts.bold : fallback;
    default:
        return g_era_fonts.sans ? g_era_fonts.sans : fallback;
    }
}

static const char *font_label_for_style(UiStyle st)
{
    if (g_era_fonts.custom_override) return "Custom TTF";
    switch (st) {
    case UiStyle::Tufte:     return g_era_fonts.serif ? g_era_fonts.serif_name : "Geist Sans";
    case UiStyle::Omarchy:
    case UiStyle::Scope:
    case UiStyle::Blueprint:
    case UiStyle::Neon:      return g_era_fonts.mono ? g_era_fonts.mono_name : "Geist Sans";
    case UiStyle::Gem:
    case UiStyle::Eink:
    case UiStyle::Amiga:     return g_era_fonts.retro ? g_era_fonts.retro_name : "Geist Sans";
    case UiStyle::Lcars:     return g_era_fonts.condensed ? g_era_fonts.condensed_name : "Geist Sans";
    case UiStyle::Brutal:    return g_era_fonts.bold ? g_era_fonts.bold_name : "Geist Sans";
    default:                 return "Geist Sans";
    }
}

static bool persist_env_value(const char *env_key, const char *val)
{
    if (!env_key || !env_key[0] || !val || !val[0]) return false;
    std::string cfg_path;
    const char *explicit_cfg = std::getenv("SDLK_CONFIG_FILE");
    if (explicit_cfg && explicit_cfg[0]) {
        cfg_path = explicit_cfg;
    } else {
        const char *xdg = std::getenv("XDG_CONFIG_HOME");
        const char *home = std::getenv("HOME");
        std::string dir;
        if (xdg && xdg[0]) {
            dir = std::string(xdg) + "/sdl-kitty";
        } else if (home && home[0]) {
            dir = std::string(home) + "/.config/sdl-kitty";
        } else {
            return false;
        }
        (void)mkdir(dir.c_str(), 0755);
        cfg_path = dir + "/env.sh";
    }
    const size_t slash = cfg_path.rfind('/');
    if (slash != std::string::npos && slash > 0) {
        (void)mkdir(cfg_path.substr(0, slash).c_str(), 0755);
    }

    const std::string p1 = std::string("export ") + env_key + "=";
    const std::string p2 = std::string(env_key) + "=";
    const std::string new_ln = p1 + "\"" + val + "\"";
    std::vector<std::string> lines;
    bool replaced = false;
    if (FILE *in = std::fopen(cfg_path.c_str(), "r")) {
        char buf[1024];
        while (std::fgets(buf, sizeof(buf), in)) {
            std::string ln(buf);
            while (!ln.empty() && (ln.back() == '\n' || ln.back() == '\r')) ln.pop_back();
            if (ln.rfind(p1, 0) == 0 || ln.rfind(p2, 0) == 0) {
                lines.push_back(new_ln);
                replaced = true;
            } else {
                lines.push_back(ln);
            }
        }
        std::fclose(in);
    } else {
        lines.push_back("# sdl-kitty user defaults (auto-loaded by sdlk; explicit env vars override)");
    }
    if (!replaced) lines.push_back(new_ln);

    const std::string tmp_path = cfg_path + ".tmp." + std::to_string((long)getpid());
    FILE *out = std::fopen(tmp_path.c_str(), "w");
    if (!out) return false;
    for (const std::string &ln : lines) {
        std::fprintf(out, "%s\n", ln.c_str());
    }
    std::fclose(out);
    if (std::rename(tmp_path.c_str(), cfg_path.c_str()) != 0) {
        (void)std::remove(tmp_path.c_str());
        return false;
    }
    return true;
}

static bool persist_theme_to_env(const char *theme_name)
{
    const bool ok1 = persist_env_value("SDL_KITTY_ASK_THEME", theme_name);
    const bool ok2 = persist_env_value("SDL_KITTY_ASK_STYLE", kStyleNames[g_ui_style_idx]);
    return ok1 && ok2;
}

/* Floating toast shown briefly when cycling theme (Ctrl+T), style (Ctrl+Y), or saving (Ctrl+S). */
static bool draw_theme_toast(ImDrawList *dl, ImFont *font, float font_size,
                             const ImVec2 &cmin, const ImVec2 &cmax,
                             const AskTheme &theme, int theme_idx,
                             Uint64 toast_ms, Uint64 now_ms, bool saved_toast = false)
{
    if (toast_ms == 0 || now_ms < toast_ms) return false;
    const Uint64 age = now_ms - toast_ms;
    const Uint64 total_ms = 1450;
    if (age >= total_ms) return false;
    float alpha = 1.0f;
    if (age < 120) {
        alpha = (float)age / 120.0f;
    } else if (age > 1020) {
        alpha = 1.0f - (float)(age - 1020) / (float)(total_ms - 1020);
    }
    alpha = clampf(alpha, 0.0f, 1.0f);

    char label[128];
    if (saved_toast) {
        std::snprintf(label, sizeof(label), "Saved  %s · %s",
                      kThemeLabels[theme_idx % kNumThemes], kStyleLabels[g_ui_style_idx]);
    } else {
        std::snprintf(label, sizeof(label), "%s · %s  (^T theme · ^Y style · ^S save)",
                      kThemeLabels[theme_idx % kNumThemes], kStyleLabels[g_ui_style_idx]);
    }
    const float sz = font_size * 0.68f;
    const ImVec2 tsz = font->CalcTextSizeA(sz, FLT_MAX, 0.0f, label);
    const float swatch_w = sz * 1.45f;
    const float pad_x = sz * 0.85f;
    const float pw = pad_x * 2.0f + swatch_w + tsz.x;
    const float ph = sz * 1.78f;
    const float cx = (cmin.x + cmax.x) * 0.5f;
    const float slide = (1.0f - alpha) * -6.0f;
    const ImVec2 p0(cx - pw * 0.5f, cmin.y + 12.0f + slide);
    const ImVec2 p1(p0.x + pw, p0.y + ph);

    const ImVec4 rim_col = saved_toast ? theme.ok : theme.accent;
    const bool sharp = style_is_sharp(g_ui_style);
    const float rad = sharp ? 0.0f
                      : (style_is_editorial(g_ui_style) ? 3.0f
                         : ((g_ui_style == UiStyle::Mica || g_ui_style == UiStyle::Omarchy || g_ui_style == UiStyle::Teenage)
                                ? 6.0f : ph * 0.5f));
    if (!style_is_editorial(g_ui_style)) {
        const float ox = (g_ui_style == UiStyle::Brutal) ? 5.0f
                         : ((style_is_beveled(g_ui_style) || g_ui_style == UiStyle::Gem || g_ui_style == UiStyle::Eink) ? 3.0f : 0.0f);
        const float oy = (g_ui_style == UiStyle::Brutal) ? 5.0f : 3.0f;
        const int sa = (g_ui_style == UiStyle::Brutal) ? (int)(alpha * 225.0f) : (int)(alpha * 78.0f);
        dl->AddRectFilled(ImVec2(p0.x + ox, p0.y + oy), ImVec2(p1.x + ox, p1.y + oy + (g_ui_style == UiStyle::Brutal ? 0.0f : 2.0f)),
                          IM_COL32(0, 0, 0, sa), rad);
    }
    dl->AddRectFilled(p0, p1, u32(with_alpha(theme.surface_active, 0.96f * alpha)), rad);
    const float bw = (g_ui_style == UiStyle::Brutal) ? 2.5f
                     : ((g_ui_style == UiStyle::Neon || g_ui_style == UiStyle::Omarchy || g_ui_style == UiStyle::Eink) ? 1.8f : 1.25f);
    const ImVec4 border_c = (g_ui_style == UiStyle::Brutal) ? rgb_hex(0x000000) : rim_col;
    dl->AddRect(p0, p1, u32(with_alpha(border_c, 0.90f * alpha)), rad, 0, bw);

    const float cy = (p0.y + p1.y) * 0.5f;
    const float dr = sz * 0.28f;
    if (saved_toast) {
        dl->AddCircleFilled(ImVec2(p0.x + pad_x + dr * 1.4f, cy), dr * 1.35f,
                            u32(with_alpha(theme.ok, alpha)), 20);
    } else {
        dl->AddCircleFilled(ImVec2(p0.x + pad_x + dr, cy), dr,
                            u32(with_alpha(theme.accent, alpha)), 20);
        dl->AddCircleFilled(ImVec2(p0.x + pad_x + dr * 2.75f, cy), dr,
                            u32(with_alpha(theme.accent2, alpha)), 20);
    }

    dl->AddText(font, sz, ImVec2(p0.x + pad_x + swatch_w, p0.y + (ph - tsz.y) * 0.5f),
                u32(with_alpha(theme.text, alpha)), label);
    return true;
}

static void apply_base_style(ImGuiStyle &style, const AskTheme &t)
{
    ImVec4 *c = style.Colors;
    c[ImGuiCol_Text]                 = t.text;
    c[ImGuiCol_TextDisabled]         = t.text_muted;
    c[ImGuiCol_WindowBg]             = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_ChildBg]              = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_PopupBg]              = t.card_bg;
    c[ImGuiCol_Border]               = t.border;
    c[ImGuiCol_BorderShadow]         = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_FrameBg]              = t.surface;
    c[ImGuiCol_FrameBgHovered]       = t.surface_hover;
    c[ImGuiCol_FrameBgActive]        = t.surface_active;
    c[ImGuiCol_Button]               = t.surface;
    c[ImGuiCol_ButtonHovered]        = t.surface_hover;
    c[ImGuiCol_ButtonActive]         = t.surface_active;
    c[ImGuiCol_ScrollbarBg]          = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_ScrollbarGrab]        = with_alpha(t.border, 0.75f);
    c[ImGuiCol_ScrollbarGrabHovered] = with_alpha(t.accent, 0.65f);
    c[ImGuiCol_ScrollbarGrabActive]  = t.accent;
    c[ImGuiCol_NavCursor]            = ImVec4(0, 0, 0, 0);

    style.WindowRounding    = 0.0f;
    style.ChildRounding     = 10.0f;
    style.FrameRounding     = 8.0f;
    style.ScrollbarRounding = 6.0f;
    style.ScrollbarSize     = 7.0f;
    style.WindowBorderSize  = 0.0f;
    style.ChildBorderSize   = 0.0f;
    style.FrameBorderSize   = 0.0f;
    style.WindowPadding     = ImVec2(0.0f, 0.0f);
    style.ItemSpacing       = ImVec2(8.0f, 6.0f);
    style.AntiAliasedLines  = true;
    style.AntiAliasedFill   = true;
}

/* -------------------------------------------------------------------------
 * Option parsing ("Label|Subtitle|image.png") & path expansion
 * ------------------------------------------------------------------------- */

static std::string expand_tilde(const std::string &p)
{
    if (p.size() >= 2 && p[0] == '~' && p[1] == '/') {
        const char *home = std::getenv("HOME");
        if (home && home[0]) {
            return std::string(home) + p.substr(1);
        }
    }
    return p;
}

static AskOption parse_option_string(const std::string &raw)
{
    AskOption opt;
    opt.raw = raw;
    const size_t p1 = raw.find('|');
    if (p1 == std::string::npos) {
        opt.label = raw;
        return opt;
    }
    opt.label = raw.substr(0, p1);
    const size_t p2 = raw.find('|', p1 + 1);
    if (p2 == std::string::npos) {
        opt.subtitle = raw.substr(p1 + 1);
    } else {
        opt.subtitle = raw.substr(p1 + 1, p2 - p1 - 1);
        opt.image_path = expand_tilde(raw.substr(p2 + 1));
    }
    return opt;
}

/* -------------------------------------------------------------------------
 * Fuzzy matching (case-insensitive subsequence with match bitmask/positions)
 * ------------------------------------------------------------------------- */

struct FuzzyResult {
    bool matched = false;
    int score = 0;
    std::vector<int> label_hits; /* byte indices in label that matched */
};

static FuzzyResult fuzzy_match(const std::string &query,
                               const std::string &label,
                               const std::string &subtitle)
{
    FuzzyResult res;
    if (query.empty()) {
        res.matched = true;
        return res;
    }

    auto try_str = [&](const std::string &hay, bool record_hits, int base_bonus) -> bool {
        size_t qi = 0;
        int score = base_bonus;
        int consec = 0;
        std::vector<int> hits;
        for (size_t hi = 0; hi < hay.size() && qi < query.size(); ++hi) {
            const unsigned char hc = (unsigned char)hay[hi];
            const unsigned char qc = (unsigned char)query[qi];
            if (std::tolower(hc) == std::tolower(qc)) {
                if (record_hits) {
                    hits.push_back((int)hi);
                }
                score += 10 + consec * 8;
                if (hi == 0 || hay[hi - 1] == ' ' || hay[hi - 1] == '-' ||
                    hay[hi - 1] == '_' || hay[hi - 1] == '/') {
                    score += 14;
                }
                ++consec;
                ++qi;
            } else {
                consec = 0;
            }
        }
        if (qi == query.size()) {
            res.matched = true;
            res.score = score - (int)hay.size() / 4;
            if (record_hits) {
                res.label_hits.swap(hits);
            }
            return true;
        }
        return false;
    };

    if (try_str(label, true, 100)) {
        return res;
    }
    if (!subtitle.empty() && try_str(subtitle, false, 20)) {
        return res;
    }
    /* Also allow matching across "label subtitle" combined */
    if (!subtitle.empty()) {
        std::string combined = label + " " + subtitle;
        try_str(combined, false, 10);
    }
    return res;
}

/* -------------------------------------------------------------------------
 * Lazy PNG / BMP preview texture cache (via SDL3 built-in SDL_LoadPNG)
 * ------------------------------------------------------------------------- */

struct PreviewTex {
    SDL_Texture *tex = nullptr;
    int w = 0;
    int h = 0;
    bool attempted = false;
};

class PreviewCache {
public:
    explicit PreviewCache(SDL_Renderer *r) : renderer_(r) {}
    ~PreviewCache()
    {
        for (auto &kv : cache_) {
            if (kv.second.tex) {
                SDL_DestroyTexture(kv.second.tex);
            }
        }
    }

    const PreviewTex *get(const std::string &path)
    {
        if (path.empty()) {
            return nullptr;
        }
        auto it = cache_.find(path);
        if (it != cache_.end()) {
            return it->second.tex ? &it->second : nullptr;
        }

        PreviewTex entry;
        entry.attempted = true;
        SDL_Surface *surf = nullptr;
        const size_t dot = path.rfind('.');
        std::string ext;
        if (dot != std::string::npos) {
            ext = path.substr(dot);
            for (char &ch : ext) {
                ch = (char)std::tolower((unsigned char)ch);
            }
        }
        if (ext == ".bmp") {
            surf = SDL_LoadBMP(path.c_str());
        } else {
            surf = SDL_LoadPNG(path.c_str());
            if (!surf && ext.empty()) {
                surf = SDL_LoadBMP(path.c_str());
            }
        }
        if (surf) {
            /* Pre-scale large artwork once so software SDLRenderer3 stays <0.3ms/frame */
            const int max_dim = 640;
            if (surf->w > max_dim || surf->h > max_dim) {
                const float scale = std::min((float)max_dim / (float)surf->w,
                                             (float)max_dim / (float)surf->h);
                const int nw = std::max(1, (int)std::lroundf((float)surf->w * scale));
                const int nh = std::max(1, (int)std::lroundf((float)surf->h * scale));
                SDL_Surface *scaled = SDL_ScaleSurface(surf, nw, nh, SDL_SCALEMODE_LINEAR);
                if (scaled) {
                    SDL_DestroySurface(surf);
                    surf = scaled;
                }
            }
            SDL_Texture *tex = SDL_CreateTextureFromSurface(renderer_, surf);
            if (tex) {
                SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_LINEAR);
                SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
                entry.tex = tex;
                entry.w = surf->w;
                entry.h = surf->h;
            }
            SDL_DestroySurface(surf);
        }
        auto ins = cache_.emplace(path, entry);
        return ins.first->second.tex ? &ins.first->second : nullptr;
    }

private:
    SDL_Renderer *renderer_;
    std::map<std::string, PreviewTex> cache_;
};

/* -------------------------------------------------------------------------
 * Bespoke ImDrawList visual primitives
 * ------------------------------------------------------------------------- */

enum class VecIcon {
    None,
    Check,
    Cross,
    Download,
    Arrow,
    Warn,
    Dot,
    Search,
    Spinner,
    Gamepad,
    Sparkle,
    Terminal
};

static void draw_vec_icon(ImDrawList *dl, ImVec2 center, float r, VecIcon kind,
                          ImVec4 col, float now_sec = 0.0f)
{
    const float th = clampf(r * 0.24f, 1.7f, 3.2f);
    const ImU32 cu = u32(col);

    switch (kind) {
    case VecIcon::Check: {
        dl->AddCircleFilled(center, r * 1.05f, u32(with_alpha(col, 0.16f)), 24);
        dl->AddCircle(center, r * 1.05f, u32(with_alpha(col, 0.45f)), 24, 1.2f);
        ImVec2 pts[3] = {
            ImVec2(center.x - r * 0.46f, center.y + r * 0.04f),
            ImVec2(center.x - r * 0.10f, center.y + r * 0.40f),
            ImVec2(center.x + r * 0.50f, center.y - r * 0.36f)
        };
        dl->AddPolyline(pts, 3, cu, ImDrawFlags_None, th);
        break;
    }
    case VecIcon::Cross: {
        dl->AddCircleFilled(center, r * 1.05f, u32(with_alpha(col, 0.16f)), 24);
        dl->AddCircle(center, r * 1.05f, u32(with_alpha(col, 0.45f)), 24, 1.2f);
        const float d = r * 0.42f;
        dl->AddLine(ImVec2(center.x - d, center.y - d), ImVec2(center.x + d, center.y + d), cu, th);
        dl->AddLine(ImVec2(center.x - d, center.y + d), ImVec2(center.x + d, center.y - d), cu, th);
        break;
    }
    case VecIcon::Download: {
        dl->AddCircleFilled(center, r * 1.05f, u32(with_alpha(col, 0.14f)), 24);
        dl->AddLine(ImVec2(center.x, center.y - r * 0.50f),
                    ImVec2(center.x, center.y + r * 0.28f), cu, th * 0.9f);
        ImVec2 head[3] = {
            ImVec2(center.x - r * 0.36f, center.y - r * 0.02f),
            ImVec2(center.x,             center.y + r * 0.34f),
            ImVec2(center.x + r * 0.36f, center.y - r * 0.02f)
        };
        dl->AddPolyline(head, 3, cu, ImDrawFlags_None, th * 0.9f);
        dl->AddLine(ImVec2(center.x - r * 0.46f, center.y + r * 0.54f),
                    ImVec2(center.x + r * 0.46f, center.y + r * 0.54f), cu, th * 0.9f);
        break;
    }
    case VecIcon::Arrow: {
        dl->AddLine(ImVec2(center.x - r * 0.48f, center.y),
                    ImVec2(center.x + r * 0.42f, center.y), cu, th * 0.9f);
        ImVec2 head[3] = {
            ImVec2(center.x + r * 0.06f, center.y - r * 0.36f),
            ImVec2(center.x + r * 0.46f, center.y),
            ImVec2(center.x + r * 0.06f, center.y + r * 0.36f)
        };
        dl->AddPolyline(head, 3, cu, ImDrawFlags_None, th * 0.9f);
        break;
    }
    case VecIcon::Warn: {
        ImVec2 tri[3] = {
            ImVec2(center.x,             center.y - r * 0.85f),
            ImVec2(center.x - r * 0.85f, center.y + r * 0.68f),
            ImVec2(center.x + r * 0.85f, center.y + r * 0.68f)
        };
        dl->AddTriangleFilled(tri[0], tri[1], tri[2], u32(with_alpha(col, 0.16f)));
        dl->AddTriangle(tri[0], tri[1], tri[2], cu, th * 0.78f);
        dl->AddLine(ImVec2(center.x, center.y - r * 0.32f),
                    ImVec2(center.x, center.y + r * 0.16f), cu, th * 0.85f);
        dl->AddCircleFilled(ImVec2(center.x, center.y + r * 0.42f), th * 0.55f, cu, 12);
        break;
    }
    case VecIcon::Dot: {
        dl->AddCircleFilled(center, r * 0.58f, u32(with_alpha(col, 0.20f)), 16);
        dl->AddCircleFilled(center, r * 0.30f, cu, 16);
        break;
    }
    case VecIcon::Search: {
        const ImVec2 cc(center.x - r * 0.14f, center.y - r * 0.14f);
        const float cr = r * 0.58f;
        dl->AddCircle(cc, cr, cu, 24, th * 0.85f);
        dl->AddLine(ImVec2(cc.x + cr * 0.72f, cc.y + cr * 0.72f),
                    ImVec2(center.x + r * 0.78f, center.y + r * 0.78f), cu, th * 0.95f);
        break;
    }
    case VecIcon::Spinner: {
        dl->AddCircle(center, r, u32(with_alpha(col, 0.18f)), 32, th);
        const float a0 = now_sec * 5.2f;
        const float a1 = a0 + 4.05f;
        dl->PathClear();
        dl->PathArcTo(center, r, a0, a1, 28);
        dl->PathStroke(cu, ImDrawFlags_None, th);
        /* Bright leading dot */
        const ImVec2 tip(center.x + std::cos(a1) * r, center.y + std::sin(a1) * r);
        dl->AddCircleFilled(tip, th * 0.62f, cu, 12);
        break;
    }
    case VecIcon::Gamepad: {
        const ImVec2 b0(center.x - r * 0.95f, center.y - r * 0.55f);
        const ImVec2 b1(center.x + r * 0.95f, center.y + r * 0.55f);
        dl->AddRectFilled(b0, b1, u32(with_alpha(col, 0.12f)), r * 0.45f);
        dl->AddRect(b0, b1, u32(with_alpha(col, 0.65f)), r * 0.45f, 0, th * 0.8f);
        /* D-pad */
        const float dx = center.x - r * 0.42f;
        dl->AddLine(ImVec2(dx - r * 0.22f, center.y), ImVec2(dx + r * 0.22f, center.y), cu, th * 0.8f);
        dl->AddLine(ImVec2(dx, center.y - r * 0.22f), ImVec2(dx, center.y + r * 0.22f), cu, th * 0.8f);
        /* Action buttons */
        dl->AddCircleFilled(ImVec2(center.x + r * 0.34f, center.y + r * 0.12f), r * 0.11f, cu, 12);
        dl->AddCircleFilled(ImVec2(center.x + r * 0.58f, center.y - r * 0.12f), r * 0.11f, cu, 12);
        break;
    }
    case VecIcon::Sparkle: {
        ImVec2 pts[4] = {
            ImVec2(center.x, center.y - r),
            ImVec2(center.x + r * 0.32f, center.y - r * 0.32f),
            ImVec2(center.x + r, center.y),
            ImVec2(center.x + r * 0.32f, center.y + r * 0.32f)
        };
        (void)pts;
        /* 4-point diamond star */
        ImVec2 star[8] = {
            ImVec2(center.x,             center.y - r),
            ImVec2(center.x + r * 0.28f, center.y - r * 0.28f),
            ImVec2(center.x + r,         center.y),
            ImVec2(center.x + r * 0.28f, center.y + r * 0.28f),
            ImVec2(center.x,             center.y + r),
            ImVec2(center.x - r * 0.28f, center.y + r * 0.28f),
            ImVec2(center.x - r,         center.y),
            ImVec2(center.x - r * 0.28f, center.y - r * 0.28f)
        };
        dl->AddConvexPolyFilled(star, 8, u32(with_alpha(col, 0.22f)));
        dl->AddPolyline(star, 8, cu, ImDrawFlags_Closed, th * 0.7f);
        break;
    }
    case VecIcon::Terminal: {
        const ImVec2 b0(center.x - r * 0.92f, center.y - r * 0.68f);
        const ImVec2 b1(center.x + r * 0.92f, center.y + r * 0.68f);
        dl->AddRectFilled(b0, b1, u32(with_alpha(col, 0.12f)), r * 0.22f);
        dl->AddRect(b0, b1, u32(with_alpha(col, 0.72f)), r * 0.22f, 0, th * 0.8f);
        /* Top chrome bar divider */
        const float top_y = b0.y + r * 0.34f;
        dl->AddLine(ImVec2(b0.x + 2.0f, top_y), ImVec2(b1.x - 2.0f, top_y),
                    u32(with_alpha(col, 0.35f)), 1.0f);
        /* Prompt chevron '>' + cursor '_' */
        const float py = top_y + (b1.y - top_y) * 0.52f;
        ImVec2 chev[3] = {
            ImVec2(center.x - r * 0.52f, py - r * 0.22f),
            ImVec2(center.x - r * 0.22f, py),
            ImVec2(center.x - r * 0.52f, py + r * 0.22f)
        };
        dl->AddPolyline(chev, 3, cu, ImDrawFlags_None, th * 0.85f);
        dl->AddLine(ImVec2(center.x - r * 0.04f, py + r * 0.20f),
                    ImVec2(center.x + r * 0.44f, py + r * 0.20f), cu, th * 0.85f);
        break;
    }
    case VecIcon::None:
        break;
    }
}

static float responsive_font_size(const AskConfig &cfg, float base_font_size, int cur_w, int cur_h)
{
    if (cfg.font_size > 0.0f) return base_font_size;
    if (cur_w <= 0 || cur_h <= 0) return base_font_size;
    float target = std::min((float)cur_w / 34.0f, (float)cur_h / 18.0f);
    const char *ch_env = std::getenv("SDL_KITTY_ASK_CELL_H");
    if (ch_env && ch_env[0]) {
        const float cell_h = (float)std::atof(ch_env);
        if (cell_h >= 14.0f && cell_h <= 120.0f) {
            /* Match native terminal glyph size (~1.15x physical cell_h, since
             * proportional Geist cap-height is ~70% of em while mono cell_h is ~1.3x em),
             * gently bounded so narrow/short splits never clip. */
            const float cell_target = cell_h * 1.15f;
            target = std::min(cell_target, std::min((float)cur_w / 22.0f, (float)cur_h / 7.5f));
        }
    }
    return clampf(target, 22.0f, 56.0f);
}

static void draw_chamfer_poly(ImDrawList *dl, ImVec2 p0, ImVec2 p1, float ch,
                              ImU32 fill_col, ImU32 stroke_col, float stroke_w = 1.2f)
{
    ch = clampf(ch, 0.0f, std::min(p1.x - p0.x, p1.y - p0.y) * 0.45f);
    ImVec2 pts[8] = {
        ImVec2(p0.x + ch, p0.y),
        ImVec2(p1.x - ch, p0.y),
        ImVec2(p1.x,      p0.y + ch),
        ImVec2(p1.x,      p1.y - ch),
        ImVec2(p1.x - ch, p1.y),
        ImVec2(p0.x + ch, p1.y),
        ImVec2(p0.x,      p1.y - ch),
        ImVec2(p0.x,      p0.y + ch)
    };
    if ((fill_col >> 24) > 0) {
        dl->AddConvexPolyFilled(pts, 8, fill_col);
    }
    if ((stroke_col >> 24) > 0 && stroke_w > 0.0f) {
        dl->AddPolyline(pts, 8, stroke_col, ImDrawFlags_Closed, stroke_w);
    }
}

static void draw_bevel_3d(ImDrawList *dl, ImVec2 p0, ImVec2 p1, bool raised, bool is_light, float t = 2.0f)
{
    const ImU32 hi = is_light ? IM_COL32(255, 255, 255, 235) : IM_COL32(255, 255, 255, 72);
    const ImU32 lo = is_light ? IM_COL32(72, 80, 96, 215)    : IM_COL32(0, 0, 0, 195);
    const ImU32 tl = raised ? hi : lo;
    const ImU32 br = raised ? lo : hi;
    /* Top & Left */
    dl->AddRectFilled(ImVec2(p0.x, p0.y), ImVec2(p1.x, p0.y + t), tl);
    dl->AddRectFilled(ImVec2(p0.x, p0.y), ImVec2(p0.x + t, p1.y), tl);
    /* Bottom & Right */
    dl->AddRectFilled(ImVec2(p0.x, p1.y - t), ImVec2(p1.x, p1.y), br);
    dl->AddRectFilled(ImVec2(p1.x - t, p0.y), ImVec2(p1.x, p1.y), br);
}

static void draw_neon_brackets(ImDrawList *dl, ImVec2 p0, ImVec2 p1, float len, ImVec4 col)
{
    const ImU32 glow = u32(with_alpha(col, 0.25f));
    const ImU32 core = u32(with_alpha(col, 0.96f));
    const float w[2] = { 4.2f, 1.8f };
    const ImU32 c[2] = { glow, core };
    for (int pass = 0; pass < 2; ++pass) {
        ImVec2 tl[3] = { ImVec2(p0.x, p0.y + len), p0, ImVec2(p0.x + len, p0.y) };
        ImVec2 tr[3] = { ImVec2(p1.x - len, p0.y), ImVec2(p1.x, p0.y), ImVec2(p1.x, p0.y + len) };
        ImVec2 bl[3] = { ImVec2(p0.x, p1.y - len), ImVec2(p0.x, p1.y), ImVec2(p0.x + len, p1.y) };
        ImVec2 br[3] = { ImVec2(p1.x - len, p1.y), p1, ImVec2(p1.x, p1.y - len) };
        dl->AddPolyline(tl, 3, c[pass], ImDrawFlags_None, w[pass]);
        dl->AddPolyline(tr, 3, c[pass], ImDrawFlags_None, w[pass]);
        dl->AddPolyline(bl, 3, c[pass], ImDrawFlags_None, w[pass]);
        dl->AddPolyline(br, 3, c[pass], ImDrawFlags_None, w[pass]);
    }
}

/* Fast crisp ordered-stipple pattern for 1-bit E-Ink and Atari ST GEM */
static void draw_stipple_rect(ImDrawList *dl, ImVec2 p0, ImVec2 p1, ImU32 col, float step = 6.0f, float dot = 2.0f)
{
    if (p1.x <= p0.x || p1.y <= p0.y || step < 2.0f) return;
    dl->PushClipRect(p0, p1, true);
    int row = 0;
    for (float y = p0.y; y < p1.y; y += step, ++row) {
        const float x_off = (row & 1) ? (step * 0.5f) : 0.0f;
        for (float x = p0.x + x_off; x < p1.x; x += step) {
            dl->AddRectFilled(ImVec2(x, y), ImVec2(x + dot, y + dot), col);
        }
    }
    dl->PopClipRect();
}

/* Classic Win95 dotted focus rectangle */
static void draw_dotted_rect(ImDrawList *dl, ImVec2 p0, ImVec2 p1, ImU32 col, float step = 4.0f)
{
    for (float x = p0.x; x < p1.x; x += step) {
        dl->AddRectFilled(ImVec2(x, p0.y), ImVec2(std::min(x + 1.8f, p1.x), p0.y + 1.2f), col);
        dl->AddRectFilled(ImVec2(x, p1.y - 1.2f), ImVec2(std::min(x + 1.8f, p1.x), p1.y), col);
    }
    for (float y = p0.y; y < p1.y; y += step) {
        dl->AddRectFilled(ImVec2(p0.x, y), ImVec2(p0.x + 1.2f, std::min(y + 1.8f, p1.y)), col);
        dl->AddRectFilled(ImVec2(p1.x - 1.2f, y), ImVec2(p1.x, std::min(y + 1.8f, p1.y)), col);
    }
}

/* Hyprland / Omarchy multi-color perimeter gradient border */
static void draw_gradient_border(ImDrawList *dl, ImVec2 p0, ImVec2 p1,
                                 ImVec4 col_a, ImVec4 col_b, float thickness = 2.2f)
{
    const ImVec4 mid = lerp_col(col_a, col_b, 0.5f);
    const ImU32 ca = u32(col_a);
    const ImU32 cb = u32(col_b);
    const ImU32 cm = u32(mid);
    /* Top edge: col_a -> mid */
    dl->AddRectFilledMultiColor(p0, ImVec2(p1.x, p0.y + thickness), ca, cm, cm, ca);
    /* Right edge: mid -> col_b */
    dl->AddRectFilledMultiColor(ImVec2(p1.x - thickness, p0.y), p1, cm, cm, cb, cb);
    /* Bottom edge: mid -> col_b */
    dl->AddRectFilledMultiColor(ImVec2(p0.x, p1.y - thickness), p1, cm, cb, cb, cm);
    /* Left edge: col_a -> mid */
    dl->AddRectFilledMultiColor(p0, ImVec2(p0.x + thickness, p1.y), ca, ca, cm, cm);
}

/* Classic OSF Motif / Solaris CDE 3D beveled diamond indicator */
static void draw_bevel_diamond(ImDrawList *dl, ImVec2 c, float r, bool depressed, bool is_light, ImU32 fill_col)
{
    ImVec2 pts[4] = {
        ImVec2(c.x, c.y - r),
        ImVec2(c.x + r, c.y),
        ImVec2(c.x, c.y + r),
        ImVec2(c.x - r, c.y)
    };
    dl->AddConvexPolyFilled(pts, 4, fill_col);
    const ImU32 hi = is_light ? IM_COL32(255, 255, 255, 235) : IM_COL32(255, 255, 255, 95);
    const ImU32 lo = is_light ? IM_COL32(55, 62, 74, 225)    : IM_COL32(0, 0, 0, 220);
    const ImU32 tl = depressed ? lo : hi;
    const ImU32 br = depressed ? hi : lo;
    dl->AddLine(pts[3], pts[0], tl, 1.8f);
    dl->AddLine(pts[0], pts[1], tl, 1.8f);
    dl->AddLine(pts[1], pts[2], br, 1.8f);
    dl->AddLine(pts[2], pts[3], br, 1.8f);
}

/* Style-aware radio button & checkbox indicator */
static void draw_styled_radio_indicator(ImDrawList *dl, ImVec2 ind_c, float ind_r,
                                        const AskTheme &theme, bool is_sel, bool is_foc, bool multi)
{
    if (g_ui_style == UiStyle::Motif && !multi) {
        /* Signature Solaris CDE / Motif 3D beveled diamond radio button */
        const ImU32 fill = is_sel ? u32(theme.accent)
                                  : u32(theme.is_light ? rgb_hex(0xB8C0C8) : rgb_hex(0x202730));
        draw_bevel_diamond(dl, ind_c, ind_r * 1.05f, is_sel, theme.is_light, fill);
        return;
    }
    if (g_ui_style == UiStyle::Lcars) {
        /* Horizontal LCARS pill capsule indicator */
        const ImVec2 p0(ind_c.x - ind_r * 1.25f, ind_c.y - ind_r * 0.62f);
        const ImVec2 p1(ind_c.x + ind_r * 1.25f, ind_c.y + ind_r * 0.62f);
        const float r = (p1.y - p0.y) * 0.5f;
        const ImVec4 col = is_sel ? rgb_hex(0xFF9900) : (is_foc ? theme.accent2 : with_alpha(theme.border, 0.85f));
        dl->AddRectFilled(p0, p1, u32(col), r);
        return;
    }
    if (g_ui_style == UiStyle::Teenage) {
        /* Recessed OP-1 / Braun hardware LED dot */
        const float r = ind_r * 0.78f;
        dl->AddCircleFilled(ind_c, r + 2.0f, u32(theme.is_light ? rgb_hex(0xC9C7C0) : rgb_hex(0x111215)), 20);
        if (is_sel) {
            const ImVec4 led = rgb_hex(0xFF5500);
            dl->AddCircleFilled(ind_c, r * 1.35f, u32(with_alpha(led, 0.28f)), 20);
            dl->AddCircleFilled(ind_c, r * 0.82f, u32(led), 20);
            dl->AddCircleFilled(ImVec2(ind_c.x - r * 0.22f, ind_c.y - r * 0.22f), r * 0.26f,
                                IM_COL32(255, 255, 255, 190), 12);
        } else {
            dl->AddCircleFilled(ind_c, r * 0.72f, u32(theme.is_light ? rgb_hex(0x9E9C96) : rgb_hex(0x2D3038)), 20);
        }
        return;
    }
    if (g_ui_style == UiStyle::Brutal) {
        /* Thick solid ink Neo-Brutalist indicator */
        const ImU32 ink = IM_COL32(0, 0, 0, 255);
        const ImVec2 b0(ind_c.x - ind_r, ind_c.y - ind_r);
        const ImVec2 b1(ind_c.x + ind_r, ind_c.y + ind_r);
        dl->AddRectFilled(ImVec2(b0.x + 2.0f, b0.y + 2.0f), ImVec2(b1.x + 2.0f, b1.y + 2.0f), ink, 0.0f);
        dl->AddRectFilled(b0, b1, u32(is_sel ? theme.accent : (theme.is_light ? rgb_hex(0xFFFFFF) : theme.surface)), 0.0f);
        dl->AddRect(b0, b1, ink, 0.0f, 0, 2.2f);
        if (is_sel) {
            dl->AddRectFilled(ImVec2(ind_c.x - ind_r * 0.42f, ind_c.y - ind_r * 0.42f),
                              ImVec2(ind_c.x + ind_r * 0.42f, ind_c.y + ind_r * 0.42f), ink, 0.0f);
        }
        return;
    }
    if (g_ui_style == UiStyle::Eink || g_ui_style == UiStyle::Gem) {
        /* 1-bit crisp ink square/circle indicator */
        const ImU32 ink = theme.is_light ? IM_COL32(12, 12, 12, 255) : IM_COL32(236, 240, 246, 255);
        const ImVec2 b0(ind_c.x - ind_r, ind_c.y - ind_r);
        const ImVec2 b1(ind_c.x + ind_r, ind_c.y + ind_r);
        if (g_ui_style == UiStyle::Gem || multi) {
            dl->AddRect(b0, b1, ink, 0.0f, 0, 1.8f);
            if (is_sel) {
                dl->AddLine(ImVec2(b0.x + 2.5f, b0.y + 2.5f), ImVec2(b1.x - 2.5f, b1.y - 2.5f), ink, 2.0f);
                dl->AddLine(ImVec2(b1.x - 2.5f, b0.y + 2.5f), ImVec2(b0.x + 2.5f, b1.y - 2.5f), ink, 2.0f);
            }
        } else {
            dl->AddCircle(ind_c, ind_r, ink, 20, 2.0f);
            if (is_sel) dl->AddCircleFilled(ind_c, ind_r * 0.56f, ink, 16);
        }
        return;
    }
    if (g_ui_style == UiStyle::Blueprint || g_ui_style == UiStyle::Scope) {
        /* Engineering crosshair / oscilloscope reticle */
        const ImU32 col = u32(is_sel ? theme.accent2 : with_alpha(theme.border, 0.90f));
        dl->AddCircle(ind_c, ind_r, col, 20, is_sel ? 1.8f : 1.2f);
        dl->AddLine(ImVec2(ind_c.x - ind_r * 1.35f, ind_c.y), ImVec2(ind_c.x - ind_r * 0.45f, ind_c.y), col, 1.2f);
        dl->AddLine(ImVec2(ind_c.x + ind_r * 0.45f, ind_c.y), ImVec2(ind_c.x + ind_r * 1.35f, ind_c.y), col, 1.2f);
        dl->AddLine(ImVec2(ind_c.x, ind_c.y - ind_r * 1.35f), ImVec2(ind_c.x, ind_c.y - ind_r * 0.45f), col, 1.2f);
        dl->AddLine(ImVec2(ind_c.x, ind_c.y + ind_r * 0.45f), ImVec2(ind_c.x, ind_c.y + ind_r * 1.35f), col, 1.2f);
        if (is_sel) dl->AddCircleFilled(ind_c, ind_r * 0.42f, col, 14);
        return;
    }
    if (g_ui_style == UiStyle::Amiga || g_ui_style == UiStyle::Win95 ||
        g_ui_style == UiStyle::Sgi || g_ui_style == UiStyle::Beos) {
        const ImVec2 b0(ind_c.x - ind_r, ind_c.y - ind_r);
        const ImVec2 b1(ind_c.x + ind_r, ind_c.y + ind_r);
        if (multi || g_ui_style == UiStyle::Amiga) {
            dl->AddRectFilled(b0, b1, u32(theme.is_light ? rgb_hex(0xDFE4EC) : theme.well_bg), 0.0f);
            draw_bevel_3d(dl, b0, b1, true, theme.is_light, 1.6f);
            dl->AddRect(b0, b1, u32(theme.is_light ? rgb_hex(0x2B3340) : rgb_hex(0x000000)), 0.0f, 0, 1.1f);
            if (is_sel) {
                ImVec2 ck[3] = {
                    ImVec2(ind_c.x - ind_r * 0.48f, ind_c.y + ind_r * 0.02f),
                    ImVec2(ind_c.x - ind_r * 0.08f, ind_c.y + ind_r * 0.44f),
                    ImVec2(ind_c.x + ind_r * 0.54f, ind_c.y - ind_r * 0.40f)
                };
                dl->AddPolyline(ck, 3, u32(theme.accent), ImDrawFlags_None, 2.4f);
            }
        } else {
            dl->AddCircleFilled(ind_c, ind_r, u32(theme.is_light ? rgb_hex(0xFFFFFF) : theme.well_bg), 20);
            dl->AddCircle(ind_c, ind_r, u32(theme.is_light ? rgb_hex(0x4A5568) : theme.border), 20, 1.8f);
            if (is_sel) dl->AddCircleFilled(ind_c, ind_r * 0.50f, u32(theme.accent), 16);
        }
        return;
    }
    if (g_ui_style == UiStyle::Tufte) {
        if (is_sel) {
            ImVec2 d[4] = {
                ImVec2(ind_c.x, ind_c.y - ind_r * 0.65f), ImVec2(ind_c.x + ind_r * 0.65f, ind_c.y),
                ImVec2(ind_c.x, ind_c.y + ind_r * 0.65f), ImVec2(ind_c.x - ind_r * 0.65f, ind_c.y)
            };
            dl->AddConvexPolyFilled(d, 4, u32(theme.accent));
        } else {
            dl->AddCircle(ind_c, ind_r * 0.45f, u32(with_alpha(theme.border, 0.85f)), 16, 1.2f);
        }
        return;
    }
    if (g_ui_style == UiStyle::Omarchy) {
        /* Sharp 0px Omarchy/Walker square indicator with crimson-rose -> violet-purple fill */
        const ImVec4 om_c1 = theme.is_light ? rgb_hex(0xD20F39) : rgb_hex(0xF7768E);
        const ImVec4 om_c2 = theme.is_light ? rgb_hex(0x8839EF) : rgb_hex(0xBB9AF7);
        const ImVec2 b0(ind_c.x - ind_r * 0.78f, ind_c.y - ind_r * 0.78f);
        const ImVec2 b1(ind_c.x + ind_r * 0.78f, ind_c.y + ind_r * 0.78f);
        if (is_sel) {
            dl->AddRectFilledMultiColor(b0, b1, u32(om_c1), u32(om_c2), u32(om_c2), u32(om_c1));
            dl->AddRectFilled(ImVec2(ind_c.x - ind_r * 0.28f, ind_c.y - ind_r * 0.28f),
                              ImVec2(ind_c.x + ind_r * 0.28f, ind_c.y + ind_r * 0.28f),
                              u32(theme.is_light ? rgb_hex(0xFFFFFF) : rgb_hex(0x1A1B26)), 0.0f);
        } else {
            dl->AddRect(b0, b1, u32(theme.is_light ? rgb_hex(0xA69BB8) : rgb_hex(0x4A3E68)), 0.0f, 0, 1.5f);
        }
        return;
    }

    /* Default (Mica / Aqua / Platinum / Cube / Minimal / Neon) */
    if (multi) {
        const ImVec2 b0(ind_c.x - ind_r, ind_c.y - ind_r);
        const ImVec2 b1(ind_c.x + ind_r, ind_c.y + ind_r);
        if (is_sel) {
            dl->AddRectFilled(b0, b1, u32(theme.accent), 5.0f);
            ImVec2 ck[3] = {
                ImVec2(ind_c.x - ind_r * 0.48f, ind_c.y + ind_r * 0.04f),
                ImVec2(ind_c.x - ind_r * 0.10f, ind_c.y + ind_r * 0.42f),
                ImVec2(ind_c.x + ind_r * 0.52f, ind_c.y - ind_r * 0.36f)
            };
            dl->AddPolyline(ck, 3, u32(theme.accent_text), ImDrawFlags_None, 2.3f);
        } else {
            dl->AddRectFilled(b0, b1, u32(theme.well_bg), 5.0f);
            dl->AddRect(b0, b1, u32(is_foc ? theme.accent : theme.border), 5.0f, 0, 1.5f);
        }
    } else {
        if (is_sel) {
            dl->AddCircleFilled(ind_c, ind_r * 1.18f, u32(with_alpha(theme.accent, 0.22f)), 24);
            dl->AddCircle(ind_c, ind_r, u32(theme.accent), 24, 2.0f);
            dl->AddCircleFilled(ind_c, ind_r * 0.52f, u32(theme.accent), 20);
        } else {
            dl->AddCircle(ind_c, ind_r, u32(theme.border), 24, 1.6f);
        }
    }
}

static void draw_styled_well(ImDrawList *dl, ImVec2 p0, ImVec2 p1,
                             const AskTheme &theme, bool focused = false)
{
    switch (g_ui_style) {
    case UiStyle::Platinum:
    case UiStyle::Beos:
    case UiStyle::Sgi:
    case UiStyle::Motif:
    case UiStyle::Amiga:
    case UiStyle::Win95:
        dl->AddRectFilled(p0, p1, u32(theme.is_light ? rgb_hex(0xFFFFFF) : theme.well_bg), 0.0f);
        draw_bevel_3d(dl, p0, p1, false, theme.is_light, 2.0f);
        dl->AddRect(ImVec2(p0.x + 2.0f, p0.y + 2.0f), ImVec2(p1.x - 2.0f, p1.y - 2.0f),
                    u32(focused ? theme.accent : (theme.is_light ? rgb_hex(0x4A5568) : rgb_hex(0x0A0D12))),
                    0.0f, 0, focused ? 1.6f : 1.0f);
        break;
    case UiStyle::Cube: {
        const ImVec4 face = theme.is_light ? rgb_hex(0xEFEFEF) : rgb_hex(0x16181D);
        dl->AddRectFilled(p0, p1, u32(face), 0.0f);
        dl->AddRectFilled(p0, ImVec2(p1.x, p0.y + 2.0f), IM_COL32(0, 0, 0, 210));
        dl->AddRectFilled(p0, ImVec2(p0.x + 2.0f, p1.y), IM_COL32(0, 0, 0, 210));
        dl->AddRectFilled(ImVec2(p0.x, p1.y - 2.0f), p1,
                          theme.is_light ? IM_COL32(255, 255, 255, 240) : IM_COL32(160, 168, 180, 95));
        dl->AddRectFilled(ImVec2(p1.x - 2.0f, p0.y), p1,
                          theme.is_light ? IM_COL32(255, 255, 255, 240) : IM_COL32(160, 168, 180, 95));
        if (focused) {
            dl->AddRect(ImVec2(p0.x + 2.0f, p0.y + 2.0f), ImVec2(p1.x - 2.0f, p1.y - 2.0f),
                        u32(theme.accent), 0.0f, 0, 1.5f);
        }
        break;
    }
    case UiStyle::Neon: {
        const ImVec4 edge = focused ? theme.accent2 : with_alpha(theme.accent, theme.is_light ? 0.72f : 0.55f);
        const ImVec4 well_fill = theme.is_light ? with_alpha(rgb_hex(0xF5FAFF), 0.96f)
                                                : with_alpha(rgb_hex(0x040712), 0.92f);
        draw_chamfer_poly(dl, p0, p1, 10.0f, u32(well_fill),
                          u32(with_alpha(edge, 0.22f)), 4.0f);
        draw_chamfer_poly(dl, p0, p1, 10.0f, 0, u32(edge), focused ? 1.6f : 1.1f);
        break;
    }
    case UiStyle::Brutal:
        dl->AddRectFilled(ImVec2(p0.x + 4.0f, p0.y + 4.0f), ImVec2(p1.x + 4.0f, p1.y + 4.0f),
                          IM_COL32(0, 0, 0, 235), 0.0f);
        dl->AddRectFilled(p0, p1, u32(theme.is_light ? rgb_hex(0xFFFFFF) : theme.well_bg), 0.0f);
        dl->AddRect(p0, p1, IM_COL32(0, 0, 0, 255), 0.0f, 0, 2.5f);
        break;
    case UiStyle::Teenage:
        dl->AddRectFilled(p0, p1, u32(theme.is_light ? rgb_hex(0xEAE9E4) : rgb_hex(0x16171B)), 4.0f);
        dl->AddRect(p0, p1, u32(focused ? rgb_hex(0xFF5500)
                                        : (theme.is_light ? rgb_hex(0xBDBBB4) : rgb_hex(0x343740))),
                    4.0f, 0, focused ? 1.6f : 1.0f);
        break;
    case UiStyle::Lcars:
        dl->AddRectFilled(p0, p1, u32(theme.is_light ? rgb_hex(0xECE9E0) : rgb_hex(0x0B0E17)), 10.0f);
        dl->AddRect(p0, p1, u32(with_alpha(focused ? rgb_hex(0xFF9900) : rgb_hex(0xCC99CC), 0.85f)),
                    10.0f, 0, 1.5f);
        break;
    case UiStyle::Eink:
    case UiStyle::Gem: {
        const ImU32 ink = theme.is_light ? IM_COL32(12, 12, 12, 255) : IM_COL32(236, 240, 246, 255);
        dl->AddRectFilled(p0, p1, u32(theme.is_light ? rgb_hex(0xFFFFFF) : rgb_hex(0x101318)), 0.0f);
        dl->AddRect(p0, p1, ink, 0.0f, 0, g_ui_style == UiStyle::Eink ? 1.8f : 1.2f);
        break;
    }
    case UiStyle::Blueprint:
    case UiStyle::Scope: {
        const ImVec4 fill = (g_ui_style == UiStyle::Blueprint)
                                ? (theme.is_light ? with_alpha(rgb_hex(0xFAF7EE), 0.90f) : with_alpha(rgb_hex(0x0A274C), 0.90f))
                                : (theme.is_light ? with_alpha(rgb_hex(0xF3F7F2), 0.92f) : with_alpha(rgb_hex(0x05110B), 0.90f));
        const ImVec4 rim = (g_ui_style == UiStyle::Blueprint)
                               ? (theme.is_light ? rgb_hex(0x1D4E89) : with_alpha(rgb_hex(0x90CDF4), 0.72f))
                               : (theme.is_light ? rgb_hex(0x1E6B42) : with_alpha(rgb_hex(0x4ADE80), 0.72f));
        dl->AddRectFilled(p0, p1, u32(fill), 0.0f);
        dl->AddRect(p0, p1, u32(focused ? theme.accent2 : rim), 0.0f, 0, focused ? 1.6f : 1.1f);
        break;
    }
    case UiStyle::Omarchy: {
        const ImVec4 om_well = theme.is_light ? rgb_hex(0xEAE6F2) : rgb_hex(0x14131E);
        const ImVec4 om_rim  = focused ? (theme.is_light ? rgb_hex(0xD20F39) : rgb_hex(0xF7768E))
                                       : (theme.is_light ? rgb_hex(0xC6BDD6) : rgb_hex(0x332B4A));
        dl->AddRectFilled(p0, p1, u32(om_well), 0.0f);
        dl->AddRect(p0, p1, u32(om_rim), 0.0f, 0, focused ? 1.5f : 1.0f);
        break;
    }
    case UiStyle::Minimal:
    case UiStyle::Tufte:
        /* Editorial borderless well: subtle top/bottom hairline rules only */
        dl->AddLine(ImVec2(p0.x, p0.y), ImVec2(p1.x, p0.y),
                    u32(with_alpha(focused ? theme.accent : theme.border, 0.55f)), 1.0f);
        dl->AddLine(ImVec2(p0.x, p1.y), ImVec2(p1.x, p1.y),
                    u32(with_alpha(theme.border, 0.45f)), 1.0f);
        break;
    case UiStyle::Mica:
        dl->AddRectFilled(p0, p1, u32(with_alpha(theme.surface, theme.is_light ? 0.92f : 0.72f)), 6.0f);
        dl->AddRect(p0, p1, u32(with_alpha(theme.border, 0.78f)), 6.0f, 0, 1.0f);
        if (focused) {
            dl->AddRectFilled(ImVec2(p0.x + 2.0f, p1.y - 2.5f), ImVec2(p1.x - 2.0f, p1.y),
                              u32(theme.accent), 1.5f);
        }
        break;
    case UiStyle::Aqua:
    default:
        dl->AddRectFilled(p0, p1, u32(with_alpha(theme.well_bg, theme.is_light ? 0.64f : 0.56f)), 16.0f);
        dl->AddRect(p0, p1,
                    u32(focused ? with_alpha(theme.accent, 0.82f)
                                : (theme.is_light ? with_alpha(rgb_hex(0xFFFFFF), 0.75f)
                                                  : with_alpha(rgb_hex(0xFFFFFF), 0.16f))),
                    16.0f, 0, focused ? 1.5f : 1.1f);
        break;
    }
}

static void draw_styled_focus_row(ImDrawList *dl, ImVec2 p0, ImVec2 p1, const AskTheme &theme)
{
    const float h = p1.y - p0.y;
    switch (g_ui_style) {
    case UiStyle::Platinum:
        dl->AddRectFilled(p0, p1, u32(with_alpha(theme.accent, theme.is_light ? 0.28f : 0.38f)), 0.0f);
        dl->AddRect(p0, p1, u32(theme.accent), 0.0f, 0, 1.4f);
        break;
    case UiStyle::Cube: {
        const ImVec4 fill = theme.is_light ? rgb_hex(0xFFFFFF) : with_alpha(theme.accent, 0.30f);
        dl->AddRectFilled(p0, p1, u32(fill), 0.0f);
        dl->AddRect(p0, p1, u32(theme.is_light ? rgb_hex(0x000000) : rgb_hex(0xD8DDE6)), 0.0f, 0, 1.5f);
        dl->AddRectFilled(ImVec2(p0.x, p0.y), ImVec2(p0.x + 5.0f, p1.y),
                          u32(theme.is_light ? rgb_hex(0x000000) : theme.accent), 0.0f);
        break;
    }
    case UiStyle::Beos:
        /* Warm BeOS gold/accent flat selection bar with crisp 1px dark rim */
        dl->AddRectFilled(p0, p1, u32(with_alpha(rgb_hex(0xFFCC00), theme.is_light ? 0.34f : 0.22f)), 0.0f);
        dl->AddRectFilled(p0, ImVec2(p0.x + 5.0f, p1.y), u32(rgb_hex(0xFFCC00)), 0.0f);
        dl->AddRect(p0, p1, u32(theme.is_light ? rgb_hex(0x444444) : rgb_hex(0xFFCC00)), 0.0f, 0, 1.2f);
        break;
    case UiStyle::Teenage:
        /* Machined hardware selection bay + orange index pip */
        dl->AddRectFilled(p0, p1, u32(theme.is_light ? rgb_hex(0xFFFFFF) : rgb_hex(0x282B32)), 4.0f);
        dl->AddRect(p0, p1, u32(theme.is_light ? rgb_hex(0x202226) : rgb_hex(0x525663)), 4.0f, 0, 1.4f);
        dl->AddRectFilled(ImVec2(p0.x + 3.0f, p0.y + 6.0f), ImVec2(p0.x + 7.0f, p1.y - 6.0f),
                          u32(rgb_hex(0xFF5500)), 2.0f);
        break;
    case UiStyle::Brutal:
        /* Neo-Brutalist solid offset shadow + OPAQUE punchy highlight fill + bold 2.5px black ink border */
        dl->AddRectFilled(ImVec2(p0.x + 4.0f, p0.y + 4.0f), ImVec2(p1.x + 4.0f, p1.y + 4.0f),
                          IM_COL32(0, 0, 0, 255), 0.0f);
        dl->AddRectFilled(p0, p1,
                          u32(theme.is_light ? rgb_hex(0xFFE866)
                                             : lerp_col(theme.surface_active, theme.accent, 0.30f)),
                          0.0f);
        dl->AddRect(p0, p1, IM_COL32(0, 0, 0, 255), 0.0f, 0, 2.5f);
        break;
    case UiStyle::Lcars: {
        /* Pill-capped LCARS active bar with warm amber endcap block */
        const float r = std::min(14.0f, h * 0.45f);
        dl->AddRectFilled(p0, p1, u32(with_alpha(rgb_hex(0xFF9900), theme.is_light ? 0.24f : 0.22f)), r);
        dl->AddRectFilled(p0, ImVec2(p0.x + 12.0f, p1.y), u32(rgb_hex(0xFF9900)), r, ImDrawFlags_RoundCornersLeft);
        dl->AddRect(p0, p1, u32(rgb_hex(0xFF9900)), r, 0, 1.5f);
        break;
    }
    case UiStyle::Sgi:
    case UiStyle::Motif:
        /* Raised workstation 3D highlight band */
        dl->AddRectFilled(p0, p1, u32(with_alpha(theme.accent, theme.is_light ? 0.26f : 0.30f)), 0.0f);
        draw_bevel_3d(dl, p0, p1, true, theme.is_light, 1.8f);
        break;
    case UiStyle::Eink: {
        /* 1-bit crisp ink framed selection with stippled left rail */
        const ImU32 ink = theme.is_light ? IM_COL32(12, 12, 12, 255) : IM_COL32(236, 240, 246, 255);
        dl->AddRectFilled(ImVec2(p0.x + 3.0f, p0.y + 3.0f), ImVec2(p1.x + 3.0f, p1.y + 3.0f),
                          theme.is_light ? IM_COL32(12, 12, 12, 55) : IM_COL32(236, 240, 246, 45), 0.0f);
        dl->AddRectFilled(p0, p1, u32(theme.is_light ? rgb_hex(0xFFFFFF) : rgb_hex(0x161A22)), 0.0f);
        dl->AddRectFilled(p0, ImVec2(p0.x + 7.0f, p1.y), ink, 0.0f);
        dl->AddRect(p0, p1, ink, 0.0f, 0, 2.0f);
        break;
    }
    case UiStyle::Blueprint:
        /* Architectural drafted selection with diagonal subtle hatch + corner ticks */
        dl->AddRectFilled(p0, p1, u32(with_alpha(theme.accent2, theme.is_light ? 0.14f : 0.18f)), 0.0f);
        dl->AddRect(p0, p1, u32(theme.is_light ? rgb_hex(0x1D4E89) : rgb_hex(0x90CDF4)), 0.0f, 0, 1.4f);
        dl->AddLine(ImVec2(p0.x - 5.0f, p0.y), ImVec2(p0.x + 5.0f, p0.y), u32(theme.accent2), 1.4f);
        dl->AddLine(ImVec2(p0.x, p0.y - 5.0f), ImVec2(p0.x, p0.y + 5.0f), u32(theme.accent2), 1.4f);
        break;
    case UiStyle::Scope: {
        /* Phosphor oscilloscope double-trace vector box */
        const ImVec4 phos = theme.is_light ? rgb_hex(0x15803D) : rgb_hex(0x4ADE80);
        dl->AddRectFilled(p0, p1, u32(with_alpha(phos, theme.is_light ? 0.12f : 0.14f)), 0.0f);
        dl->AddRect(p0, p1, u32(with_alpha(phos, 0.28f)), 0.0f, 0, 4.5f);
        dl->AddRect(p0, p1, u32(phos), 0.0f, 0, 1.4f);
        break;
    }
    case UiStyle::Amiga:
        /* Classic Amiga Workbench solid accent band with 2px crisp bevel */
        dl->AddRectFilled(p0, p1, u32(with_alpha(theme.accent, theme.is_light ? 0.30f : 0.34f)), 0.0f);
        draw_bevel_3d(dl, p0, p1, true, theme.is_light, 2.0f);
        break;
    case UiStyle::Win95:
        /* Classic Windows 95 highlight band + signature dotted focus rectangle! */
        dl->AddRectFilled(p0, p1, u32(with_alpha(theme.accent, theme.is_light ? 0.28f : 0.35f)), 0.0f);
        draw_dotted_rect(dl, ImVec2(p0.x + 2.0f, p0.y + 2.0f), ImVec2(p1.x - 2.0f, p1.y - 2.0f),
                         theme.is_light ? IM_COL32(20, 20, 40, 210) : IM_COL32(240, 240, 120, 220), 4.0f);
        break;
    case UiStyle::Gem: {
        /* Atari ST GEM crisp 1px black framed highlight with thick left bar */
        const ImU32 ink = theme.is_light ? IM_COL32(0, 0, 0, 255) : IM_COL32(225, 245, 232, 255);
        dl->AddRectFilled(p0, p1, u32(with_alpha(theme.accent, theme.is_light ? 0.22f : 0.28f)), 0.0f);
        dl->AddRectFilled(p0, ImVec2(p0.x + 6.0f, p1.y), ink, 0.0f);
        dl->AddRect(p0, p1, ink, 0.0f, 0, 1.5f);
        break;
    }
    case UiStyle::Omarchy: {
        /* Authentic 0px sharp Walker launcher selection bar + crimson-rose -> purple left rail */
        const ImVec4 om_c1  = theme.is_light ? rgb_hex(0xD20F39) : rgb_hex(0xF7768E);
        const ImVec4 om_c2  = theme.is_light ? rgb_hex(0x8839EF) : rgb_hex(0xBB9AF7);
        const ImVec4 om_row = theme.is_light ? rgb_hex(0xF3E6EE) : rgb_hex(0x2A223A);
        dl->AddRectFilled(p0, p1, u32(om_row), 0.0f);
        dl->AddRectFilledMultiColor(p0, ImVec2(p0.x + 4.0f, p1.y),
                                    u32(om_c1), u32(om_c1), u32(om_c2), u32(om_c2));
        dl->AddRect(p0, p1, u32(with_alpha(om_c2, 0.78f)), 0.0f, 0, 1.2f);
        break;
    }
    case UiStyle::Neon: {
        draw_chamfer_poly(dl, p0, p1, 6.0f, u32(with_alpha(theme.accent2, 0.16f)),
                          u32(with_alpha(theme.accent2, 0.88f)), 1.4f);
        dl->AddLine(ImVec2(p0.x + 6.0f, p0.y), ImVec2(p1.x - 6.0f, p0.y),
                    u32(with_alpha(theme.accent2, 0.30f)), 3.6f);
        const float cy = (p0.y + p1.y) * 0.5f;
        const float cr = std::min(5.0f, h * 0.16f);
        ImVec2 chev[3] = {
            ImVec2(p0.x + 4.0f, cy - cr),
            ImVec2(p0.x + 4.0f + cr * 1.15f, cy),
            ImVec2(p0.x + 4.0f, cy + cr)
        };
        dl->AddPolyline(chev, 3, u32(theme.accent2), ImDrawFlags_None, 2.0f);
        break;
    }
    case UiStyle::Minimal:
    case UiStyle::Tufte: {
        dl->AddRectFilled(p0, p1, u32(with_alpha(theme.accent, theme.is_light ? 0.08f : 0.11f)), 3.0f);
        dl->AddRectFilled(ImVec2(p0.x, p0.y + h * 0.22f), ImVec2(p0.x + 2.5f, p0.y + h * 0.78f),
                          u32(theme.accent), 0.0f);
        break;
    }
    case UiStyle::Mica:
        dl->AddRectFilled(p0, p1, u32(with_alpha(theme.surface_active, theme.is_light ? 0.90f : 0.86f)), 5.0f);
        dl->AddRectFilled(ImVec2(p0.x + 2.0f, p0.y + h * 0.24f),
                          ImVec2(p0.x + 5.5f, p0.y + h * 0.76f),
                          u32(theme.accent), 2.0f);
        break;
    case UiStyle::Aqua:
    default: {
        const float r = 14.0f;
        dl->AddRectFilled(p0, p1, u32(with_alpha(theme.surface_active, 0.76f)), r);
        dl->AddRectFilledMultiColor(
            ImVec2(p0.x + r * 0.5f, p0.y + 1.0f),
            ImVec2(p1.x - r * 0.5f, p0.y + h * 0.50f),
            IM_COL32(255, 255, 255, theme.is_light ? 110 : 32),
            IM_COL32(255, 255, 255, theme.is_light ? 110 : 32),
            IM_COL32(255, 255, 255, 0),
            IM_COL32(255, 255, 255, 0));
        dl->AddRect(p0, p1, u32(with_alpha(theme.accent2, 0.78f)), r, 0, 1.4f);
        break;
    }
    }
}

static void draw_styled_search_bar(ImDrawList *dl, ImVec2 p0, ImVec2 p1,
                                   const AskTheme &theme, bool active)
{
    const float h = p1.y - p0.y;
    if (style_is_beveled(g_ui_style)) {
        dl->AddRectFilled(p0, p1, u32(theme.is_light ? rgb_hex(0xFFFFFF) : theme.well_bg), 0.0f);
        draw_bevel_3d(dl, p0, p1, false, theme.is_light, 2.0f);
        if (active) {
            dl->AddRect(ImVec2(p0.x + 2.0f, p0.y + 2.0f), ImVec2(p1.x - 2.0f, p1.y - 2.0f),
                        u32(theme.accent), 0.0f, 0, 1.5f);
        }
        return;
    }
    switch (g_ui_style) {
    case UiStyle::Brutal:
        dl->AddRectFilled(ImVec2(p0.x + 3.0f, p0.y + 3.0f), ImVec2(p1.x + 3.0f, p1.y + 3.0f),
                          IM_COL32(0, 0, 0, 235), 0.0f);
        dl->AddRectFilled(p0, p1, u32(theme.is_light ? rgb_hex(0xFFFFFF) : theme.well_bg), 0.0f);
        dl->AddRect(p0, p1, IM_COL32(0, 0, 0, 255), 0.0f, 0, 2.4f);
        break;
    case UiStyle::Teenage:
        dl->AddRectFilled(p0, p1, u32(theme.is_light ? rgb_hex(0xFFFFFF) : rgb_hex(0x141519)), 4.0f);
        dl->AddRect(p0, p1, u32(active ? rgb_hex(0xFF5500) : theme.border), 4.0f, 0, active ? 1.8f : 1.0f);
        break;
    case UiStyle::Lcars:
        dl->AddRectFilled(p0, p1, u32(theme.well_bg), h * 0.5f);
        dl->AddRect(p0, p1, u32(active ? rgb_hex(0xFF9900) : rgb_hex(0xCC99CC)), h * 0.5f, 0, 1.8f);
        break;
    case UiStyle::Eink:
    case UiStyle::Gem: {
        const ImU32 ink = theme.is_light ? IM_COL32(12, 12, 12, 255) : IM_COL32(236, 240, 246, 255);
        dl->AddRectFilled(p0, p1, u32(theme.is_light ? rgb_hex(0xFFFFFF) : rgb_hex(0x101318)), 0.0f);
        dl->AddRect(p0, p1, ink, 0.0f, 0, active ? 2.2f : 1.4f);
        break;
    }
    case UiStyle::Blueprint:
    case UiStyle::Scope:
        dl->AddRectFilled(p0, p1, u32(with_alpha(theme.well_bg, 0.85f)), 0.0f);
        dl->AddRect(p0, p1, u32(active ? theme.accent2 : theme.border), 0.0f, 0, active ? 1.6f : 1.1f);
        break;
    case UiStyle::Omarchy: {
        const ImVec4 om_c1 = theme.is_light ? rgb_hex(0xD20F39) : rgb_hex(0xF7768E);
        const ImVec4 om_c2 = theme.is_light ? rgb_hex(0x8839EF) : rgb_hex(0xBB9AF7);
        dl->AddRectFilled(p0, p1, u32(theme.is_light ? rgb_hex(0xEAE6F2) : rgb_hex(0x14131E)), 0.0f);
        if (active) {
            draw_gradient_border(dl, p0, p1, om_c1, om_c2, 1.8f);
        } else {
            dl->AddRect(p0, p1, u32(theme.is_light ? rgb_hex(0xC6BDD6) : rgb_hex(0x332B4A)), 0.0f, 0, 1.0f);
        }
        break;
    }
    case UiStyle::Neon: {
        const ImVec4 fill = theme.is_light ? with_alpha(rgb_hex(0xF5FAFF), 0.95f)
                                           : with_alpha(rgb_hex(0x040814), 0.92f);
        const ImVec4 rim = active ? theme.accent2 : with_alpha(theme.accent, 0.70f);
        draw_chamfer_poly(dl, p0, p1, 7.0f, u32(fill), u32(with_alpha(rim, 0.25f)), 4.0f);
        draw_chamfer_poly(dl, p0, p1, 7.0f, 0, u32(rim), active ? 1.6f : 1.1f);
        break;
    }
    case UiStyle::Minimal:
    case UiStyle::Tufte:
        dl->AddLine(ImVec2(p0.x, p1.y), ImVec2(p1.x, p1.y),
                    u32(active ? theme.accent : with_alpha(theme.border, 0.70f)), active ? 1.8f : 1.0f);
        break;
    case UiStyle::Mica:
        dl->AddRectFilled(p0, p1, u32(theme.well_bg), 5.0f);
        dl->AddRect(p0, p1, u32(theme.border), 5.0f, 0, 1.0f);
        dl->AddRectFilled(ImVec2(p0.x + 2.0f, p1.y - (active ? 2.5f : 1.5f)),
                          ImVec2(p1.x - 2.0f, p1.y),
                          u32(active ? theme.accent : with_alpha(theme.text_muted, 0.55f)), 1.0f);
        break;
    case UiStyle::Aqua:
    default:
        dl->AddRectFilled(p0, p1, u32(with_alpha(theme.well_bg, 0.65f)), h * 0.5f);
        dl->AddRect(p0, p1, u32(active ? with_alpha(theme.accent2, 0.85f) : with_alpha(rgb_hex(0xFFFFFF), 0.25f)),
                    h * 0.5f, 0, active ? 1.6f : 1.1f);
        break;
    }
}

static void draw_liquid_bar(ImDrawList *dl, ImVec2 p0, ImVec2 p1, float frac,
                            ImVec4 col_l, ImVec4 col_r, const AskTheme &theme,
                            float now_sec, bool active, bool draw_track = true);

static void draw_styled_button(ImDrawList *dl, ImVec2 p0, ImVec2 p1,
                               const AskTheme &theme, bool primary, bool hovered,
                               float now_sec = 0.0f)
{
    if (primary) {
        draw_liquid_bar(dl, p0, p1, 1.0f,
                        hovered ? lerp_col(theme.accent, rgb_hex(0xFFFFFF), 0.12f) : theme.accent,
                        theme.accent2, theme, now_sec, false, false);
        return;
    }
    const ImVec4 bg = hovered ? theme.surface_hover : theme.surface;
    const ImVec4 bd = hovered ? with_alpha(theme.accent, 0.72f) : theme.border;
    switch (g_ui_style) {
    case UiStyle::Platinum:
        dl->AddRectFilled(p0, p1, u32(theme.is_light ? rgb_hex(0xE8EBF0) : bg), 4.0f);
        dl->AddLine(ImVec2(p0.x + 2.0f, p0.y + 1.5f), ImVec2(p1.x - 2.0f, p0.y + 1.5f),
                    IM_COL32(255, 255, 255, theme.is_light ? 235 : 75), 1.5f);
        dl->AddLine(ImVec2(p0.x + 2.0f, p1.y - 1.5f), ImVec2(p1.x - 2.0f, p1.y - 1.5f),
                    IM_COL32(0, 0, 0, theme.is_light ? 75 : 170), 1.5f);
        dl->AddRect(p0, p1, u32(theme.is_light ? rgb_hex(0x2D3748) : rgb_hex(0x000000)), 4.0f, 0, 1.2f);
        break;
    case UiStyle::Cube:
    case UiStyle::Beos:
    case UiStyle::Sgi:
    case UiStyle::Motif:
    case UiStyle::Amiga:
    case UiStyle::Win95:
        if (g_ui_style == UiStyle::Cube) {
            dl->AddRectFilled(ImVec2(p0.x + 2.0f, p0.y + 2.0f), ImVec2(p1.x + 2.0f, p1.y + 2.0f),
                              IM_COL32(0, 0, 0, 115), 0.0f);
        }
        dl->AddRectFilled(p0, p1, u32(theme.is_light ? rgb_hex(0xD4D6DA) : bg), 0.0f);
        draw_bevel_3d(dl, p0, p1, true, theme.is_light, 2.0f);
        dl->AddRect(p0, p1, IM_COL32(0, 0, 0, theme.is_light ? 195 : 230), 0.0f, 0, 1.0f);
        break;
    case UiStyle::Teenage:
        /* Tactile anodized hardware keycap */
        dl->AddRectFilled(ImVec2(p0.x, p0.y + 2.0f), ImVec2(p1.x, p1.y + 2.0f),
                          IM_COL32(0, 0, 0, theme.is_light ? 55 : 140), 5.0f);
        dl->AddRectFilled(p0, p1, u32(theme.is_light ? rgb_hex(0xF5F4F0) : rgb_hex(0x2A2D34)), 5.0f);
        dl->AddLine(ImVec2(p0.x + 4.0f, p0.y + 1.2f), ImVec2(p1.x - 4.0f, p0.y + 1.2f),
                    IM_COL32(255, 255, 255, theme.is_light ? 220 : 58), 1.2f);
        dl->AddRect(p0, p1, u32(theme.is_light ? rgb_hex(0x9E9C96) : rgb_hex(0x474B56)), 5.0f, 0, 1.1f);
        break;
    case UiStyle::Brutal: {
        const float off = hovered ? 1.5f : 0.0f;
        const ImVec2 bp0(p0.x + off, p0.y + off);
        const ImVec2 bp1(p1.x + off, p1.y + off);
        dl->AddRectFilled(ImVec2(p0.x + 4.0f, p0.y + 4.0f), ImVec2(p1.x + 4.0f, p1.y + 4.0f),
                          IM_COL32(0, 0, 0, 250), 0.0f);
        dl->AddRectFilled(bp0, bp1, u32(theme.is_light ? rgb_hex(0xFFFFFF) : bg), 0.0f);
        dl->AddRect(bp0, bp1, IM_COL32(0, 0, 0, 255), 0.0f, 0, 2.4f);
        break;
    }
    case UiStyle::Lcars: {
        const float r = (p1.y - p0.y) * 0.5f;
        dl->AddRectFilled(p0, p1, u32(hovered ? rgb_hex(0xCC99CC) : with_alpha(rgb_hex(0x9999CC), 0.32f)), r);
        dl->AddRect(p0, p1, u32(rgb_hex(0xCC99CC)), r, 0, 1.6f);
        break;
    }
    case UiStyle::Eink:
    case UiStyle::Gem: {
        const ImU32 ink = theme.is_light ? IM_COL32(12, 12, 12, 255) : IM_COL32(236, 240, 246, 255);
        dl->AddRectFilled(ImVec2(p0.x + 2.0f, p0.y + 2.0f), ImVec2(p1.x + 2.0f, p1.y + 2.0f),
                          theme.is_light ? IM_COL32(12, 12, 12, 65) : IM_COL32(236, 240, 246, 50), 0.0f);
        dl->AddRectFilled(p0, p1, u32(theme.is_light ? rgb_hex(0xFFFFFF) : rgb_hex(0x14171E)), 0.0f);
        dl->AddRect(p0, p1, ink, 0.0f, 0, g_ui_style == UiStyle::Eink ? 2.0f : 1.4f);
        break;
    }
    case UiStyle::Blueprint:
    case UiStyle::Scope: {
        const ImVec4 rim = (g_ui_style == UiStyle::Blueprint)
                               ? (theme.is_light ? rgb_hex(0x1D4E89) : rgb_hex(0x90CDF4))
                               : (theme.is_light ? rgb_hex(0x15803D) : rgb_hex(0x4ADE80));
        if (hovered) dl->AddRectFilled(p0, p1, u32(with_alpha(rim, 0.16f)), 0.0f);
        dl->AddRect(p0, p1, u32(rim), 0.0f, 0, 1.3f);
        break;
    }
    case UiStyle::Omarchy: {
        const ImVec4 om_c1 = theme.is_light ? rgb_hex(0xD20F39) : rgb_hex(0xF7768E);
        dl->AddRectFilled(p0, p1, u32(theme.is_light ? rgb_hex(0xE6E0EE) : rgb_hex(0x221E33)), 0.0f);
        dl->AddRect(p0, p1, u32(hovered ? om_c1 : (theme.is_light ? rgb_hex(0xB3A5C9) : rgb_hex(0x493D66))), 0.0f, 0, 1.2f);
        break;
    }
    case UiStyle::Neon: {
        const ImVec4 fill = theme.is_light ? with_alpha(rgb_hex(0xF5FAFF), 0.94f)
                                           : with_alpha(rgb_hex(0x060C1A), 0.90f);
        const ImVec4 rim = hovered ? theme.accent2 : with_alpha(theme.accent, 0.72f);
        draw_chamfer_poly(dl, p0, p1, 8.0f, u32(fill), u32(with_alpha(rim, 0.22f)), 4.0f);
        draw_chamfer_poly(dl, p0, p1, 8.0f, 0, u32(rim), 1.3f);
        break;
    }
    case UiStyle::Minimal:
    case UiStyle::Tufte:
        if (hovered) {
            dl->AddRectFilled(p0, p1, u32(with_alpha(theme.accent, 0.08f)), 4.0f);
        }
        dl->AddRect(p0, p1, u32(bd), 4.0f, 0, 1.0f);
        break;
    case UiStyle::Mica:
        dl->AddRectFilled(p0, p1, u32(bg), 5.0f);
        dl->AddRect(p0, p1, u32(bd), 5.0f, 0, 1.0f);
        dl->AddLine(ImVec2(p0.x + 3.0f, p1.y - 0.5f), ImVec2(p1.x - 3.0f, p1.y - 0.5f),
                    IM_COL32(0, 0, 0, theme.is_light ? 35 : 95), 1.2f);
        break;
    case UiStyle::Aqua:
    default: {
        const float r = (p1.y - p0.y) * 0.5f;
        dl->AddRectFilled(p0, p1, u32(with_alpha(bg, 0.72f)), r);
        dl->AddRect(p0, p1, u32(theme.is_light ? with_alpha(rgb_hex(0xFFFFFF), 0.85f)
                                               : with_alpha(rgb_hex(0xFFFFFF), 0.24f)), r, 0, 1.2f);
        break;
    }
    }
}

/* Returns horizontal x offset consumed by the style-appropriate header mark */
static float draw_styled_header_mark(ImDrawList *dl, float x, float y, float h, const AskTheme &theme)
{
    switch (g_ui_style) {
    case UiStyle::Neon: {
        const float cy = y + h * 0.50f;
        const float r = clampf(h * 0.28f, 4.0f, 8.0f);
        const float cx = x + r + 1.0f;
        ImVec2 d[4] = {
            ImVec2(cx, cy - r), ImVec2(cx + r, cy),
            ImVec2(cx, cy + r), ImVec2(cx - r, cy)
        };
        dl->AddConvexPolyFilled(d, 4, u32(with_alpha(theme.accent2, 0.30f)));
        dl->AddPolyline(d, 4, u32(theme.accent2), ImDrawFlags_Closed, 1.8f);
        return r * 2.0f + 10.0f;
    }
    case UiStyle::Teenage: {
        /* Signature OP-1 glowing orange hardware indicator LED */
        const float cy = y + h * 0.50f;
        const float r = clampf(h * 0.22f, 3.5f, 6.0f);
        const float cx = x + r + 1.0f;
        dl->AddCircleFilled(ImVec2(cx, cy), r * 1.45f, u32(with_alpha(rgb_hex(0xFF5500), 0.28f)), 18);
        dl->AddCircleFilled(ImVec2(cx, cy), r, u32(rgb_hex(0xFF5500)), 18);
        return r * 2.0f + 10.0f;
    }
    case UiStyle::Scope: {
        /* Glowing phosphor oscilloscope pulse pip */
        const float cy = y + h * 0.50f;
        const ImVec4 phos = theme.is_light ? rgb_hex(0x15803D) : rgb_hex(0x4ADE80);
        ImVec2 wave[5] = {
            ImVec2(x, cy), ImVec2(x + 4.0f, cy),
            ImVec2(x + 7.5f, cy - h * 0.30f), ImVec2(x + 11.5f, cy + h * 0.28f),
            ImVec2(x + 15.0f, cy)
        };
        dl->AddPolyline(wave, 5, u32(phos), ImDrawFlags_None, 2.0f);
        return 22.0f;
    }
    case UiStyle::Omarchy: {
        /* Crisp stylized Arch / Omarchy chevron mark in crimson-rose */
        const float cy = y + h * 0.52f;
        const float r = clampf(h * 0.30f, 5.0f, 8.5f);
        ImVec2 arch[3] = {
            ImVec2(x + r, cy - r),
            ImVec2(x + r * 2.0f, cy + r * 0.85f),
            ImVec2(x, cy + r * 0.85f)
        };
        const ImVec4 om_c1 = theme.is_light ? rgb_hex(0xD20F39) : rgb_hex(0xF7768E);
        dl->AddPolyline(arch, 3, u32(om_c1), ImDrawFlags_Closed, 1.9f);
        return r * 2.0f + 10.0f;
    }
    default:
        return 0.0f;
    }
}

static void compute_glass_card_bounds(ImVec2 wp, ImVec2 ws,
                                      ImVec2 &card_min, ImVec2 &card_max,
                                      float ideal_h = 0.0f)
{
    const float margin_x = style_is_editorial(g_ui_style)
                               ? clampf(ws.x * 0.028f, 12.0f, 28.0f)
                               : clampf(ws.x * 0.018f, 8.0f, 18.0f);
    const float margin_y = clampf(ws.y * 0.022f, 8.0f, 18.0f);
    const float avail_h = std::max(120.0f, ws.y - margin_y * 2.0f);
    float tb_h = 0.0f;
    if (g_ui_style == UiStyle::Mica)           tb_h = 28.0f;
    else if (g_ui_style == UiStyle::Aqua)      tb_h = 30.0f;
    else if (g_ui_style == UiStyle::Platinum)  tb_h = 26.0f;
    else if (g_ui_style == UiStyle::Cube)      tb_h = 26.0f;
    else if (g_ui_style == UiStyle::Beos)      tb_h = 26.0f;
    else if (g_ui_style == UiStyle::Teenage)   tb_h = 30.0f;
    else if (g_ui_style == UiStyle::Brutal)    tb_h = 30.0f;
    else if (g_ui_style == UiStyle::Lcars)     tb_h = 28.0f;
    else if (g_ui_style == UiStyle::Sgi)       tb_h = 28.0f;
    else if (g_ui_style == UiStyle::Eink)      tb_h = 26.0f;
    else if (g_ui_style == UiStyle::Motif)     tb_h = 28.0f;
    else if (g_ui_style == UiStyle::Blueprint) tb_h = 24.0f;
    else if (g_ui_style == UiStyle::Scope)     tb_h = 22.0f;
    else if (g_ui_style == UiStyle::Amiga)     tb_h = 26.0f;
    else if (g_ui_style == UiStyle::Win95)     tb_h = 26.0f;
    else if (g_ui_style == UiStyle::Gem)       tb_h = 26.0f;
    else if (g_ui_style == UiStyle::Omarchy)   tb_h = 34.0f;

    float card_h = avail_h;
    if (ideal_h > 0.0f && (ideal_h + tb_h) < avail_h) {
        card_h = std::max(std::min(avail_h, 220.0f), ideal_h + tb_h);
    }
    const float y0 = wp.y + (ws.y - card_h) * 0.5f;
    card_min = ImVec2(wp.x + margin_x, y0);
    card_max = ImVec2(wp.x + ws.x - margin_x, y0 + card_h);
    /* Styles with dedicated OS window titlebars reserve top chrome above inner client rect */
    if (tb_h > 0.0f && (card_max.y - card_min.y) > 200.0f) {
        card_min.y += tb_h;
    }
    /* Reserve dedicated structural chrome gutters (LCARS left spine, GEM right scrollbar,
       SGI/Motif thick sculpted frame, Tufte left marginalia) */
    if (g_ui_style == UiStyle::Lcars && (card_max.x - card_min.x) > 260.0f) {
        card_min.x += 26.0f;
    } else if (g_ui_style == UiStyle::Gem && (card_max.x - card_min.x) > 260.0f) {
        card_max.x -= 18.0f;
    } else if ((g_ui_style == UiStyle::Sgi || g_ui_style == UiStyle::Motif) &&
               (card_max.x - card_min.x) > 260.0f) {
        card_min.x += 6.0f;
        card_max.x -= 6.0f;
        card_max.y -= 6.0f;
    } else if (g_ui_style == UiStyle::Tufte && (card_max.x - card_min.x) > 260.0f) {
        card_min.x += 28.0f;
    }
}

/* Style-aware canvas + outer OS chrome renderer (20 live-switchable UI eras & design systems) */
static void draw_glass_frame(ImDrawList *dl, ImVec2 wp, ImVec2 ws,
                             const AskTheme &theme, ImVec2 &card_min, ImVec2 &card_max,
                             float ideal_h = 0.0f)
{
    compute_glass_card_bounds(wp, ws, card_min, card_max, ideal_h);

    if (g_ui_style == UiStyle::Beos) {
        /* BeOS R5 / Haiku: iconic partial-width floating golden folder-tab titlebar + crisp bevels */
        const ImVec4 desk = theme.is_light ? rgb_hex(0x336699) : rgb_hex(0x132234);
        dl->AddRectFilled(wp, ImVec2(wp.x + ws.x, wp.y + ws.y), u32(desk));
        const float tb_h = 26.0f;
        const ImVec2 tab_min(card_min.x, std::max(wp.y + 4.0f, card_min.y - tb_h));
        const float tab_w = clampf((card_max.x - card_min.x) * 0.44f, 160.0f, 340.0f);
        const ImVec2 tab_max(std::min(card_max.x, tab_min.x + tab_w), card_min.y);
        /* Crisp drop shadows behind tab and main frame */
        dl->AddRectFilled(ImVec2(tab_min.x + 4.0f, tab_min.y + 4.0f),
                          ImVec2(tab_max.x + 4.0f, tab_max.y + 2.0f), IM_COL32(0, 0, 0, 115), 0.0f);
        dl->AddRectFilled(ImVec2(card_min.x + 4.0f, card_min.y + 4.0f),
                          ImVec2(card_max.x + 4.0f, card_max.y + 4.0f), IM_COL32(0, 0, 0, 125), 0.0f);
        /* Main flat BeOS window face */
        const ImVec4 face = theme.is_light ? rgb_hex(0xDFDFDF) : rgb_hex(0x1E2128);
        dl->AddRectFilled(card_min, card_max, u32(face), 0.0f);
        draw_bevel_3d(dl, card_min, card_max, true, theme.is_light, 2.0f);
        dl->AddRect(card_min, card_max, IM_COL32(15, 18, 22, 240), 0.0f, 0, 1.3f);
        /* Signature golden BeOS yellow folder tab */
        const ImVec4 tab_top = theme.is_light ? rgb_hex(0xFFDD44) : rgb_hex(0xE8B923);
        const ImVec4 tab_bot = theme.is_light ? rgb_hex(0xF5BE00) : rgb_hex(0xC9980B);
        dl->AddRectFilledMultiColor(tab_min, tab_max, u32(tab_top), u32(tab_top), u32(tab_bot), u32(tab_bot));
        /* Tab highlight bevel (left, top, right — seamless into window border) */
        dl->AddLine(ImVec2(tab_min.x + 1.0f, tab_min.y + 1.5f), ImVec2(tab_max.x - 1.0f, tab_min.y + 1.5f),
                    IM_COL32(255, 252, 220, 210), 1.6f);
        dl->AddLine(ImVec2(tab_min.x + 1.5f, tab_min.y + 1.0f), ImVec2(tab_min.x + 1.5f, tab_max.y),
                    IM_COL32(255, 252, 220, 195), 1.6f);
        dl->AddLine(ImVec2(tab_max.x - 1.5f, tab_min.y + 1.0f), ImVec2(tab_max.x - 1.5f, tab_max.y),
                    IM_COL32(140, 100, 0, 210), 1.6f);
        /* Outline around tab */
        ImVec2 tab_rim[4] = { ImVec2(tab_min.x, tab_max.y), tab_min, ImVec2(tab_max.x, tab_min.y), tab_max };
        dl->AddPolyline(tab_rim, 4, IM_COL32(15, 18, 22, 240), ImDrawFlags_None, 1.3f);
        /* Close box (left) & nested Zoom box (right) inside yellow tab */
        const float g_sz = std::max(10.0f, (tab_max.y - tab_min.y) - 10.0f);
        const ImVec2 cb0(tab_min.x + 7.0f, tab_min.y + 5.0f);
        const ImVec2 cb1(cb0.x + g_sz, cb0.y + g_sz);
        dl->AddRectFilled(cb0, cb1, u32(tab_top), 0.0f);
        draw_bevel_3d(dl, cb0, cb1, true, true, 1.4f);
        dl->AddRect(cb0, cb1, IM_COL32(45, 35, 10, 225), 0.0f, 0, 1.0f);
        const ImVec2 zm0(tab_max.x - 7.0f - g_sz, tab_min.y + 5.0f);
        const ImVec2 zm1(zm0.x + g_sz, zm0.y + g_sz);
        dl->AddRectFilled(zm0, zm1, u32(tab_top), 0.0f);
        draw_bevel_3d(dl, zm0, zm1, true, true, 1.4f);
        dl->AddRect(zm0, zm1, IM_COL32(45, 35, 10, 225), 0.0f, 0, 1.0f);
        dl->AddRect(ImVec2(zm0.x + 2.0f, zm0.y + 2.0f), ImVec2(zm0.x + g_sz * 0.60f, zm0.y + g_sz * 0.60f),
                    IM_COL32(45, 35, 10, 215), 0.0f, 0, 1.0f);
        /* Subtle title accent bar inside tab */
        dl->AddRectFilled(ImVec2(cb1.x + 10.0f, (tab_min.y + tab_max.y) * 0.5f - 2.0f),
                          ImVec2(zm0.x - 10.0f, (tab_min.y + tab_max.y) * 0.5f + 2.0f),
                          IM_COL32(40, 32, 10, 68), 1.0f);
        return;
    }

    if (g_ui_style == UiStyle::Teenage) {
        /* Dieter Rams / Teenage Engineering OP-1: anodized hardware chassis + speaker dot grille + LED */
        const ImVec4 desk = theme.is_light ? rgb_hex(0xD3D1CB) : rgb_hex(0x111215);
        dl->AddRectFilled(wp, ImVec2(wp.x + ws.x, wp.y + ws.y), u32(desk));
        const ImVec2 win_min(card_min.x, std::max(wp.y + 4.0f, card_min.y - 30.0f));
        const ImVec2 win_max(card_max.x, card_max.y);
        const float r = 8.0f;
        /* Soft industrial bench shadow */
        dl->AddRectFilled(ImVec2(win_min.x, win_min.y + 4.0f), ImVec2(win_max.x, win_max.y + 7.0f),
                          IM_COL32(0, 0, 0, theme.is_light ? 45 : 140), r + 1.0f);
        const ImVec4 chassis = theme.is_light ? rgb_hex(0xEEEDE8) : rgb_hex(0x1D1F24);
        dl->AddRectFilled(win_min, win_max, u32(chassis), r);
        /* Machined metallic rim */
        dl->AddRect(win_min, win_max, u32(theme.is_light ? rgb_hex(0xA8A69E) : rgb_hex(0x3A3E48)), r, 0, 1.5f);
        dl->AddLine(ImVec2(win_min.x + r, win_min.y + 1.2f), ImVec2(win_max.x - r, win_min.y + 1.2f),
                    IM_COL32(255, 255, 255, theme.is_light ? 230 : 48), 1.2f);
        /* Header strip: orange LED pill + etched ruler ticks + Braun/OP-1 speaker dot grille */
        const float tb_y1 = card_min.y;
        const float cy = (win_min.y + tb_y1) * 0.5f;
        dl->AddLine(ImVec2(win_min.x + 12.0f, tb_y1), ImVec2(win_max.x - 12.0f, tb_y1),
                    u32(theme.is_light ? rgb_hex(0xC8C6BE) : rgb_hex(0x30333C)), 1.0f);
        /* Left glowing orange status LED + hardware pill */
        dl->AddCircleFilled(ImVec2(win_min.x + 20.0f, cy), 4.5f, u32(rgb_hex(0xFF5500)), 18);
        dl->AddCircleFilled(ImVec2(win_min.x + 20.0f, cy), 7.5f, u32(with_alpha(rgb_hex(0xFF5500), 0.24f)), 18);
        /* Subtle industrial index bars next to LED */
        const ImU32 tick_c = theme.is_light ? IM_COL32(120, 118, 112, 165) : IM_COL32(130, 136, 150, 145);
        for (int i = 0; i < 8; ++i) {
            const float tx = win_min.x + 38.0f + (float)i * 7.0f;
            const float th = (i % 4 == 0) ? 7.0f : 4.0f;
            dl->AddLine(ImVec2(tx, cy - th * 0.5f), ImVec2(tx, cy + th * 0.5f), tick_c, 1.2f);
        }
        /* Iconic right-side micro-drilled Braun/OP-1 speaker grille (8x3 dots) */
        const ImU32 hole_c = theme.is_light ? IM_COL32(60, 58, 55, 165) : IM_COL32(8, 9, 12, 235);
        for (int row = 0; row < 3; ++row) {
            for (int col = 0; col < 8; ++col) {
                const float gx = win_max.x - 18.0f - (float)col * 6.5f;
                const float gy = cy - 5.0f + (float)row * 5.0f;
                dl->AddCircleFilled(ImVec2(gx, gy), 1.45f, hole_c, 10);
            }
        }
        /* 4 subtle corner machined fastener dots */
        const ImU32 screw_c = theme.is_light ? IM_COL32(150, 148, 142, 160) : IM_COL32(72, 76, 86, 175);
        dl->AddCircle(ImVec2(win_min.x + 9.0f, win_max.y - 9.0f), 2.4f, screw_c, 10, 1.0f);
        dl->AddCircle(ImVec2(win_max.x - 9.0f, win_max.y - 9.0f), 2.4f, screw_c, 10, 1.0f);
        return;
    }

    if (g_ui_style == UiStyle::Brutal) {
        /* Neo-Brutalist Pop: dotted poster desk + massive 7px hard black shadow + 3px black ink borders */
        const ImVec4 desk = theme.is_light ? rgb_hex(0xF3EFE0) : rgb_hex(0x262C3F);
        dl->AddRectFilled(wp, ImVec2(wp.x + ws.x, wp.y + ws.y), u32(desk));
        draw_stipple_rect(dl, wp, ImVec2(wp.x + ws.x, wp.y + ws.y),
                          theme.is_light ? IM_COL32(0, 0, 0, 26) : IM_COL32(255, 255, 255, 24), 14.0f, 2.0f);
        const ImVec2 win_min(card_min.x, std::max(wp.y + 4.0f, card_min.y - 30.0f));
        const ImVec2 win_max(card_max.x, card_max.y);
        /* Massive solid black offset poster shadow */
        dl->AddRectFilled(ImVec2(win_min.x + 7.0f, win_min.y + 7.0f),
                          ImVec2(win_max.x + 7.0f, win_max.y + 7.0f), IM_COL32(0, 0, 0, 255), 0.0f);
        /* Crisp solid card face */
        const ImVec4 face = theme.is_light ? rgb_hex(0xFFFFFF) : rgb_hex(0x161925);
        dl->AddRectFilled(win_min, win_max, u32(face), 0.0f);
        /* Bold vivid accent header bar */
        const ImVec2 tb1(win_max.x, card_min.y);
        dl->AddRectFilled(win_min, tb1, u32(theme.accent), 0.0f);
        dl->AddLine(ImVec2(win_min.x, tb1.y), ImVec2(win_max.x, tb1.y), IM_COL32(0, 0, 0, 255), 3.0f);
        /* Chunky pop square window boxes on right */
        const float bsz = 14.0f;
        const float by = (win_min.y + tb1.y - bsz) * 0.5f;
        const ImVec4 bcols[3] = { rgb_hex(0xFFE066), rgb_hex(0x69DB7C), rgb_hex(0xFF6B6B) };
        for (int i = 0; i < 3; ++i) {
            const float bx = win_max.x - 14.0f - bsz - (float)(2 - i) * (bsz + 7.0f);
            dl->AddRectFilled(ImVec2(bx + 2.0f, by + 2.0f), ImVec2(bx + bsz + 2.0f, by + bsz + 2.0f),
                              IM_COL32(0, 0, 0, 255), 0.0f);
            dl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + bsz, by + bsz), u32(bcols[i]), 0.0f);
            dl->AddRect(ImVec2(bx, by), ImVec2(bx + bsz, by + bsz), IM_COL32(0, 0, 0, 255), 0.0f, 0, 2.0f);
        }
        /* Thick 3px solid black outer ink frame */
        dl->AddRect(win_min, win_max, IM_COL32(0, 0, 0, 255), 0.0f, 0, 3.0f);
        return;
    }

    if (g_ui_style == UiStyle::Lcars) {
        /* Star Trek LCARS: sweeping curved L-elbow spine + color-blocked rail segments */
        const ImVec4 bg = theme.is_light ? rgb_hex(0xF5F2EA) : rgb_hex(0x000000);
        dl->AddRectFilled(wp, ImVec2(wp.x + ws.x, wp.y + ws.y), u32(bg));
        const float spine_w = 24.0f;
        const float bar_h = 26.0f;
        const ImVec2 ox0(std::max(wp.x + 6.0f, card_min.x - spine_w),
                         std::max(wp.y + 6.0f, card_min.y - bar_h));
        const ImVec2 ox1(card_max.x, card_max.y);
        const ImVec4 c_amber = rgb_hex(0xFF9900);
        const ImVec4 c_lav   = rgb_hex(0xCC99CC);
        const ImVec4 c_peach = rgb_hex(0xFFCC99);
        const ImVec4 c_sky   = rgb_hex(0x99CCFF);
        /* Top-left sweeping curved LCARS elbow block */
        const float elbow_r = 22.0f;
        dl->AddRectFilled(ox0, ImVec2(ox0.x + spine_w + 38.0f, ox0.y + bar_h + 26.0f),
                          u32(c_amber), elbow_r, ImDrawFlags_RoundCornersTopLeft);
        /* Inner concave screen cutout creating the iconic LCARS elbow curve */
        dl->AddRectFilled(card_min, ox1, u32(theme.is_light ? rgb_hex(0xFAF8F2) : rgb_hex(0x06080E)), 16.0f,
                          ImDrawFlags_RoundCornersTopLeft);
        /* Top segmented header bar blocks + pill endcap */
        const float tx0 = ox0.x + spine_w + 44.0f;
        const float tx_mid = ox0.x + (ox1.x - ox0.x) * 0.68f;
        if (tx_mid > tx0 + 24.0f) {
            dl->AddRectFilled(ImVec2(tx0, ox0.y), ImVec2(tx_mid - 6.0f, ox0.y + bar_h - 4.0f), u32(c_peach), 0.0f);
            dl->AddRectFilled(ImVec2(tx_mid, ox0.y), ImVec2(ox1.x - 42.0f, ox0.y + bar_h - 4.0f), u32(c_lav), 0.0f);
            dl->AddRectFilled(ImVec2(ox1.x - 36.0f, ox0.y), ImVec2(ox1.x, ox0.y + bar_h - 4.0f),
                              u32(c_sky), (bar_h - 4.0f) * 0.5f, ImDrawFlags_RoundCornersRight);
        }
        /* Left vertical segmented LCARS spine blocks */
        const float sy0 = ox0.y + bar_h + 32.0f;
        const float sh = std::max(0.0f, ox1.y - sy0 - 18.0f);
        if (sh > 30.0f) {
            const float s1 = sy0 + sh * 0.34f;
            const float s2 = sy0 + sh * 0.68f;
            dl->AddRectFilled(ImVec2(ox0.x, sy0), ImVec2(ox0.x + spine_w - 4.0f, s1 - 5.0f), u32(c_lav), 0.0f);
            dl->AddRectFilled(ImVec2(ox0.x, s1), ImVec2(ox0.x + spine_w - 4.0f, s2 - 5.0f), u32(c_sky), 0.0f);
            dl->AddRectFilled(ImVec2(ox0.x, s2), ImVec2(ox0.x + spine_w - 4.0f, ox1.y),
                              u32(c_peach), 10.0f, ImDrawFlags_RoundCornersBottomLeft);
        }
        /* Bottom thin pill-capped footer bar */
        dl->AddRectFilled(ImVec2(card_min.x + 8.0f, ox1.y - 4.0f), ImVec2(ox1.x, ox1.y),
                          u32(with_alpha(c_amber, 0.72f)), 2.0f);
        return;
    }

    if (g_ui_style == UiStyle::Sgi || g_ui_style == UiStyle::Motif) {
        /* SGI IRIX 4Dwm Indigo Magic & Solaris CDE / OSF Motif: thick 6px sculpted 3D frame + corner L-seams */
        const bool is_sgi = (g_ui_style == UiStyle::Sgi);
        const ImVec4 desk = is_sgi
                                ? (theme.is_light ? rgb_hex(0x3B5E73) : rgb_hex(0x0E1F2A))
                                : (theme.is_light ? rgb_hex(0x695965) : rgb_hex(0x1D1A22));
        dl->AddRectFilled(wp, ImVec2(wp.x + ws.x, wp.y + ws.y), u32(desk));
        const float f = 6.0f;
        const float tb_h = 28.0f;
        const ImVec2 win_min(card_min.x - f, std::max(wp.y + 4.0f, card_min.y - tb_h));
        const ImVec2 win_max(card_max.x + f, card_max.y + f);
        dl->AddRectFilled(ImVec2(win_min.x + 5.0f, win_min.y + 5.0f),
                          ImVec2(win_max.x + 5.0f, win_max.y + 5.0f), IM_COL32(0, 0, 0, 130), 0.0f);
        const ImVec4 frame_c = is_sgi
                                   ? (theme.is_light ? rgb_hex(0xB8C4D4) : rgb_hex(0x253040))
                                   : (theme.is_light ? rgb_hex(0xC2B4AA) : rgb_hex(0x2E282B));
        const ImVec4 face_c = is_sgi
                                  ? (theme.is_light ? rgb_hex(0xDCE2EC) : rgb_hex(0x1B222E))
                                  : (theme.is_light ? rgb_hex(0xDCD5CF) : rgb_hex(0x221F21));
        /* Outer 4-sided sculpted frame */
        dl->AddRectFilled(win_min, win_max, u32(frame_c), 0.0f);
        draw_bevel_3d(dl, win_min, win_max, true, theme.is_light, 2.2f);
        dl->AddRect(win_min, win_max, IM_COL32(12, 16, 22, 235), 0.0f, 0, 1.2f);
        /* Signature corner L-bracket miter seams (4Dwm / Motif resize handles!) */
        const float clen = 22.0f;
        const ImU32 seam = theme.is_light ? IM_COL32(60, 68, 82, 210) : IM_COL32(0, 0, 0, 210);
        dl->AddLine(ImVec2(win_min.x + clen, win_min.y), ImVec2(win_min.x + clen, win_min.y + f), seam, 1.4f);
        dl->AddLine(ImVec2(win_max.x - clen, win_min.y), ImVec2(win_max.x - clen, win_min.y + f), seam, 1.4f);
        dl->AddLine(ImVec2(win_min.x + clen, win_max.y - f), ImVec2(win_min.x + clen, win_max.y), seam, 1.4f);
        dl->AddLine(ImVec2(win_max.x - clen, win_max.y - f), ImVec2(win_max.x - clen, win_max.y), seam, 1.4f);
        dl->AddLine(ImVec2(win_min.x, win_min.y + clen), ImVec2(win_min.x + f, win_min.y + clen), seam, 1.4f);
        dl->AddLine(ImVec2(win_max.x - f, win_min.y + clen), ImVec2(win_max.x, win_min.y + clen), seam, 1.4f);
        dl->AddLine(ImVec2(win_min.x, win_max.y - clen), ImVec2(win_min.x + f, win_max.y - clen), seam, 1.4f);
        dl->AddLine(ImVec2(win_max.x - f, win_max.y - clen), ImVec2(win_max.x, win_max.y - clen), seam, 1.4f);
        /* Titlebar bar inset inside outer frame */
        const ImVec2 tb0(win_min.x + f, win_min.y + f);
        const ImVec2 tb1(win_max.x - f, card_min.y - 1.0f);
        const ImVec4 tb_col = is_sgi
                                  ? (theme.is_light ? rgb_hex(0x6D82B0) : rgb_hex(0x324B78))
                                  : (theme.is_light ? rgb_hex(0xB26E63) : rgb_hex(0x6E3F39));
        dl->AddRectFilled(tb0, tb1, u32(tb_col), 0.0f);
        draw_bevel_3d(dl, tb0, tb1, true, theme.is_light, 1.6f);
        /* Titlebar tiles: left menu dash, right minimize dot + maximize square */
        const float bsz = std::max(12.0f, tb1.y - tb0.y);
        const ImVec2 mb0 = tb0, mb1(tb0.x + bsz, tb1.y);
        dl->AddRectFilled(mb0, mb1, u32(frame_c), 0.0f);
        draw_bevel_3d(dl, mb0, mb1, true, theme.is_light, 1.5f);
        dl->AddRectFilled(ImVec2(mb0.x + 4.0f, (mb0.y + mb1.y) * 0.5f - 1.5f),
                          ImVec2(mb1.x - 4.0f, (mb0.y + mb1.y) * 0.5f + 1.5f),
                          u32(theme.is_light ? rgb_hex(0x252D38) : rgb_hex(0xDCE4F0)), 0.0f);
        /* Right maximize square */
        const ImVec2 mx0(tb1.x - bsz, tb0.y), mx1 = tb1;
        dl->AddRectFilled(mx0, mx1, u32(frame_c), 0.0f);
        draw_bevel_3d(dl, mx0, mx1, true, theme.is_light, 1.5f);
        dl->AddRect(ImVec2(mx0.x + 4.0f, mx0.y + 4.0f), ImVec2(mx1.x - 4.0f, mx1.y - 4.0f),
                    u32(theme.is_light ? rgb_hex(0x252D38) : rgb_hex(0xDCE4F0)), 0.0f, 0, 1.4f);
        /* Right minimize tiny square dot */
        const ImVec2 mn0(mx0.x - bsz, tb0.y), mn1(mx0.x, tb1.y);
        dl->AddRectFilled(mn0, mn1, u32(frame_c), 0.0f);
        draw_bevel_3d(dl, mn0, mn1, true, theme.is_light, 1.5f);
        const ImVec2 mc((mn0.x + mn1.x) * 0.5f, (mn0.y + mn1.y) * 0.5f);
        dl->AddRectFilled(ImVec2(mc.x - 2.5f, mc.y - 2.5f), ImVec2(mc.x + 2.5f, mc.y + 2.5f),
                          u32(theme.is_light ? rgb_hex(0x252D38) : rgb_hex(0xDCE4F0)), 0.0f);
        /* Inner client well with recessed groove */
        dl->AddRectFilled(card_min, card_max, u32(face_c), 0.0f);
        draw_bevel_3d(dl, card_min, card_max, false, theme.is_light, 1.8f);
        return;
    }

    if (g_ui_style == UiStyle::Eink) {
        /* 1-Bit System 1 / Playdate / E-Paper: stipple dithered desk + dithered shadow + 2px ink chrome */
        const ImVec4 paper = theme.is_light ? rgb_hex(0xF3F0E6) : rgb_hex(0x0D0F14);
        const ImVec4 face  = theme.is_light ? rgb_hex(0xFAF8F2) : rgb_hex(0x13161E);
        const ImU32 ink    = theme.is_light ? IM_COL32(14, 14, 14, 255) : IM_COL32(236, 240, 246, 255);
        const ImU32 dcol   = theme.is_light ? IM_COL32(14, 14, 14, 62) : IM_COL32(236, 240, 246, 52);
        dl->AddRectFilled(wp, ImVec2(wp.x + ws.x, wp.y + ws.y), u32(paper));
        draw_stipple_rect(dl, wp, ImVec2(wp.x + ws.x, wp.y + ws.y), dcol, 6.0f, 2.0f);
        const ImVec2 win_min(card_min.x, std::max(wp.y + 4.0f, card_min.y - 26.0f));
        const ImVec2 win_max(card_max.x, card_max.y);
        /* Stippled 1-bit offset shadow */
        draw_stipple_rect(dl, ImVec2(win_min.x + 6.0f, win_min.y + 6.0f),
                          ImVec2(win_max.x + 6.0f, win_max.y + 6.0f), ink, 4.0f, 2.0f);
        dl->AddRectFilled(win_min, win_max, u32(face), 0.0f);
        /* Iconic System 1 5-line 1-bit titlebar stripes */
        const float tb_h = card_min.y - win_min.y;
        if (tb_h >= 18.0f) {
            for (int r = 0; r < 5; ++r) {
                const float sy = win_min.y + 5.0f + (float)r * 3.5f;
                if (sy >= card_min.y - 3.0f) break;
                dl->AddLine(ImVec2(win_min.x + 30.0f, sy), ImVec2(win_max.x - 10.0f, sy), ink, 1.5f);
            }
            /* Crisp white-framed System 1 close square */
            const float g_sz = tb_h - 10.0f;
            const ImVec2 cb0(win_min.x + 9.0f, win_min.y + 5.0f);
            const ImVec2 cb1(cb0.x + g_sz, cb0.y + g_sz);
            dl->AddRectFilled(ImVec2(cb0.x - 3.0f, cb0.y - 2.0f), ImVec2(cb1.x + 3.0f, cb1.y + 2.0f), u32(face));
            dl->AddRect(cb0, cb1, ink, 0.0f, 0, 1.8f);
            dl->AddLine(ImVec2(win_min.x, card_min.y), ImVec2(win_max.x, card_min.y), ink, 2.0f);
        }
        dl->AddRect(win_min, win_max, ink, 0.0f, 0, 2.2f);
        return;
    }

    if (g_ui_style == UiStyle::Blueprint) {
        /* Architectural CAD Blueprint: Prussian blue / drafting vellum + major/minor grid + crosshairs + title block */
        const ImVec4 sheet = theme.is_light ? rgb_hex(0xF4F0E4) : rgb_hex(0x092446);
        const ImVec4 card  = theme.is_light ? rgb_hex(0xFAF7EE) : rgb_hex(0x0C2D57);
        const ImU32 g_min  = theme.is_light ? IM_COL32(29, 78, 137, 22) : IM_COL32(144, 205, 244, 20);
        const ImU32 g_maj  = theme.is_light ? IM_COL32(29, 78, 137, 52) : IM_COL32(144, 205, 244, 48);
        const ImU32 ink    = theme.is_light ? IM_COL32(22, 64, 118, 225) : IM_COL32(165, 222, 255, 225);
        dl->AddRectFilled(wp, ImVec2(wp.x + ws.x, wp.y + ws.y), u32(sheet));
        /* Minor (16px) & major (64px) engineering grid */
        for (float x = wp.x; x <= wp.x + ws.x; x += 16.0f) {
            const bool maj = (std::fmod(x - wp.x, 64.0f) < 1.0f);
            dl->AddLine(ImVec2(x, wp.y), ImVec2(x, wp.y + ws.y), maj ? g_maj : g_min, 1.0f);
        }
        for (float y = wp.y; y <= wp.y + ws.y; y += 16.0f) {
            const bool maj = (std::fmod(y - wp.y, 64.0f) < 1.0f);
            dl->AddLine(ImVec2(wp.x, y), ImVec2(wp.x + ws.x, y), maj ? g_maj : g_min, 1.0f);
        }
        const ImVec2 win_min(card_min.x, std::max(wp.y + 4.0f, card_min.y - 24.0f));
        const ImVec2 win_max(card_max.x, card_max.y);
        dl->AddRectFilled(win_min, win_max, u32(with_alpha(card, 0.88f)), 0.0f);
        /* Double drafting border */
        dl->AddRect(win_min, win_max, ink, 0.0f, 0, 1.6f);
        dl->AddRect(ImVec2(win_min.x + 3.0f, win_min.y + 3.0f), ImVec2(win_max.x - 3.0f, win_max.y - 3.0f),
                    u32(with_alpha(theme.is_light ? rgb_hex(0x1D4E89) : rgb_hex(0x90CDF4), 0.45f)), 0.0f, 0, 1.0f);
        /* Top dimension rail + architectural title-block stamp */
        dl->AddLine(ImVec2(win_min.x + 3.0f, card_min.y), ImVec2(win_max.x - 3.0f, card_min.y), ink, 1.1f);
        for (float x = win_min.x + 18.0f; x < win_max.x - 120.0f; x += 24.0f) {
            dl->AddLine(ImVec2(x, card_min.y - 6.0f), ImVec2(x, card_min.y), ink, 1.0f);
        }
        /* Top-right title block box */
        dl->AddLine(ImVec2(win_max.x - 110.0f, win_min.y + 3.0f), ImVec2(win_max.x - 110.0f, card_min.y), ink, 1.1f);
        dl->AddLine(ImVec2(win_max.x - 56.0f, win_min.y + 3.0f), ImVec2(win_max.x - 56.0f, card_min.y), ink, 1.1f);
        /* 4 Corner registration crosshairs */
        ImVec2 corners[4] = { win_min, ImVec2(win_max.x, win_min.y), ImVec2(win_min.x, win_max.y), win_max };
        for (int i = 0; i < 4; ++i) {
            dl->AddLine(ImVec2(corners[i].x - 7.0f, corners[i].y), ImVec2(corners[i].x + 7.0f, corners[i].y), ink, 1.4f);
            dl->AddLine(ImVec2(corners[i].x, corners[i].y - 7.0f), ImVec2(corners[i].x, corners[i].y + 7.0f), ink, 1.4f);
        }
        return;
    }

    if (g_ui_style == UiStyle::Scope) {
        /* Tektronix / CRT Phosphor Oscilloscope: dark phosphor screen + graticule crosshairs + curved bezel */
        const ImVec4 bg = theme.is_light ? rgb_hex(0xECF3EC) : rgb_hex(0x040B07);
        const ImVec4 phos = theme.is_light ? rgb_hex(0x15803D) : rgb_hex(0x4ADE80);
        dl->AddRectFilled(wp, ImVec2(wp.x + ws.x, wp.y + ws.y), u32(bg));
        const ImVec2 win_min(card_min.x, std::max(wp.y + 4.0f, card_min.y - 22.0f));
        const ImVec2 win_max(card_max.x, card_max.y);
        /* Subtle CRT phosphor screen fill */
        dl->AddRectFilled(win_min, win_max, u32(theme.is_light ? rgb_hex(0xF2F7F2) : rgb_hex(0x06140D)), 12.0f);
        /* Precision oscilloscope graticule (center crosshair + division ticks) */
        const float cx = (win_min.x + win_max.x) * 0.5f;
        const float cy = (card_min.y + win_max.y) * 0.5f;
        const ImU32 grat = u32(with_alpha(phos, theme.is_light ? 0.14f : 0.16f));
        const ImU32 axis = u32(with_alpha(phos, theme.is_light ? 0.28f : 0.30f));
        const int divs = 8;
        for (int i = 1; i < divs; ++i) {
            const float gx = win_min.x + (win_max.x - win_min.x) * ((float)i / (float)divs);
            const float gy = card_min.y + (win_max.y - card_min.y) * ((float)i / (float)divs);
            dl->AddLine(ImVec2(gx, card_min.y), ImVec2(gx, win_max.y), (i == divs / 2) ? axis : grat, 1.0f);
            dl->AddLine(ImVec2(win_min.x, gy), ImVec2(win_max.x, gy), (i == divs / 2) ? axis : grat, 1.0f);
        }
        /* Fine center-axis tick subdivisions */
        for (float x = win_min.x + 12.0f; x < win_max.x - 12.0f; x += 14.0f) {
            dl->AddLine(ImVec2(x, cy - 3.5f), ImVec2(x, cy + 3.5f), axis, 1.0f);
        }
        for (float y = card_min.y + 12.0f; y < win_max.y - 12.0f; y += 14.0f) {
            dl->AddLine(ImVec2(cx - 3.5f, y), ImVec2(cx + 3.5f, y), axis, 1.0f);
        }
        /* Subtle CRT scanlines on dark themes */
        if (!theme.is_light) {
            for (float sy = win_min.y; sy < win_max.y; sy += 4.0f) {
                dl->AddLine(ImVec2(win_min.x, sy), ImVec2(win_max.x, sy), IM_COL32(0, 0, 0, 32), 1.0f);
            }
        }
        /* Top telemetry divider + phosphor glow bezel */
        dl->AddLine(ImVec2(win_min.x + 10.0f, card_min.y), ImVec2(win_max.x - 10.0f, card_min.y),
                    u32(with_alpha(phos, 0.55f)), 1.2f);
        dl->AddRect(win_min, win_max, u32(with_alpha(phos, 0.18f)), 12.0f, 0, 6.0f);
        dl->AddRect(win_min, win_max, u32(with_alpha(phos, 0.85f)), 12.0f, 0, 1.8f);
        return;
    }

    if (g_ui_style == UiStyle::Amiga) {
        /* Amiga Workbench 2.0 / 3.1: bold 2px embossed bevels + drag stripes + overlapping-squares Depth Gadget */
        const ImVec4 desk = theme.is_light ? rgb_hex(0x959CA8) : rgb_hex(0x161B24);
        dl->AddRectFilled(wp, ImVec2(wp.x + ws.x, wp.y + ws.y), u32(desk));
        const ImVec2 win_min(card_min.x, std::max(wp.y + 4.0f, card_min.y - 26.0f));
        const ImVec2 win_max(card_max.x, card_max.y);
        dl->AddRectFilled(ImVec2(win_min.x + 4.0f, win_min.y + 4.0f),
                          ImVec2(win_max.x + 4.0f, win_max.y + 4.0f), IM_COL32(0, 0, 0, 130), 0.0f);
        const ImVec4 face = theme.is_light ? rgb_hex(0xB4BAC4) : rgb_hex(0x222731);
        dl->AddRectFilled(win_min, win_max, u32(face), 0.0f);
        /* Signature Amiga active blue/accent titlebar */
        const ImVec2 tb1(win_max.x, card_min.y);
        const ImVec4 tb_col = theme.is_light ? rgb_hex(0x5280C2) : theme.accent;
        dl->AddRectFilled(win_min, tb1, u32(tb_col), 0.0f);
        draw_bevel_3d(dl, win_min, tb1, true, theme.is_light, 2.0f);
        /* Classic dual horizontal drag stripes in titlebar */
        const float tb_mid = (win_min.y + tb1.y) * 0.5f;
        dl->AddLine(ImVec2(win_min.x + 30.0f, tb_mid - 3.0f), ImVec2(win_max.x - 34.0f, tb_mid - 3.0f),
                    IM_COL32(255, 255, 255, 185), 1.6f);
        dl->AddLine(ImVec2(win_min.x + 30.0f, tb_mid + 3.0f), ImVec2(win_max.x - 34.0f, tb_mid + 3.0f),
                    IM_COL32(0, 0, 0, 185), 1.6f);
        /* Top-left Close gadget (square with recessed dot) */
        const float g_sz = tb1.y - win_min.y - 4.0f;
        const ImVec2 cl0(win_min.x + 2.0f, win_min.y + 2.0f), cl1(cl0.x + g_sz, cl0.y + g_sz);
        dl->AddRectFilled(cl0, cl1, u32(face), 0.0f);
        draw_bevel_3d(dl, cl0, cl1, true, theme.is_light, 1.8f);
        const ImVec2 clc((cl0.x + cl1.x) * 0.5f, (cl0.y + cl1.y) * 0.5f);
        dl->AddRectFilled(ImVec2(clc.x - 2.5f, clc.y - 2.5f), ImVec2(clc.x + 2.5f, clc.y + 2.5f),
                          IM_COL32(0, 0, 0, 225), 0.0f);
        /* Top-right ICONIC Amiga Overlapping-Squares Depth Gadget! */
        const ImVec2 dp0(win_max.x - 2.0f - g_sz * 1.25f, win_min.y + 2.0f), dp1(win_max.x - 2.0f, cl1.y);
        dl->AddRectFilled(dp0, dp1, u32(face), 0.0f);
        draw_bevel_3d(dl, dp0, dp1, true, theme.is_light, 1.8f);
        const ImU32 fg_d = theme.is_light ? IM_COL32(0, 0, 0, 230) : IM_COL32(235, 240, 248, 230);
        dl->AddRect(ImVec2(dp0.x + 4.0f, dp0.y + 3.5f), ImVec2(dp0.x + 13.0f, dp0.y + 11.5f), fg_d, 0.0f, 0, 1.4f);
        dl->AddRectFilled(ImVec2(dp0.x + 9.0f, dp0.y + 7.5f), ImVec2(dp1.x - 4.0f, dp1.y - 3.5f), u32(tb_col), 0.0f);
        dl->AddRect(ImVec2(dp0.x + 9.0f, dp0.y + 7.5f), ImVec2(dp1.x - 4.0f, dp1.y - 3.5f), fg_d, 0.0f, 0, 1.4f);
        /* Outer crisp 2px Amiga embossed window bevel + bottom-right resize dog-ear */
        draw_bevel_3d(dl, win_min, win_max, true, theme.is_light, 2.2f);
        dl->AddRect(win_min, win_max, IM_COL32(0, 0, 0, 245), 0.0f, 0, 1.2f);
        dl->AddRectFilled(ImVec2(win_max.x - 12.0f, win_max.y - 12.0f), win_max, u32(face), 0.0f);
        draw_bevel_3d(dl, ImVec2(win_max.x - 12.0f, win_max.y - 12.0f), win_max, true, theme.is_light, 1.5f);
        return;
    }

    if (g_ui_style == UiStyle::Win95) {
        /* Windows 95 / Chicago: iconic teal desktop + double 3D bevel + horizontal gradient titlebar + [_][□][×] */
        const ImVec4 desk = theme.is_light ? rgb_hex(0x008080) : rgb_hex(0x082B2E);
        dl->AddRectFilled(wp, ImVec2(wp.x + ws.x, wp.y + ws.y), u32(desk));
        const ImVec2 win_min(card_min.x, std::max(wp.y + 4.0f, card_min.y - 26.0f));
        const ImVec2 win_max(card_max.x, card_max.y);
        const ImVec4 face = theme.is_light ? rgb_hex(0xC0C0C0) : rgb_hex(0x22262E);
        dl->AddRectFilled(win_min, win_max, u32(face), 0.0f);
        /* Classic Win95 double 3D outset border */
        draw_bevel_3d(dl, win_min, win_max, true, theme.is_light, 2.0f);
        draw_bevel_3d(dl, ImVec2(win_min.x + 2.0f, win_min.y + 2.0f),
                      ImVec2(win_max.x - 2.0f, win_max.y - 2.0f), true, theme.is_light, 1.2f);
        /* Active horizontal gradient titlebar (Win98/95 Navy -> Sky, or theme accent gradient) */
        const ImVec2 tb0(win_min.x + 4.0f, win_min.y + 4.0f);
        const ImVec2 tb1(win_max.x - 4.0f, card_min.y - 2.0f);
        const ImVec4 t_l = theme.is_light ? rgb_hex(0x000080) : theme.accent;
        const ImVec4 t_r = theme.is_light ? rgb_hex(0x1084D0) : theme.accent2;
        dl->AddRectFilledMultiColor(tb0, tb1, u32(t_l), u32(t_r), u32(t_r), u32(t_l));
        /* Classic raised 3D [_][□][×] caption buttons on right */
        const float bsz = std::max(12.0f, (tb1.y - tb0.y) - 4.0f);
        const float by = tb0.y + 2.0f;
        const ImU32 ic = theme.is_light ? IM_COL32(0, 0, 0, 240) : IM_COL32(238, 242, 248, 240);
        /* Close [×] */
        const ImVec2 x0(tb1.x - 2.0f - bsz, by), x1(x0.x + bsz, by + bsz);
        dl->AddRectFilled(x0, x1, u32(face), 0.0f);
        draw_bevel_3d(dl, x0, x1, true, theme.is_light, 1.5f);
        dl->AddLine(ImVec2(x0.x + 4.0f, x0.y + 4.0f), ImVec2(x1.x - 4.0f, x1.y - 4.0f), ic, 1.5f);
        dl->AddLine(ImVec2(x1.x - 4.0f, x0.y + 4.0f), ImVec2(x0.x + 4.0f, x1.y - 4.0f), ic, 1.5f);
        /* Maximize [□] */
        const ImVec2 m0(x0.x - 3.0f - bsz, by), m1(m0.x + bsz, by + bsz);
        dl->AddRectFilled(m0, m1, u32(face), 0.0f);
        draw_bevel_3d(dl, m0, m1, true, theme.is_light, 1.5f);
        dl->AddRect(ImVec2(m0.x + 3.0f, m0.y + 3.5f), ImVec2(m1.x - 3.0f, m1.y - 3.0f), ic, 0.0f, 0, 1.2f);
        dl->AddLine(ImVec2(m0.x + 3.0f, m0.y + 4.5f), ImVec2(m1.x - 3.0f, m0.y + 4.5f), ic, 2.0f);
        /* Minimize [_] */
        const ImVec2 n0(m0.x - 2.0f - bsz, by), n1(n0.x + bsz, by + bsz);
        dl->AddRectFilled(n0, n1, u32(face), 0.0f);
        draw_bevel_3d(dl, n0, n1, true, theme.is_light, 1.5f);
        dl->AddLine(ImVec2(n0.x + 3.5f, n1.y - 3.5f), ImVec2(n1.x - 3.5f, n1.y - 3.5f), ic, 2.0f);
        return;
    }

    if (g_ui_style == UiStyle::Tufte) {
        /* Edward Tufte Archival Print: warm cotton paper + double editorial rules + left marginalia column */
        const ImVec4 paper = theme.is_light ? rgb_hex(0xFAF7F0) : rgb_hex(0x141311);
        const ImU32 rule_hi = u32(with_alpha(theme.text, theme.is_light ? 0.72f : 0.60f));
        const ImU32 rule_lo = u32(with_alpha(theme.border, 0.65f));
        dl->AddRectFilled(wp, ImVec2(wp.x + ws.x, wp.y + ws.y), u32(paper));
        const float left_x = std::max(wp.x + 10.0f, card_min.x - 28.0f);
        /* Double editorial top rule (thick + thin, classic book typography) */
        dl->AddLine(ImVec2(left_x, card_min.y), ImVec2(card_max.x, card_min.y), rule_hi, 2.4f);
        dl->AddLine(ImVec2(left_x, card_min.y + 4.5f), ImVec2(card_max.x, card_min.y + 4.5f), rule_lo, 1.0f);
        /* Delicate left marginalia vertical rule + small index diamond */
        const float marg_x = card_min.x - 8.0f;
        dl->AddLine(ImVec2(marg_x, card_min.y + 10.0f), ImVec2(marg_x, card_max.y - 10.0f), rule_lo, 1.0f);
        const ImVec2 mc(left_x + 9.0f, card_min.y + 24.0f);
        ImVec2 d[4] = { ImVec2(mc.x, mc.y - 4.0f), ImVec2(mc.x + 4.0f, mc.y),
                        ImVec2(mc.x, mc.y + 4.0f), ImVec2(mc.x - 4.0f, mc.y) };
        dl->AddConvexPolyFilled(d, 4, u32(theme.accent));
        /* Single clean bottom colophon rule */
        dl->AddLine(ImVec2(left_x, card_max.y), ImVec2(card_max.x, card_max.y), rule_hi, 1.4f);
        return;
    }

    if (g_ui_style == UiStyle::Gem) {
        /* Atari ST GEM / TOS AES: sage-green stippled desktop + 1px black border + horizontal-lined titlebar + right vertical GEM scrollbar! */
        const ImVec4 desk = theme.is_light ? rgb_hex(0x63A375) : rgb_hex(0x13261E);
        const ImU32 stip  = theme.is_light ? IM_COL32(25, 65, 38, 95) : IM_COL32(110, 210, 150, 48);
        const ImU32 ink   = theme.is_light ? IM_COL32(0, 0, 0, 255) : IM_COL32(225, 245, 232, 255);
        dl->AddRectFilled(wp, ImVec2(wp.x + ws.x, wp.y + ws.y), u32(desk));
        draw_stipple_rect(dl, wp, ImVec2(wp.x + ws.x, wp.y + ws.y), stip, 4.0f, 2.0f);
        const float sb_w = 18.0f;
        const ImVec2 win_min(card_min.x, std::max(wp.y + 4.0f, card_min.y - 26.0f));
        const ImVec2 win_max(card_max.x + sb_w, card_max.y);
        /* Crisp 3px solid Atari GEM offset shadow */
        dl->AddRectFilled(ImVec2(win_min.x + 3.0f, win_min.y + 3.0f),
                          ImVec2(win_max.x + 3.0f, win_max.y + 3.0f), IM_COL32(0, 0, 0, 175), 0.0f);
        const ImVec4 face = theme.is_light ? rgb_hex(0xFFFFFF) : rgb_hex(0x181F1D);
        dl->AddRectFilled(win_min, win_max, u32(face), 0.0f);
        /* Classic Atari GEM Titlebar: left Close box [×] + horizontal GEM fill lines + right Full/Zoom box */
        const float tb_h = card_min.y - win_min.y;
        const ImVec2 tb1(win_max.x, card_min.y);
        if (tb_h >= 18.0f) {
            for (float sy = win_min.y + 4.0f; sy < tb1.y - 3.0f; sy += 3.0f) {
                dl->AddLine(ImVec2(win_min.x + tb_h + 2.0f, sy), ImVec2(win_max.x - tb_h - 2.0f, sy),
                            u32(with_alpha(theme.is_light ? rgb_hex(0x000000) : rgb_hex(0xC8EAD4), 0.35f)), 1.0f);
            }
            /* Left Close box */
            dl->AddRectFilled(win_min, ImVec2(win_min.x + tb_h, tb1.y), u32(face), 0.0f);
            dl->AddRect(win_min, ImVec2(win_min.x + tb_h, tb1.y), ink, 0.0f, 0, 1.2f);
            dl->AddRect(ImVec2(win_min.x + 5.0f, win_min.y + 5.0f),
                        ImVec2(win_min.x + tb_h - 5.0f, tb1.y - 5.0f), ink, 0.0f, 0, 1.3f);
            /* Right Full/Zoom box (diagonal square) */
            const ImVec2 fl0(win_max.x - tb_h, win_min.y), fl1(win_max.x, tb1.y);
            dl->AddRectFilled(fl0, fl1, u32(face), 0.0f);
            dl->AddRect(fl0, fl1, ink, 0.0f, 0, 1.2f);
            dl->AddRect(ImVec2(fl0.x + 4.0f, fl0.y + 4.0f), ImVec2(fl1.x - 4.0f, fl1.y - 4.0f), ink, 0.0f, 0, 1.2f);
            dl->AddRect(ImVec2(fl0.x + 4.0f, fl0.y + 4.0f), ImVec2(fl0.x + tb_h * 0.54f, fl0.y + tb_h * 0.54f), ink, 0.0f, 0, 1.2f);
            dl->AddLine(ImVec2(win_min.x, tb1.y), ImVec2(win_max.x, tb1.y), ink, 1.4f);
        }
        /* Signature Right-Side Vertical GEM Scrollbar Track + Up/Down Arrows + Thumb + Bottom-Right Sizer! */
        const ImVec2 sb0(card_max.x, card_min.y), sb1(win_max.x, win_max.y);
        dl->AddLine(sb0, ImVec2(sb0.x, sb1.y), ink, 1.3f);
        /* Stippled scrollbar trough */
        draw_stipple_rect(dl, ImVec2(sb0.x + 1.0f, sb0.y + sb_w), ImVec2(sb1.x - 1.0f, sb1.y - sb_w * 2.0f),
                          u32(with_alpha(theme.is_light ? rgb_hex(0x000000) : rgb_hex(0xC8EAD4), 0.45f)), 4.0f, 2.0f);
        /* Top Up-Arrow box */
        dl->AddRectFilled(sb0, ImVec2(sb1.x, sb0.y + sb_w), u32(face), 0.0f);
        dl->AddRect(sb0, ImVec2(sb1.x, sb0.y + sb_w), ink, 0.0f, 0, 1.2f);
        ImVec2 up_t[3] = { ImVec2(sb0.x + sb_w * 0.5f, sb0.y + 4.0f),
                           ImVec2(sb1.x - 4.0f, sb0.y + sb_w - 4.5f), ImVec2(sb0.x + 4.0f, sb0.y + sb_w - 4.5f) };
        dl->AddTriangleFilled(up_t[0], up_t[1], up_t[2], ink);
        /* Scrollbar solid white/elevated thumb */
        const float trk_h = std::max(24.0f, (sb1.y - sb_w * 2.0f) - (sb0.y + sb_w));
        const ImVec2 th0(sb0.x + 2.0f, sb0.y + sb_w + 4.0f);
        const ImVec2 th1(sb1.x - 2.0f, sb0.y + sb_w + std::min(trk_h - 4.0f, std::max(26.0f, trk_h * 0.36f)));
        dl->AddRectFilled(th0, th1, u32(face), 0.0f);
        dl->AddRect(th0, th1, ink, 0.0f, 0, 1.2f);
        /* Bottom Down-Arrow box */
        const ImVec2 dn0(sb0.x, sb1.y - sb_w * 2.0f), dn1(sb1.x, sb1.y - sb_w);
        dl->AddRectFilled(dn0, dn1, u32(face), 0.0f);
        dl->AddRect(dn0, dn1, ink, 0.0f, 0, 1.2f);
        ImVec2 dn_t[3] = { ImVec2(dn0.x + 4.0f, dn0.y + 4.5f), ImVec2(dn1.x - 4.0f, dn0.y + 4.5f),
                           ImVec2(dn0.x + sb_w * 0.5f, dn1.y - 4.0f) };
        dl->AddTriangleFilled(dn_t[0], dn_t[1], dn_t[2], ink);
        /* Bottom-right Atari GEM Sizer box (diagonal arrow) */
        const ImVec2 sz0(sb0.x, sb1.y - sb_w), sz1 = sb1;
        dl->AddRectFilled(sz0, sz1, u32(face), 0.0f);
        dl->AddRect(sz0, sz1, ink, 0.0f, 0, 1.2f);
        dl->AddLine(ImVec2(sz0.x + 4.0f, sz0.y + 4.0f), ImVec2(sz1.x - 4.0f, sz1.y - 4.0f), ink, 1.4f);
        dl->AddLine(ImVec2(sz1.x - 4.0f, sz1.y - 4.0f), ImVec2(sz1.x - 9.0f, sz1.y - 4.0f), ink, 1.4f);
        dl->AddLine(ImVec2(sz1.x - 4.0f, sz1.y - 4.0f), ImVec2(sz1.x - 4.0f, sz1.y - 9.0f), ink, 1.4f);
        /* Outer razor-sharp 1.5px GEM border */
        dl->AddRect(win_min, win_max, ink, 0.0f, 0, 1.5f);
        return;
    }

    if (g_ui_style == UiStyle::Omarchy) {
        /* Authentic Omarchy (Arch + Hyprland + flush 0px Waybar + sharp Walker modal + crimson-rose #F7768E -> purple #BB9AF7) */
        const ImVec4 om_c1    = theme.is_light ? rgb_hex(0xD20F39) : rgb_hex(0xF7768E);
        const ImVec4 om_c2    = theme.is_light ? rgb_hex(0x8839EF) : rgb_hex(0xBB9AF7);
        const ImVec4 desk_tl  = theme.is_light ? rgb_hex(0xE8DFE9) : rgb_hex(0x160E24);
        const ImVec4 desk_br  = theme.is_light ? rgb_hex(0xE2DCF0) : rgb_hex(0x260F22);
        const ImVec4 tile_bg  = theme.is_light ? with_alpha(rgb_hex(0xF0EBF4), 0.78f) : with_alpha(rgb_hex(0x151320), 0.80f);
        const ImVec4 tile_bd  = theme.is_light ? rgb_hex(0xC6B7D6) : rgb_hex(0x3D2E54);
        const ImVec4 wb_bg    = theme.is_light ? rgb_hex(0xDFD7EA) : rgb_hex(0x14121E);
        const ImVec4 wb_line  = theme.is_light ? rgb_hex(0xC2B2D4) : rgb_hex(0x352949);
        const ImVec4 win_bg   = theme.is_light ? rgb_hex(0xF7F4FA) : rgb_hex(0x1A1B26);

        /* Moody crimson-plum Omarchy twilight wallpaper gradient */
        dl->AddRectFilledMultiColor(wp, ImVec2(wp.x + ws.x, wp.y + ws.y),
                                    u32(desk_tl), u32(desk_br), u32(desk_br), u32(desk_tl));

        /* Flush full-width razor-thin 0px Omarchy top Waybar pinned to wp.y */
        const float wb_h = 24.0f;
        const ImVec2 wb0(wp.x, wp.y);
        const ImVec2 wb1(wp.x + ws.x, wp.y + wb_h);
        dl->AddRectFilled(wb0, wb1, u32(wb_bg), 0.0f);
        dl->AddLine(ImVec2(wb0.x, wb1.y), ImVec2(wb1.x, wb1.y), u32(wb_line), 1.0f);

        const float wb_cy = wb0.y + wb_h * 0.5f;
        /* Left: sharp Arch/Omarchy triangle glyph in crimson-rose + 5 Hyprland workspace slots */
        ImVec2 arch[3] = { ImVec2(wb0.x + 16.0f, wb_cy - 5.5f),
                           ImVec2(wb0.x + 22.0f, wb_cy + 5.0f), ImVec2(wb0.x + 10.0f, wb_cy + 5.0f) };
        dl->AddPolyline(arch, 3, u32(om_c1), ImDrawFlags_Closed, 1.8f);
        dl->AddLine(ImVec2(wb0.x + 31.0f, wb0.y + 5.0f), ImVec2(wb0.x + 31.0f, wb1.y - 5.0f), u32(wb_line), 1.0f);
        /* Workspace 1 (active sharp violet tint + crimson bottom bar) */
        dl->AddRectFilled(ImVec2(wb0.x + 38.0f, wb0.y + 1.0f), ImVec2(wb0.x + 56.0f, wb1.y - 1.0f),
                          u32(with_alpha(om_c2, theme.is_light ? 0.18f : 0.18f)), 0.0f);
        dl->AddRectFilled(ImVec2(wb0.x + 44.0f, wb_cy - 3.0f), ImVec2(wb0.x + 50.0f, wb_cy + 3.0f), u32(om_c1), 0.0f);
        dl->AddRectFilled(ImVec2(wb0.x + 38.0f, wb1.y - 2.5f), ImVec2(wb0.x + 56.0f, wb1.y), u32(om_c1), 0.0f);
        for (int i = 0; i < 4; ++i) {
            const float wx = wb0.x + 65.0f + (float)i * 15.0f;
            dl->AddRectFilled(ImVec2(wx, wb_cy - 2.0f), ImVec2(wx + 4.5f, wb_cy + 2.0f),
                              u32(with_alpha(om_c2, 0.42f)), 0.0f);
        }
        /* Center Waybar clock/window module bar */
        const float wcx = (wb0.x + wb1.x) * 0.5f;
        dl->AddRectFilled(ImVec2(wcx - 34.0f, wb_cy - 2.0f), ImVec2(wcx + 34.0f, wb_cy + 2.0f),
                          u32(with_alpha(theme.text, 0.45f)), 0.0f);
        dl->AddRectFilled(ImVec2(wcx - 42.0f, wb_cy - 2.0f), ImVec2(wcx - 38.0f, wb_cy + 2.0f), u32(om_c1), 0.0f);
        /* Right Waybar crisp violet & crimson status glyphs */
        const float rx = wb1.x - 14.0f;
        dl->AddRect(ImVec2(rx - 18.0f, wb_cy - 4.5f), ImVec2(rx - 2.0f, wb_cy + 4.5f),
                    u32(with_alpha(theme.text, 0.72f)), 0.0f, 0, 1.2f);
        dl->AddRectFilled(ImVec2(rx - 2.0f, wb_cy - 2.0f), ImVec2(rx, wb_cy + 2.0f),
                          u32(with_alpha(theme.text, 0.72f)), 0.0f);
        dl->AddRectFilled(ImVec2(rx - 16.0f, wb_cy - 2.5f), ImVec2(rx - 5.0f, wb_cy + 2.5f), u32(om_c1), 0.0f);
        for (int b = 0; b < 4; ++b) {
            const float bx = rx - 42.0f + (float)b * 4.5f;
            const float bh = 3.0f + (float)b * 2.0f;
            dl->AddRectFilled(ImVec2(bx, wb_cy + 4.5f - bh), ImVec2(bx + 2.5f, wb_cy + 4.5f), u32(om_c2), 0.0f);
        }

        /* Subtle inactive Hyprland tiled panes in background (gaps_out = 8, gaps_in = 8) */
        const float g = 8.0f;
        const float ty0 = wb1.y + g;
        const float ty1 = wp.y + ws.y - g;
        const float mid_x = wp.x + ws.x * 0.52f;
        if (ty1 > ty0 + 40.0f) {
            dl->AddRectFilled(ImVec2(wp.x + g, ty0), ImVec2(mid_x - g * 0.5f, ty1), u32(tile_bg), 0.0f);
            dl->AddRect(ImVec2(wp.x + g, ty0), ImVec2(mid_x - g * 0.5f, ty1), u32(tile_bd), 0.0f, 0, 1.0f);
            dl->AddRectFilled(ImVec2(mid_x + g * 0.5f, ty0), ImVec2(wp.x + ws.x - g, ty1), u32(tile_bg), 0.0f);
            dl->AddRect(ImVec2(mid_x + g * 0.5f, ty0), ImVec2(wp.x + ws.x - g, ty1), u32(tile_bd), 0.0f, 0, 1.0f);
        }

        /* Sharp 0px Active Omarchy / Walker Tiled Window + Hyprland Crimson-Rose -> Electric Purple 45deg Active Border! */
        dl->AddRectFilled(ImVec2(card_min.x + 6.0f, card_min.y + 6.0f),
                          ImVec2(card_max.x + 6.0f, card_max.y + 6.0f),
                          IM_COL32(0, 0, 0, theme.is_light ? 45 : 165), 0.0f);
        dl->AddRectFilled(card_min, card_max, u32(win_bg), 0.0f);
        dl->AddRect(ImVec2(card_min.x - 1.5f, card_min.y - 1.5f), ImVec2(card_max.x + 1.5f, card_max.y + 1.5f),
                    u32(with_alpha(om_c1, 0.22f)), 0.0f, 0, 4.5f);
        draw_gradient_border(dl, card_min, card_max, om_c1, om_c2, 2.5f);
        return;
    }

    if (g_ui_style == UiStyle::Platinum) {
        /* 90s Platinum Chrome: cool desktop + 6-line pinstripe titlebar + close/zoom/collapse gadgets + 3D ridge */
        const ImVec4 desk = theme.is_light ? rgb_hex(0x9EA8BC) : rgb_hex(0x161B24);
        dl->AddRectFilled(wp, ImVec2(wp.x + ws.x, wp.y + ws.y), u32(desk));
        const ImVec2 win_min(card_min.x, std::max(wp.y + 4.0f, card_min.y - 26.0f));
        const ImVec2 win_max(card_max.x, card_max.y);
        /* Hard classic offset drop shadow */
        dl->AddRectFilled(ImVec2(win_min.x + 5.0f, win_min.y + 5.0f),
                          ImVec2(win_max.x + 5.0f, win_max.y + 5.0f),
                          IM_COL32(0, 0, 0, theme.is_light ? 88 : 150), 0.0f);
        /* Main Platinum window face */
        const ImVec4 plat_face = theme.is_light ? rgb_hex(0xE6E8EC) : theme.card_bg;
        dl->AddRectFilled(win_min, win_max, u32(plat_face), 0.0f);
        const float tb_h = card_min.y - win_min.y;
        if (tb_h >= 18.0f) {
            const ImVec2 tb1(win_max.x, win_min.y + tb_h);
            dl->AddRectFilled(win_min, tb1, u32(theme.is_light ? rgb_hex(0xD6D9E0) : theme.surface_active), 0.0f);
            /* Iconic 6-line alternating Platinum pinstripes */
            const ImU32 hi_s = theme.is_light ? IM_COL32(255, 255, 255, 210) : IM_COL32(255, 255, 255, 58);
            const ImU32 lo_s = theme.is_light ? IM_COL32(115, 122, 138, 195) : IM_COL32(0, 0, 0, 145);
            for (int r = 0; r < 6; ++r) {
                const float sy = win_min.y + 5.0f + (float)r * 3.0f;
                if (sy >= tb1.y - 4.0f) break;
                dl->AddLine(ImVec2(win_min.x + 30.0f, sy), ImVec2(win_max.x - 52.0f, sy), lo_s, 1.0f);
                dl->AddLine(ImVec2(win_min.x + 30.0f, sy + 1.0f), ImVec2(win_max.x - 52.0f, sy + 1.0f), hi_s, 1.0f);
            }
            const float g_sz = tb_h - 10.0f;
            /* Top-left Close Box */
            const ImVec2 cb0(win_min.x + 8.0f, win_min.y + 5.0f);
            const ImVec2 cb1(cb0.x + g_sz, cb0.y + g_sz);
            dl->AddRectFilled(cb0, cb1, u32(plat_face), 0.0f);
            draw_bevel_3d(dl, cb0, cb1, true, theme.is_light, 1.5f);
            dl->AddRect(cb0, cb1, IM_COL32(30, 36, 46, 210), 0.0f, 0, 1.0f);
            /* Top-right Collapse (WindowShade) Box */
            const ImVec2 sh0(win_max.x - 8.0f - g_sz, win_min.y + 5.0f);
            const ImVec2 sh1(sh0.x + g_sz, sh0.y + g_sz);
            dl->AddRectFilled(sh0, sh1, u32(plat_face), 0.0f);
            draw_bevel_3d(dl, sh0, sh1, true, theme.is_light, 1.5f);
            dl->AddRect(sh0, sh1, IM_COL32(30, 36, 46, 210), 0.0f, 0, 1.0f);
            dl->AddLine(ImVec2(sh0.x + 3.0f, (sh0.y + sh1.y) * 0.5f - 1.5f),
                        ImVec2(sh1.x - 3.0f, (sh0.y + sh1.y) * 0.5f - 1.5f), IM_COL32(45, 52, 66, 210), 1.2f);
            dl->AddLine(ImVec2(sh0.x + 3.0f, (sh0.y + sh1.y) * 0.5f + 1.5f),
                        ImVec2(sh1.x - 3.0f, (sh0.y + sh1.y) * 0.5f + 1.5f), IM_COL32(45, 52, 66, 210), 1.2f);
            /* Top-right Zoom Box (nested upper-left inner square) */
            const ImVec2 zm0(sh0.x - 5.0f - g_sz, win_min.y + 5.0f);
            const ImVec2 zm1(zm0.x + g_sz, zm0.y + g_sz);
            dl->AddRectFilled(zm0, zm1, u32(plat_face), 0.0f);
            draw_bevel_3d(dl, zm0, zm1, true, theme.is_light, 1.5f);
            dl->AddRect(zm0, zm1, IM_COL32(30, 36, 46, 210), 0.0f, 0, 1.0f);
            dl->AddRect(ImVec2(zm0.x + 2.5f, zm0.y + 2.5f),
                        ImVec2(zm0.x + g_sz * 0.62f, zm0.y + g_sz * 0.62f), IM_COL32(45, 52, 66, 210), 0.0f, 0, 1.0f);
            dl->AddLine(ImVec2(win_min.x, tb1.y), ImVec2(win_max.x, tb1.y),
                        u32(theme.is_light ? rgb_hex(0x334155) : rgb_hex(0x000000)), 1.5f);
        }
        draw_bevel_3d(dl, win_min, win_max, true, theme.is_light, 2.2f);
        dl->AddRect(win_min, win_max, IM_COL32(18, 22, 28, 235), 0.0f, 0, 1.2f);
        return;
    }

    if (g_ui_style == UiStyle::Cube) {
        /* 90s Workstation Cube: slate desk + SOLID JET-BLACK TITLEBAR + miniaturize/close squares + chiseled 0px bevels */
        const ImVec4 desk = theme.is_light ? rgb_hex(0x555B66) : rgb_hex(0x0E1014);
        dl->AddRectFilled(wp, ImVec2(wp.x + ws.x, wp.y + ws.y), u32(desk));
        const ImVec2 win_min(card_min.x, std::max(wp.y + 4.0f, card_min.y - 26.0f));
        const ImVec2 win_max(card_max.x, card_max.y);
        /* Crisp hard black shadow */
        dl->AddRectFilled(ImVec2(win_min.x + 6.0f, win_min.y + 6.0f),
                          ImVec2(win_max.x + 6.0f, win_max.y + 6.0f),
                          IM_COL32(0, 0, 0, 155), 0.0f);
        /* Flat neutral grey / charcoal face */
        const ImVec4 cube_face = theme.is_light ? rgb_hex(0xC8CACF) : rgb_hex(0x21242B);
        dl->AddRectFilled(win_min, win_max, u32(cube_face), 0.0f);
        const float tb_h = card_min.y - win_min.y;
        if (tb_h >= 18.0f) {
            const ImVec2 tb1(win_max.x, win_min.y + tb_h);
            /* Iconic SOLID JET-BLACK titlebar */
            dl->AddRectFilled(win_min, tb1, IM_COL32(0, 0, 0, 255), 0.0f);
            dl->AddLine(ImVec2(win_min.x + 1.0f, win_min.y + 1.5f), ImVec2(win_max.x - 1.0f, win_min.y + 1.5f),
                        IM_COL32(92, 96, 108, 180), 1.0f);
            const float g_sz = tb_h - 8.0f;
            /* Top-left Miniaturize square gadget */
            const ImVec2 mn0(win_min.x + 6.0f, win_min.y + 4.0f);
            const ImVec2 mn1(mn0.x + g_sz, mn0.y + g_sz);
            dl->AddRectFilled(mn0, mn1, IM_COL32(34, 38, 46, 255), 0.0f);
            dl->AddRect(mn0, mn1, IM_COL32(180, 186, 198, 220), 0.0f, 0, 1.0f);
            dl->AddLine(ImVec2(mn0.x + 4.0f, mn1.y - 4.5f), ImVec2(mn1.x - 4.0f, mn1.y - 4.5f),
                        IM_COL32(235, 240, 248, 235), 1.6f);
            /* Top-right Close square gadget ('X') */
            const ImVec2 cl0(win_max.x - 6.0f - g_sz, win_min.y + 4.0f);
            const ImVec2 cl1(cl0.x + g_sz, cl0.y + g_sz);
            dl->AddRectFilled(cl0, cl1, IM_COL32(34, 38, 46, 255), 0.0f);
            dl->AddRect(cl0, cl1, IM_COL32(180, 186, 198, 220), 0.0f, 0, 1.0f);
            dl->AddLine(ImVec2(cl0.x + 4.0f, cl0.y + 4.0f), ImVec2(cl1.x - 4.0f, cl1.y - 4.0f),
                        IM_COL32(235, 240, 248, 235), 1.5f);
            dl->AddLine(ImVec2(cl1.x - 4.0f, cl0.y + 4.0f), ImVec2(cl0.x + 4.0f, cl1.y - 4.0f),
                        IM_COL32(235, 240, 248, 235), 1.5f);
        }
        /* Sharp 2-tone chiseled bevel around client face */
        draw_bevel_3d(dl, ImVec2(win_min.x, card_min.y), win_max, true, theme.is_light, 2.0f);
        dl->AddRect(win_min, win_max, IM_COL32(0, 0, 0, 255), 0.0f, 0, 1.5f);
        return;
    }

    if (g_ui_style == UiStyle::Neon) {
        /* Perspective Grid HUD (Dark Void on dark themes; Clean Room on light theme) */
        const ImVec4 void_top = theme.is_light ? rgb_hex(0xEAF2FC) : rgb_hex(0x02040A);
        const ImVec4 void_bot = theme.is_light ? rgb_hex(0xD8E6F7) : rgb_hex(0x050A18);
        dl->AddRectFilledMultiColor(wp, ImVec2(wp.x + ws.x, wp.y + ws.y),
                                    u32(void_top), u32(void_top), u32(void_bot), u32(void_bot));

        /* Subtle horizon & perspective grid */
        const float hor_y = wp.y + ws.y * 0.44f;
        const float cx = wp.x + ws.x * 0.5f;
        const ImU32 gcol = u32(with_alpha(theme.accent2, theme.is_light ? 0.28f : 0.24f));
        const ImU32 gcol_h = u32(with_alpha(theme.accent, theme.is_light ? 0.42f : 0.44f));
        dl->AddLine(ImVec2(wp.x, hor_y), ImVec2(wp.x + ws.x, hor_y), gcol_h, 1.5f);
        for (int k = -8; k <= 8; ++k) {
            const float bx = cx + (float)k * (ws.x * 0.14f);
            const float tx = cx + (float)k * (ws.x * 0.025f);
            dl->AddLine(ImVec2(tx, hor_y), ImVec2(bx, wp.y + ws.y), gcol, 1.0f);
        }
        for (int r = 1; r <= 7; ++r) {
            const float u = (float)(r * r) / 49.0f;
            const float gy = hor_y + u * (wp.y + ws.y - hor_y);
            dl->AddLine(ImVec2(wp.x, gy), ImVec2(wp.x + ws.x, gy), gcol, 1.0f);
        }
        if (!theme.is_light) {
            const ImU32 scan = IM_COL32(0, 0, 0, 26);
            for (float sy = wp.y; sy < wp.y + ws.y; sy += 4.0f) {
                dl->AddLine(ImVec2(wp.x, sy), ImVec2(wp.x + ws.x, sy), scan, 1.0f);
            }
        }
        const float ch = 18.0f;
        const ImVec4 panel_bg = with_alpha(theme.is_light ? rgb_hex(0xF8FBFF) : rgb_hex(0x060B17), 0.95f);
        draw_chamfer_poly(dl, card_min, card_max, ch, u32(panel_bg), u32(with_alpha(theme.accent2, 0.14f)), 7.5f);
        draw_chamfer_poly(dl, card_min, card_max, ch, 0, u32(with_alpha(theme.accent2, 0.30f)), 3.6f);
        draw_chamfer_poly(dl, card_min, card_max, ch, 0, u32(with_alpha(theme.accent2, 0.92f)), 1.5f);
        draw_neon_brackets(dl, ImVec2(card_min.x - 4.0f, card_min.y - 4.0f),
                           ImVec2(card_max.x + 4.0f, card_max.y + 4.0f), 16.0f, theme.accent);
        return;
    }

    if (g_ui_style == UiStyle::Minimal) {
        /* Swiss Editorial: pure flat matte canvas, ZERO card box, ZERO shadow, hairline rules only */
        const ImVec4 canvas = theme.is_light ? rgb_hex(0xF8F8F6) : theme.bg_bot;
        dl->AddRectFilled(wp, ImVec2(wp.x + ws.x, wp.y + ws.y), u32(canvas));
        dl->AddLine(ImVec2(card_min.x, card_min.y), ImVec2(card_max.x, card_min.y),
                    u32(with_alpha(theme.border, 0.65f)), 1.0f);
        dl->AddLine(ImVec2(card_min.x, card_max.y), ImVec2(card_max.x, card_max.y),
                    u32(with_alpha(theme.border, 0.65f)), 1.0f);
        return;
    }

    if (g_ui_style == UiStyle::Mica) {
        /* Mica Fluent: softly tinted backdrop + 8px elevated card + right-aligned caption strip (— □ ×) */
        const ImVec4 mica_top = lerp_col(theme.bg_top, theme.accent, theme.is_light ? 0.05f : 0.06f);
        const ImVec4 mica_bot = lerp_col(theme.bg_bot, theme.accent2, theme.is_light ? 0.03f : 0.04f);
        dl->AddRectFilledMultiColor(wp, ImVec2(wp.x + ws.x, wp.y + ws.y),
                                    u32(mica_top), u32(mica_top), u32(mica_bot), u32(mica_bot));
        const ImVec2 win_min(card_min.x, std::max(wp.y + 4.0f, card_min.y - 28.0f));
        const ImVec2 win_max(card_max.x, card_max.y);
        const float radius = 9.0f;
        /* Soft Fluent ambient shadow */
        for (int s = 3; s >= 1; --s) {
            const float pad = (float)s * 3.0f;
            dl->AddRectFilled(ImVec2(win_min.x - pad * 0.3f, win_min.y + pad * 0.7f),
                              ImVec2(win_max.x + pad * 0.3f, win_max.y + pad * 1.1f),
                              IM_COL32(0, 0, 0, theme.is_light ? 12 : 26), radius + pad * 0.3f);
        }
        const ImVec4 mica_card = lerp_col(theme.card_bg, theme.accent, theme.is_light ? 0.02f : 0.04f);
        dl->AddRectFilled(win_min, win_max, u32(mica_card), radius);
        /* Crisp right-aligned 3-icon window caption strip (minimize, maximize, close) */
        const float tb_h = card_min.y - win_min.y;
        if (tb_h >= 20.0f) {
            const float cy = win_min.y + tb_h * 0.5f;
            const ImU32 cap_col = u32(with_alpha(theme.text_muted, 0.85f));
            const float rx = win_max.x - 18.0f;
            /* Close '×' */
            dl->AddLine(ImVec2(rx - 4.5f, cy - 4.5f), ImVec2(rx + 4.5f, cy + 4.5f), cap_col, 1.3f);
            dl->AddLine(ImVec2(rx + 4.5f, cy - 4.5f), ImVec2(rx - 4.5f, cy + 4.5f), cap_col, 1.3f);
            /* Maximize '□' */
            const float mx = rx - 32.0f;
            dl->AddRect(ImVec2(mx - 4.5f, cy - 4.5f), ImVec2(mx + 4.5f, cy + 4.5f), cap_col, 1.2f, 0, 1.2f);
            /* Minimize '—' */
            const float nx = mx - 32.0f;
            dl->AddLine(ImVec2(nx - 5.0f, cy), ImVec2(nx + 5.0f, cy), cap_col, 1.3f);
            /* Subtle titlebar bottom separator */
            dl->AddLine(ImVec2(win_min.x + 1.0f, card_min.y), ImVec2(win_max.x - 1.0f, card_min.y),
                        u32(with_alpha(theme.border, 0.45f)), 1.0f);
        }
        dl->AddRect(win_min, win_max, u32(theme.card_border), radius, 0, 1.0f);
        return;
    }

    /* Aqua (Liquid Glass: smooth 18-ring aurora bokeh + translucent frosted sheet + 3-dot left toolbar) */
    dl->AddRectFilledMultiColor(wp, ImVec2(wp.x + ws.x, wp.y + ws.y),
                                u32(theme.bg_top), u32(lerp_col(theme.bg_top, theme.accent, theme.is_light ? 0.08f : 0.14f)),
                                u32(lerp_col(theme.bg_bot, theme.accent2, theme.is_light ? 0.08f : 0.12f)), u32(theme.bg_bot));
    const float glow_r = std::max(ws.x, ws.y) * 0.46f;
    const ImVec2 g1(wp.x + ws.x * 0.14f, wp.y + ws.y * 0.12f);
    const ImVec2 g2(wp.x + ws.x * 0.86f, wp.y + ws.y * 0.86f);
    const ImVec2 g3(wp.x + ws.x * 0.62f, wp.y + ws.y * 0.18f);
    const float base_a = theme.is_light ? 0.024f : 0.020f;
    const int rings = 18;
    for (int i = rings; i >= 1; --i) {
        const float frac = (float)i / (float)rings;
        const float a = base_a * (1.15f - frac * 0.65f);
        dl->AddCircleFilled(g1, glow_r * frac, u32(with_alpha(theme.accent, a)), 56);
        dl->AddCircleFilled(g2, glow_r * 0.82f * frac, u32(with_alpha(theme.accent2, a * 0.95f)), 56);
        dl->AddCircleFilled(g3, glow_r * 0.54f * frac,
                            u32(with_alpha(lerp_col(theme.accent, theme.accent2, 0.5f), a * 0.68f)), 56);
    }
    const ImVec2 win_min(card_min.x, std::max(wp.y + 4.0f, card_min.y - 30.0f));
    const ImVec2 win_max(card_max.x, card_max.y);
    const float radius = 20.0f;
    for (int s = 4; s >= 1; --s) {
        const float pad = (float)s * 3.5f;
        dl->AddRectFilled(ImVec2(win_min.x - pad * 0.4f, win_min.y + pad * 0.7f),
                          ImVec2(win_max.x + pad * 0.4f, win_max.y + pad * 1.2f),
                          IM_COL32(0, 0, 0, theme.is_light ? 14 : 28), radius + pad * 0.4f);
    }
    /* Translucent frosted glass panel */
    dl->AddRectFilled(win_min, win_max,
                      u32(with_alpha(theme.card_bg, theme.is_light ? 0.76f : 0.68f)), radius);
    /* Top frosted glass specular reflection gradient */
    dl->AddRectFilledMultiColor(
        ImVec2(win_min.x + radius * 0.6f, win_min.y + 1.0f),
        ImVec2(win_max.x - radius * 0.6f, win_min.y + std::min(76.0f, (win_max.y - win_min.y) * 0.22f)),
        IM_COL32(255, 255, 255, theme.is_light ? 135 : 28),
        IM_COL32(255, 255, 255, theme.is_light ? 135 : 28),
        IM_COL32(255, 255, 255, 0),
        IM_COL32(255, 255, 255, 0));
    /* Left-aligned iconic 3 colored circular traffic-light controls */
    const float tb_h = card_min.y - win_min.y;
    if (tb_h >= 20.0f) {
        const float cy = win_min.y + tb_h * 0.56f;
        const float r_dot = 6.0f;
        const ImU32 cols[3] = {
            IM_COL32(255, 95, 87, 245),
            IM_COL32(254, 188, 46, 245),
            IM_COL32(40, 200, 64, 245)
        };
        for (int d = 0; d < 3; ++d) {
            const float dx = win_min.x + 20.0f + (float)d * 20.0f;
            dl->AddCircleFilled(ImVec2(dx, cy), r_dot, cols[d], 20);
            dl->AddCircle(ImVec2(dx, cy), r_dot, IM_COL32(0, 0, 0, 48), 20, 1.0f);
        }
        dl->AddLine(ImVec2(win_min.x + 14.0f, card_min.y), ImVec2(win_max.x - 14.0f, card_min.y),
                    IM_COL32(255, 255, 255, theme.is_light ? 140 : 28), 1.0f);
    }
    const ImU32 glass_rim = theme.is_light ? IM_COL32(255, 255, 255, 235) : IM_COL32(255, 255, 255, 76);
    dl->AddRect(win_min, win_max, glass_rim, radius, 0, 1.6f);
    dl->AddRect(ImVec2(win_min.x + 1.5f, win_min.y + 1.5f),
                ImVec2(win_max.x - 1.5f, win_max.y - 1.5f),
                u32(with_alpha(theme.accent2, 0.22f)), radius - 1.5f, 0, 1.0f);
}

/* Bake the static backdrop ONCE per (w, h, card_h, theme_idx, style_idx) into an opaque
 * render-target texture, replacing full-screen CPU overdraw with a single opaque memcpy blit! */
class GlassFrameCache {
public:
    ~GlassFrameCache() { reset(); }
    void reset() {
        if (tex_) {
            SDL_DestroyTexture(tex_);
            tex_ = nullptr;
        }
        w_ = 0;
        h_ = 0;
        card_h_ = 0;
        theme_idx_ = -1;
        style_idx_ = -1;
    }

    bool blit(SDL_Renderer *renderer, const AskTheme &theme, int theme_idx,
              int w, int h, float ideal_h = 0.0f) {
        if (w <= 0 || h <= 0) return false;
        ImVec2 cmin_chk, cmax_chk;
        compute_glass_card_bounds(ImVec2(0.0f, 0.0f), ImVec2((float)w, (float)h),
                                  cmin_chk, cmax_chk, ideal_h);
        const int want_ch = (int)std::lroundf(cmax_chk.y - cmin_chk.y);
        if (!tex_ || w_ != w || h_ != h || card_h_ != want_ch ||
            theme_idx_ != theme_idx || style_idx_ != g_ui_style_idx) {
            if (!tex_ || w_ != w || h_ != h) {
                if (tex_) SDL_DestroyTexture(tex_);
                tex_ = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888,
                                         SDL_TEXTUREACCESS_TARGET, w, h);
                if (!tex_) {
                    w_ = h_ = card_h_ = 0;
                    theme_idx_ = style_idx_ = -1;
                    return false;
                }
                SDL_SetTextureBlendMode(tex_, SDL_BLENDMODE_NONE);
            }
            ImDrawList bg_dl(ImGui::GetDrawListSharedData());
            bg_dl._ResetForNewFrame();
            bg_dl._SetPixelDensity(1.0f);
            bg_dl.PushClipRect(ImVec2(0.0f, 0.0f), ImVec2((float)w, (float)h), false);
            bg_dl.PushTexture(ImGui::GetIO().Fonts->TexRef);
            ImVec2 cmin, cmax;
            draw_glass_frame(&bg_dl, ImVec2(0.0f, 0.0f), ImVec2((float)w, (float)h),
                             theme, cmin, cmax, ideal_h);

            ImDrawData dd;
            dd.Valid = true;
            dd.CmdLists.push_back(&bg_dl);
            dd.CmdListsCount = 1;
            dd.TotalIdxCount = bg_dl.IdxBuffer.Size;
            dd.TotalVtxCount = bg_dl.VtxBuffer.Size;
            dd.DisplayPos = ImVec2(0.0f, 0.0f);
            dd.DisplaySize = ImVec2((float)w, (float)h);
            dd.FramebufferScale = ImVec2(1.0f, 1.0f);
            dd.Textures = &ImGui::GetPlatformIO().Textures;

            if (!SDL_SetRenderTarget(renderer, tex_)) {
                reset();
                return false;
            }
            SDL_SetRenderDrawColorFloat(renderer, theme.bg_bot.x, theme.bg_bot.y, theme.bg_bot.z, 1.0f);
            SDL_RenderClear(renderer);
            ImGui_ImplSDLRenderer3_RenderDrawData(&dd, renderer);
            SDL_SetRenderTarget(renderer, nullptr);

            w_ = w;
            h_ = h;
            card_h_ = want_ch;
            theme_idx_ = theme_idx;
            style_idx_ = g_ui_style_idx;
        }
        return SDL_RenderTexture(renderer, tex_, nullptr, nullptr);
    }

private:
    SDL_Texture *tex_ = nullptr;
    int w_ = 0;
    int h_ = 0;
    int card_h_ = 0;
    int theme_idx_ = -1;
    int style_idx_ = -1;
};

/* Style-aware keycap / legend badge */
static float draw_keycap(ImDrawList *dl, ImFont *font, float font_sz,
                         ImVec2 pos, const char *label, const AskTheme &theme,
                         bool highlighted = false)
{
    const ImVec2 tsz = font->CalcTextSizeA(font_sz, FLT_MAX, 0.0f, label);
    const float pad_x = std::max(font_sz * 0.42f, 6.0f);
    const float h = font_sz * 1.42f;
    const float w = std::max(h, tsz.x + pad_x * 2.0f);
    const ImVec2 p0 = pos;
    const ImVec2 p1(pos.x + w, pos.y + h);
    const ImVec4 fg = highlighted ? theme.accent : theme.text_muted;

    if (style_is_editorial(g_ui_style)) {
        /* Clean editorial typographic shortcut — zero box chrome */
        dl->AddText(font, font_sz, ImVec2(p0.x + pad_x * 0.5f, p0.y + (h - tsz.y) * 0.5f),
                    u32(highlighted ? theme.accent : theme.heading), label);
        return w;
    }
    if (style_is_beveled(g_ui_style)) {
        const float r = (g_ui_style == UiStyle::Platinum) ? 3.0f : 0.0f;
        dl->AddRectFilled(p0, p1, u32(highlighted ? with_alpha(theme.accent, 0.28f) : theme.surface), r);
        draw_bevel_3d(dl, p0, p1, true, theme.is_light, 1.5f);
        dl->AddRect(p0, p1, IM_COL32(0, 0, 0, theme.is_light ? 130 : 210), r, 0, 1.0f);
        dl->AddText(font, font_sz, ImVec2(p0.x + (w - tsz.x) * 0.5f, p0.y + (h - tsz.y) * 0.5f), u32(fg), label);
        return w;
    }
    if (g_ui_style == UiStyle::Brutal) {
        dl->AddRectFilled(ImVec2(p0.x + 2.0f, p0.y + 2.0f), ImVec2(p1.x + 2.0f, p1.y + 2.0f), IM_COL32(0, 0, 0, 245), 0.0f);
        dl->AddRectFilled(p0, p1, u32(highlighted ? theme.accent : (theme.is_light ? rgb_hex(0xFFFFFF) : theme.surface)), 0.0f);
        dl->AddRect(p0, p1, IM_COL32(0, 0, 0, 255), 0.0f, 0, 2.0f);
        dl->AddText(font, font_sz, ImVec2(p0.x + (w - tsz.x) * 0.5f, p0.y + (h - tsz.y) * 0.5f),
                    u32(highlighted ? theme.accent_text : theme.text), label);
        return w;
    }
    if (g_ui_style == UiStyle::Eink || g_ui_style == UiStyle::Gem) {
        const ImU32 ink = theme.is_light ? IM_COL32(12, 12, 12, 255) : IM_COL32(236, 240, 246, 255);
        dl->AddRectFilled(p0, p1, u32(highlighted ? (theme.is_light ? rgb_hex(0x111111) : rgb_hex(0xECEFF4))
                                                  : (theme.is_light ? rgb_hex(0xFFFFFF) : rgb_hex(0x14171E))), 0.0f);
        dl->AddRect(p0, p1, ink, 0.0f, 0, 1.4f);
        dl->AddText(font, font_sz, ImVec2(p0.x + (w - tsz.x) * 0.5f, p0.y + (h - tsz.y) * 0.5f),
                    u32(highlighted ? (theme.is_light ? rgb_hex(0xFFFFFF) : rgb_hex(0x0E1014)) : theme.text), label);
        return w;
    }
    if (g_ui_style == UiStyle::Blueprint || g_ui_style == UiStyle::Scope) {
        const ImVec4 rim = (g_ui_style == UiStyle::Blueprint)
                               ? (theme.is_light ? rgb_hex(0x1D4E89) : rgb_hex(0x90CDF4))
                               : (theme.is_light ? rgb_hex(0x15803D) : rgb_hex(0x4ADE80));
        dl->AddRectFilled(p0, p1, u32(highlighted ? with_alpha(rim, 0.24f) : with_alpha(theme.well_bg, 0.85f)), 0.0f);
        dl->AddRect(p0, p1, u32(rim), 0.0f, 0, 1.1f);
        dl->AddText(font, font_sz, ImVec2(p0.x + (w - tsz.x) * 0.5f, p0.y + (h - tsz.y) * 0.5f),
                    u32(highlighted ? rim : theme.text), label);
        return w;
    }
    if (g_ui_style == UiStyle::Lcars) {
        const float r = h * 0.5f;
        dl->AddRectFilled(p0, p1, u32(highlighted ? rgb_hex(0xFF9900) : with_alpha(rgb_hex(0xCC99CC), 0.28f)), r);
        dl->AddText(font, font_sz, ImVec2(p0.x + (w - tsz.x) * 0.5f, p0.y + (h - tsz.y) * 0.5f),
                    u32(highlighted ? rgb_hex(0x000000) : theme.text), label);
        return w;
    }
    if (g_ui_style == UiStyle::Neon) {
        const ImVec4 rim = highlighted ? theme.accent2 : with_alpha(theme.accent, 0.72f);
        const ImVec4 fill = theme.is_light ? with_alpha(rgb_hex(0xF5FAFF), 0.95f)
                                           : with_alpha(rgb_hex(0x060C1A), 0.92f);
        draw_chamfer_poly(dl, p0, p1, 4.0f, u32(fill), u32(rim), 1.1f);
        dl->AddText(font, font_sz, ImVec2(p0.x + (w - tsz.x) * 0.5f, p0.y + (h - tsz.y) * 0.5f),
                    u32(highlighted ? theme.accent2 : theme.text), label);
        return w;
    }

    if (g_ui_style == UiStyle::Omarchy) {
        const ImVec4 om_c1 = theme.is_light ? rgb_hex(0xD20F39) : rgb_hex(0xF7768E);
        const ImVec4 bg = highlighted ? with_alpha(om_c1, theme.is_light ? 0.18f : 0.22f)
                                      : (theme.is_light ? rgb_hex(0xE6E0EE) : rgb_hex(0x221E33));
        const ImVec4 bd = highlighted ? om_c1 : (theme.is_light ? rgb_hex(0xB3A5C9) : rgb_hex(0x493D66));
        dl->AddRectFilled(p0, p1, u32(bg), 0.0f);
        dl->AddRect(p0, p1, u32(bd), 0.0f, 0, highlighted ? 1.4f : 1.0f);
        dl->AddText(font, font_sz, ImVec2(p0.x + (w - tsz.x) * 0.5f, p0.y + (h - tsz.y) * 0.5f),
                    u32(highlighted ? om_c1 : theme.text_muted), label);
        return w;
    }
    const float r = (g_ui_style == UiStyle::Mica || g_ui_style == UiStyle::Teenage)
                        ? 4.0f : clampf(h * 0.28f, 4.0f, 7.0f);
    if (g_ui_style == UiStyle::Aqua || g_ui_style == UiStyle::Teenage) {
        dl->AddRectFilled(ImVec2(p0.x, p0.y + 1.5f), ImVec2(p1.x, p1.y + 1.5f),
                          theme.is_light ? IM_COL32(15, 23, 42, 34) : IM_COL32(0, 0, 0, 95), r);
    }
    const ImVec4 bg = highlighted ? with_alpha(g_ui_style == UiStyle::Teenage ? rgb_hex(0xFF5500) : theme.accent, 0.24f) : theme.keycap_bg;
    const ImVec4 bd = highlighted ? with_alpha(g_ui_style == UiStyle::Teenage ? rgb_hex(0xFF5500) : theme.accent, 0.78f) : theme.keycap_border;
    dl->AddRectFilled(p0, p1, u32(bg), r);
    dl->AddRect(p0, p1, u32(bd), r, 0, 1.0f);
    dl->AddText(font, font_sz, ImVec2(p0.x + (w - tsz.x) * 0.5f, p0.y + (h - tsz.y) * 0.5f), u32(fg), label);
    return w;
}

/* Style-aware status badge */
static float draw_pill_badge(ImDrawList *dl, ImFont *font, float font_sz,
                             ImVec2 pos, const char *text, ImVec4 bg, ImVec4 border, ImVec4 fg)
{
    const ImVec2 tsz = font->CalcTextSizeA(font_sz, FLT_MAX, 0.0f, text);
    const float pad_x = font_sz * 0.58f;
    const float h = font_sz * 1.48f;
    const float w = tsz.x + pad_x * 2.0f;
    const ImVec2 p1(pos.x + w, pos.y + h);

    if (style_is_editorial(g_ui_style)) {
        dl->AddText(font, font_sz, ImVec2(pos.x + pad_x, pos.y + (h - tsz.y) * 0.5f), u32(fg), text);
        return w;
    }
    if (style_is_beveled(g_ui_style)) {
        dl->AddRectFilled(pos, p1, u32(bg), 0.0f);
        draw_bevel_3d(dl, pos, p1, false, false, 1.4f);
        dl->AddText(font, font_sz, ImVec2(pos.x + pad_x, pos.y + (h - tsz.y) * 0.5f), u32(fg), text);
        return w;
    }
    if (g_ui_style == UiStyle::Brutal) {
        dl->AddRectFilled(ImVec2(pos.x + 2.5f, pos.y + 2.5f), ImVec2(p1.x + 2.5f, p1.y + 2.5f), IM_COL32(0, 0, 0, 240), 0.0f);
        dl->AddRectFilled(pos, p1, u32(bg), 0.0f);
        dl->AddRect(pos, p1, IM_COL32(0, 0, 0, 255), 0.0f, 0, 2.0f);
        dl->AddText(font, font_sz, ImVec2(pos.x + pad_x, pos.y + (h - tsz.y) * 0.5f), u32(fg), text);
        return w;
    }
    if (g_ui_style == UiStyle::Eink || g_ui_style == UiStyle::Gem ||
        g_ui_style == UiStyle::Blueprint || g_ui_style == UiStyle::Scope ||
        g_ui_style == UiStyle::Omarchy) {
        dl->AddRectFilled(pos, p1, u32(bg), 0.0f);
        dl->AddRect(pos, p1, u32((border.w > 0.05f) ? border : fg), 0.0f, 0, 1.3f);
        dl->AddText(font, font_sz, ImVec2(pos.x + pad_x, pos.y + (h - tsz.y) * 0.5f), u32(fg), text);
        return w;
    }
    if (g_ui_style == UiStyle::Neon) {
        const ImVec4 rim = (border.w > 0.05f) ? border : fg;
        const ImVec4 fill = (bg.x + bg.y + bg.z > 1.8f) ? with_alpha(rgb_hex(0xF5FAFF), 0.94f)
                                                        : with_alpha(rgb_hex(0x060C1A), 0.90f);
        draw_chamfer_poly(dl, pos, p1, 5.0f, u32(fill), u32(rim), 1.2f);
        dl->AddText(font, font_sz, ImVec2(pos.x + pad_x, pos.y + (h - tsz.y) * 0.5f), u32(fg), text);
        return w;
    }
    const float r = (g_ui_style == UiStyle::Mica || g_ui_style == UiStyle::Teenage || g_ui_style == UiStyle::Omarchy)
                        ? 5.0f : (h * 0.5f);
    dl->AddRectFilled(pos, p1, u32(bg), r);
    if (border.w > 0.01f) {
        dl->AddRect(pos, p1, u32(border), r, 0, 1.0f);
    }
    dl->AddText(font, font_sz, ImVec2(pos.x + pad_x, pos.y + (h - tsz.y) * 0.5f), u32(fg), text);
    return w;
}

/* Style-aware progress bar & primary action button renderer */
static void draw_liquid_bar(ImDrawList *dl, ImVec2 p0, ImVec2 p1, float frac,
                            ImVec4 col_l, ImVec4 col_r, const AskTheme &theme,
                            float now_sec, bool active, bool draw_track)
{
    frac = clampf(frac, 0.0f, 1.0f);
    const float w = p1.x - p0.x;
    const float h = p1.y - p0.y;
    if (w <= 2.0f || h <= 2.0f) return;

    if (g_ui_style == UiStyle::Brutal) {
        if (!draw_track) {
            dl->AddRectFilled(ImVec2(p0.x + 4.0f, p0.y + 4.0f), ImVec2(p1.x + 4.0f, p1.y + 4.0f), IM_COL32(0, 0, 0, 255), 0.0f);
            dl->AddRectFilled(p0, p1, u32(col_l), 0.0f);
            dl->AddRect(p0, p1, IM_COL32(0, 0, 0, 255), 0.0f, 0, 2.5f);
            return;
        }
        dl->AddRectFilled(ImVec2(p0.x + 3.0f, p0.y + 3.0f), ImVec2(p1.x + 3.0f, p1.y + 3.0f), IM_COL32(0, 0, 0, 240), 0.0f);
        dl->AddRectFilled(p0, p1, u32(theme.is_light ? rgb_hex(0xFFFFFF) : theme.well_bg), 0.0f);
        if (frac > 0.002f) {
            dl->AddRectFilled(ImVec2(p0.x + 2.0f, p0.y + 2.0f),
                              ImVec2(p0.x + 2.0f + std::max(0.0f, (w - 4.0f) * frac), p1.y - 2.0f), u32(col_l), 0.0f);
        }
        dl->AddRect(p0, p1, IM_COL32(0, 0, 0, 255), 0.0f, 0, 2.4f);
        return;
    }

    if (g_ui_style == UiStyle::Gem || g_ui_style == UiStyle::Eink) {
        const ImU32 ink = theme.is_light ? IM_COL32(12, 12, 12, 255) : IM_COL32(236, 240, 246, 255);
        const ImVec4 fill_c = (g_ui_style == UiStyle::Eink)
                                  ? (theme.is_light ? rgb_hex(0x141414) : rgb_hex(0xECF0F6))
                                  : col_l;
        if (!draw_track) {
            /* Signature Atari ST GEM / System 1 double-outlined DEFAULT pushbutton! */
            dl->AddRect(ImVec2(p0.x - 3.5f, p0.y - 3.5f), ImVec2(p1.x + 3.5f, p1.y + 3.5f), ink, 0.0f, 0, 2.4f);
            dl->AddRectFilled(p0, p1, u32(fill_c), 0.0f);
            dl->AddRect(p0, p1, ink, 0.0f, 0, 1.5f);
            return;
        }
        dl->AddRectFilled(p0, p1, u32(theme.is_light ? rgb_hex(0xFFFFFF) : rgb_hex(0x101318)), 0.0f);
        if (frac > 0.002f) {
            const float fx1 = p0.x + 2.0f + std::max(0.0f, (w - 4.0f) * frac);
            dl->AddRectFilled(ImVec2(p0.x + 2.0f, p0.y + 2.0f), ImVec2(fx1, p1.y - 2.0f), u32(fill_c), 0.0f);
            draw_stipple_rect(dl, ImVec2(p0.x + 2.0f, p0.y + 2.0f), ImVec2(fx1, p1.y - 2.0f),
                              IM_COL32(255, 255, 255, 55), 4.0f, 2.0f);
        }
        dl->AddRect(p0, p1, ink, 0.0f, 0, 2.0f);
        return;
    }

    if (g_ui_style == UiStyle::Lcars) {
        const float r = h * 0.5f;
        if (!draw_track) {
            dl->AddRectFilled(p0, p1, u32(rgb_hex(0xFF9900)), r);
            return;
        }
        dl->AddRectFilled(p0, p1, u32(theme.well_bg), r);
        const float seg_w = 14.0f, gap = 3.0f;
        const float fx1 = p0.x + w * frac;
        int idx = 0;
        for (float sx = p0.x + 2.0f; sx + 4.0f < fx1; sx += seg_w + gap, ++idx) {
            const float ex = std::min(fx1, sx + seg_w);
            const ImVec4 c = (idx % 3 == 0) ? rgb_hex(0xFF9900) : ((idx % 3 == 1) ? rgb_hex(0xCC99CC) : rgb_hex(0x99CCFF));
            dl->AddRectFilled(ImVec2(sx, p0.y + 2.0f), ImVec2(ex, p1.y - 2.0f), u32(c), 3.0f);
        }
        return;
    }

    if (g_ui_style == UiStyle::Teenage) {
        if (!draw_track) {
            dl->AddRectFilled(ImVec2(p0.x, p0.y + 2.0f), ImVec2(p1.x, p1.y + 2.0f), IM_COL32(0, 0, 0, 115), 5.0f);
            dl->AddRectFilled(p0, p1, u32(rgb_hex(0xFF5500)), 5.0f);
            dl->AddLine(ImVec2(p0.x + 4.0f, p0.y + 1.2f), ImVec2(p1.x - 4.0f, p0.y + 1.2f), IM_COL32(255, 255, 255, 110), 1.2f);
            return;
        }
        dl->AddRectFilled(p0, p1, u32(theme.is_light ? rgb_hex(0xD7D5CE) : rgb_hex(0x141519)), 3.0f);
        const float fx1 = p0.x + w * frac;
        if (fx1 > p0.x + 2.0f) {
            dl->AddRectFilled(ImVec2(p0.x + 2.0f, p0.y + 2.0f), ImVec2(fx1, p1.y - 2.0f), u32(rgb_hex(0xFF5500)), 2.0f);
        }
        for (float tx = p0.x + 12.0f; tx < p1.x - 4.0f; tx += 12.0f) {
            dl->AddLine(ImVec2(tx, p0.y + 1.0f), ImVec2(tx, p1.y - 1.0f), IM_COL32(0, 0, 0, 55), 1.0f);
        }
        return;
    }

    if (g_ui_style == UiStyle::Win95) {
        if (!draw_track) {
            dl->AddRectFilled(p0, p1, u32(col_l), 0.0f);
            draw_bevel_3d(dl, p0, p1, true, theme.is_light, 2.0f);
            dl->AddRect(p0, p1, IM_COL32(0, 0, 0, 240), 0.0f, 0, 1.2f);
            /* Classic Win95 inner dotted focus rectangle */
            draw_dotted_rect(dl, ImVec2(p0.x + 4.0f, p0.y + 4.0f), ImVec2(p1.x - 4.0f, p1.y - 4.0f),
                             IM_COL32(255, 255, 255, 200), 4.0f);
            return;
        }
        /* Classic Win95 sunken trough + chunky segmented blue blocks */
        dl->AddRectFilled(p0, p1, u32(theme.well_bg), 0.0f);
        draw_bevel_3d(dl, p0, p1, false, theme.is_light, 1.8f);
        const float fx1 = p0.x + 3.0f + std::max(0.0f, (w - 6.0f) * frac);
        for (float sx = p0.x + 3.0f; sx + 4.0f < fx1; sx += 11.0f) {
            dl->AddRectFilled(ImVec2(sx, p0.y + 3.0f), ImVec2(std::min(fx1, sx + 8.0f), p1.y - 3.0f), u32(col_l), 0.0f);
        }
        return;
    }

    if (g_ui_style == UiStyle::Beos || g_ui_style == UiStyle::Sgi ||
        g_ui_style == UiStyle::Motif || g_ui_style == UiStyle::Amiga) {
        if (!draw_track) {
            dl->AddRectFilled(p0, p1, u32(col_l), 0.0f);
            draw_bevel_3d(dl, p0, p1, true, theme.is_light, 2.2f);
            dl->AddRect(p0, p1, IM_COL32(0, 0, 0, 230), 0.0f, 0, 1.2f);
            return;
        }
        dl->AddRectFilled(p0, p1, u32(theme.well_bg), 0.0f);
        draw_bevel_3d(dl, p0, p1, false, theme.is_light, 1.8f);
        const float iw = std::max(0.0f, (w - 4.0f) * frac);
        if (iw > 2.0f) {
            dl->AddRectFilled(ImVec2(p0.x + 2.0f, p0.y + 2.0f), ImVec2(p0.x + 2.0f + iw, p1.y - 2.0f), u32(col_l), 0.0f);
        }
        return;
    }

    if (g_ui_style == UiStyle::Blueprint || g_ui_style == UiStyle::Scope) {
        const ImVec4 rim = (g_ui_style == UiStyle::Blueprint)
                               ? (theme.is_light ? rgb_hex(0x1D4E89) : rgb_hex(0x90CDF4))
                               : (theme.is_light ? rgb_hex(0x15803D) : rgb_hex(0x4ADE80));
        const ImVec4 btn_c = (g_ui_style == UiStyle::Scope)
                                 ? (theme.is_light ? rgb_hex(0x15803D) : rgb_hex(0x4ADE80))
                                 : col_l;
        if (!draw_track) {
            dl->AddRectFilled(p0, p1, u32(btn_c), 0.0f);
            dl->AddRect(p0, p1, u32(with_alpha(rim, 0.30f)), 0.0f, 0, 4.0f);
            dl->AddRect(p0, p1, u32(rim), 0.0f, 0, 1.5f);
            return;
        }
        dl->AddRectFilled(p0, p1, u32(with_alpha(theme.well_bg, 0.85f)), 0.0f);
        if (frac > 0.002f) {
            const float fx1 = p0.x + 2.0f + std::max(0.0f, (w - 4.0f) * frac);
            dl->PushClipRect(ImVec2(p0.x + 2.0f, p0.y + 2.0f), ImVec2(fx1, p1.y - 2.0f), true);
            dl->AddRectFilled(ImVec2(p0.x + 2.0f, p0.y + 2.0f), ImVec2(fx1, p1.y - 2.0f), u32(with_alpha(rim, 0.40f)));
            for (float sx = p0.x - h; sx < fx1 + h; sx += 10.0f) {
                dl->AddLine(ImVec2(sx, p1.y), ImVec2(sx + h, p0.y), u32(rim), 1.3f);
            }
            dl->PopClipRect();
        }
        dl->AddRect(p0, p1, u32(rim), 0.0f, 0, 1.3f);
        return;
    }

    if (g_ui_style == UiStyle::Omarchy) {
        const ImVec4 om_c1 = theme.is_light ? rgb_hex(0xD20F39) : rgb_hex(0xF7768E);
        const ImVec4 om_c2 = theme.is_light ? rgb_hex(0x8839EF) : rgb_hex(0xBB9AF7);
        if (!draw_track) {
            dl->AddRectFilledMultiColor(p0, p1, u32(om_c1), u32(om_c2), u32(om_c2), u32(om_c1));
            dl->AddRect(p0, p1, u32(with_alpha(rgb_hex(0xFFFFFF), 0.30f)), 0.0f, 0, 1.0f);
            return;
        }
        const float cy = (p0.y + p1.y) * 0.5f;
        const float th = std::min(h, 5.0f);
        dl->AddRectFilled(ImVec2(p0.x, cy - th * 0.5f), ImVec2(p1.x, cy + th * 0.5f),
                          u32(theme.is_light ? rgb_hex(0xC6BDD6) : rgb_hex(0x332B4A)), 0.0f);
        if (frac > 0.002f) {
            const float fx1 = std::min(p1.x, p0.x + std::max(th, w * frac));
            dl->AddRectFilledMultiColor(ImVec2(p0.x, cy - th * 0.5f), ImVec2(fx1, cy + th * 0.5f),
                                        u32(om_c1), u32(om_c2), u32(om_c2), u32(om_c1));
        }
        return;
    }

    if (g_ui_style == UiStyle::Platinum) {
        if (!draw_track) {
            /* Legendary Platinum double-ringed default pushbutton! */
            const ImVec2 o0(p0.x - 3.5f, p0.y - 3.5f);
            const ImVec2 o1(p1.x + 3.5f, p1.y + 3.5f);
            dl->AddRect(o0, o1, u32(theme.is_light ? rgb_hex(0x2D3748) : rgb_hex(0x94A3B8)), 7.0f, 0, 2.2f);
            dl->AddRectFilled(p0, p1, u32(col_l), 4.0f);
            dl->AddLine(ImVec2(p0.x + 3.0f, p0.y + 1.5f), ImVec2(p1.x - 3.0f, p0.y + 1.5f),
                        IM_COL32(255, 255, 255, 165), 1.5f);
            dl->AddLine(ImVec2(p0.x + 3.0f, p1.y - 1.5f), ImVec2(p1.x - 3.0f, p1.y - 1.5f),
                        IM_COL32(0, 0, 0, 110), 1.5f);
            dl->AddRect(p0, p1, IM_COL32(18, 22, 28, 225), 4.0f, 0, 1.2f);
            return;
        }
        /* Sunken 3D Platinum trough + diagonal barber-pole striped progress bar */
        dl->AddRectFilled(p0, p1, u32(theme.well_bg), 0.0f);
        draw_bevel_3d(dl, p0, p1, false, theme.is_light, 1.8f);
        const float fx1 = p0.x + 2.0f + std::max(0.0f, (w - 4.0f) * frac);
        if (fx1 > p0.x + 4.0f) {
            dl->PushClipRect(ImVec2(p0.x + 2.0f, p0.y + 2.0f), ImVec2(fx1, p1.y - 2.0f), true);
            dl->AddRectFilled(ImVec2(p0.x + 2.0f, p0.y + 2.0f), ImVec2(fx1, p1.y - 2.0f), u32(col_l));
            const float phase = active ? std::fmod(now_sec * 36.0f, 16.0f) : 0.0f;
            for (float sx = p0.x - h + phase; sx < fx1 + h; sx += 16.0f) {
                dl->AddLine(ImVec2(sx, p1.y), ImVec2(sx + h * 0.8f, p0.y),
                            IM_COL32(255, 255, 255, 72), 4.0f);
            }
            dl->PopClipRect();
        }
        return;
    }

    if (g_ui_style == UiStyle::Cube) {
        if (!draw_track) {
            /* Sharp 0px chiseled workstation pushbutton + tiny corner return-key glyph */
            dl->AddRectFilled(ImVec2(p0.x + 2.0f, p0.y + 2.0f), ImVec2(p1.x + 2.0f, p1.y + 2.0f),
                              IM_COL32(0, 0, 0, 130), 0.0f);
            dl->AddRectFilled(p0, p1, u32(col_l), 0.0f);
            draw_bevel_3d(dl, p0, p1, true, theme.is_light, 2.2f);
            dl->AddRect(p0, p1, IM_COL32(0, 0, 0, 240), 0.0f, 0, 1.2f);
            /* Tiny classic return-key arrow on the right edge */
            if (w >= 90.0f) {
                const float rx = p1.x - 11.0f;
                const float cy = (p0.y + p1.y) * 0.5f;
                ImVec2 ret[3] = { ImVec2(rx, cy - 4.0f), ImVec2(rx, cy + 2.5f), ImVec2(rx - 6.0f, cy + 2.5f) };
                dl->AddPolyline(ret, 3, u32(with_alpha(theme.accent_text, 0.72f)), ImDrawFlags_None, 1.4f);
            }
            return;
        }
        /* Sunken 0px chiseled trough + solid workstation progress bar */
        dl->AddRectFilled(p0, p1, u32(theme.well_bg), 0.0f);
        draw_bevel_3d(dl, p0, p1, false, theme.is_light, 2.0f);
        const float inner_w = std::max(0.0f, (w - 6.0f) * frac);
        if (inner_w > 2.0f) {
            dl->AddRectFilled(ImVec2(p0.x + 3.0f, p0.y + 3.0f),
                              ImVec2(p0.x + 3.0f + inner_w, p1.y - 3.0f), u32(col_l), 0.0f);
        }
        return;
    }

    if (g_ui_style == UiStyle::Neon) {
        if (!draw_track) {
            draw_chamfer_poly(dl, p0, p1, 8.0f, u32(with_alpha(col_l, 0.90f)),
                              u32(with_alpha(col_r, 0.30f)), 5.0f);
            draw_chamfer_poly(dl, p0, p1, 8.0f, 0, u32(col_r), 1.6f);
            return;
        }
        const ImVec4 trk = theme.is_light ? rgb_hex(0xE8F1FA) : rgb_hex(0x040814);
        draw_chamfer_poly(dl, p0, p1, 5.0f, u32(trk), u32(with_alpha(col_r, 0.65f)), 1.2f);
        if (frac > 0.002f) {
            const float fx1 = p0.x + std::max(8.0f, w * frac);
            dl->AddRectFilledMultiColor(ImVec2(p0.x + 2.0f, p0.y + 2.0f), ImVec2(fx1 - 2.0f, p1.y - 2.0f),
                                        u32(col_l), u32(col_r), u32(col_r), u32(col_l));
            const ImU32 cut = theme.is_light ? IM_COL32(232, 241, 250, 180) : IM_COL32(4, 8, 20, 145);
            for (float sx = p0.x + 14.0f; sx < fx1 - 4.0f; sx += 14.0f) {
                dl->AddLine(ImVec2(sx, p1.y - 2.0f), ImVec2(sx + 5.0f, p0.y + 2.0f), cut, 1.5f);
            }
            if (active && frac < 0.995f) {
                dl->AddCircleFilled(ImVec2(fx1 - 2.0f, (p0.y + p1.y) * 0.5f), h * 0.85f,
                                    u32(with_alpha(col_r, 0.32f)), 20);
            }
        }
        return;
    }

    if (style_is_editorial(g_ui_style)) {
        if (!draw_track) {
            dl->AddRectFilled(p0, p1, u32(col_l), 4.0f);
            return;
        }
        const float cy = (p0.y + p1.y) * 0.5f;
        const float th = 4.0f;
        dl->AddRectFilled(ImVec2(p0.x, cy - th * 0.5f), ImVec2(p1.x, cy + th * 0.5f),
                          u32(with_alpha(theme.border, 0.55f)), 2.0f);
        if (frac > 0.002f) {
            dl->AddRectFilled(ImVec2(p0.x, cy - th * 0.5f), ImVec2(p0.x + w * frac, cy + th * 0.5f),
                              u32(col_l), 2.0f);
        }
        return;
    }

    if (g_ui_style == UiStyle::Mica) {
        if (!draw_track) {
            /* Fluent primary button: 5px radius + bright 1px top rim + subtle dark bottom bevel */
            dl->AddRectFilled(p0, p1, u32(col_l), 5.0f);
            dl->AddLine(ImVec2(p0.x + 4.0f, p0.y + 1.0f), ImVec2(p1.x - 4.0f, p0.y + 1.0f),
                        IM_COL32(255, 255, 255, 78), 1.0f);
            dl->AddLine(ImVec2(p0.x + 4.0f, p1.y - 1.0f), ImVec2(p1.x - 4.0f, p1.y - 1.0f),
                        IM_COL32(0, 0, 0, 72), 1.2f);
            return;
        }
        /* Fluent thin 4px rail progress track */
        const float cy = (p0.y + p1.y) * 0.5f;
        const float th = std::min(h, 5.0f);
        dl->AddRectFilled(ImVec2(p0.x, cy - th * 0.5f), ImVec2(p1.x, cy + th * 0.5f),
                          u32(with_alpha(theme.border, 0.85f)), th * 0.5f);
        if (frac > 0.002f) {
            const float fx1 = std::min(p1.x, p0.x + std::max(th, w * frac));
            dl->AddRectFilled(ImVec2(p0.x, cy - th * 0.5f), ImVec2(fx1, cy + th * 0.5f),
                              u32(col_l), th * 0.5f);
        }
        return;
    }

    /* Aqua: liquid-gradient pill bar with shimmer */
    const float r = h * 0.5f;
    const float cy = (p0.y + p1.y) * 0.5f;
    if (draw_track) {
        dl->AddRectFilled(p0, p1, u32(theme.well_bg), r);
        dl->AddRect(p0, p1, u32(with_alpha(theme.border, 0.85f)), r, 0, 1.0f);
    }
    if (frac <= 0.002f) return;

    const float fill_w = std::max(h, w * frac);
    const float fill_x1 = std::min(p1.x, p0.x + fill_w);
    const float actual_w = fill_x1 - p0.x;
    const float fr = std::min(r, actual_w * 0.5f);
    const float end_u = clampf(actual_w / std::max(1.0f, w), 0.0f, 1.0f);
    const ImVec4 c_end = lerp_col(col_l, col_r, end_u);

    if (actual_w <= h + 1.0f) {
        dl->AddRectFilled(p0, ImVec2(fill_x1, p1.y), u32(col_l), fr);
    } else {
        const float mid_x0 = p0.x + fr;
        const float mid_x1 = fill_x1 - fr;
        dl->AddCircleFilled(ImVec2(mid_x0, cy), fr, u32(col_l), 36);
        dl->AddCircleFilled(ImVec2(mid_x1, cy), fr, u32(c_end), 36);
        dl->AddRectFilledMultiColor(ImVec2(mid_x0, p0.y), ImVec2(mid_x1, p1.y),
                                    u32(col_l), u32(c_end), u32(c_end), u32(col_l));
        if (draw_track) {
            dl->AddRectFilledMultiColor(ImVec2(mid_x0, p0.y + 1.0f), ImVec2(mid_x1, cy),
                                        IM_COL32(255, 255, 255, 42), IM_COL32(255, 255, 255, 42),
                                        IM_COL32(255, 255, 255, 0),  IM_COL32(255, 255, 255, 0));
        }
        if (active && (mid_x1 - mid_x0) > 12.0f) {
            const float shim_u = std::fmod(now_sec * 0.62f, 1.6f) - 0.30f;
            const float sx = p0.x + shim_u * w;
            const float sw = std::max(36.0f, w * 0.14f);
            dl->PushClipRect(ImVec2(mid_x0, p0.y), ImVec2(mid_x1, p1.y), true);
            dl->AddRectFilledMultiColor(ImVec2(sx - sw, p0.y), ImVec2(sx, p1.y),
                                        IM_COL32(255, 255, 255, 0), IM_COL32(255, 255, 255, 62),
                                        IM_COL32(255, 255, 255, 62), IM_COL32(255, 255, 255, 0));
            dl->AddRectFilledMultiColor(ImVec2(sx, p0.y), ImVec2(sx + sw, p1.y),
                                        IM_COL32(255, 255, 255, 62), IM_COL32(255, 255, 255, 0),
                                        IM_COL32(255, 255, 255, 0), IM_COL32(255, 255, 255, 62));
            dl->PopClipRect();
        }
    }
    if (active && frac > 0.01f && frac < 0.995f) {
        const ImVec2 tip(fill_x1 - fr * 0.55f, cy);
        dl->AddCircleFilled(tip, r * 1.45f, u32(with_alpha(c_end, 0.22f)), 24);
        dl->AddCircleFilled(tip, r * 0.72f, IM_COL32(255, 255, 255, 130), 20);
    }
}

/* Style-aware sliding indeterminate bar */
static void draw_comet_bar(ImDrawList *dl, ImVec2 p0, ImVec2 p1,
                           ImVec4 col_l, ImVec4 col_r, const AskTheme &theme,
                           float now_sec)
{
    const float w = p1.x - p0.x;
    const float h = p1.y - p0.y;
    if (w <= 2.0f || h <= 2.0f) {
        return;
    }
    const float comet_w = clampf(w * 0.28f, std::min(w * 0.5f, h * 2.4f), std::min(w * 0.7f, 220.0f));
    const float travel = std::max(0.0f, w - comet_w);
    const float ang = now_sec * 2.4f;
    const float u = 0.5f - 0.5f * std::cos(ang);
    const bool moving_right = (std::sin(ang) >= 0.0f);
    const float cx0 = p0.x + u * travel;
    const float cx1 = cx0 + comet_w;

    if (style_is_beveled(g_ui_style) || g_ui_style == UiStyle::Brutal ||
        g_ui_style == UiStyle::Eink || g_ui_style == UiStyle::Gem) {
        dl->AddRectFilled(p0, p1, u32(theme.well_bg), 0.0f);
        if (style_is_beveled(g_ui_style)) {
            draw_bevel_3d(dl, p0, p1, false, theme.is_light, 1.8f);
        } else {
            dl->AddRect(p0, p1, theme.is_light ? IM_COL32(0, 0, 0, 255) : IM_COL32(236, 240, 246, 255), 0.0f, 0, 1.8f);
        }
        const float seg_w = std::max(8.0f, h * 0.65f);
        const float seg_gap = 3.0f;
        for (float sx = std::max(p0.x + 3.0f, cx0); sx + 4.0f < std::min(p1.x - 3.0f, cx1); sx += seg_w + seg_gap) {
            const float ex = std::min(std::min(p1.x - 3.0f, cx1), sx + seg_w);
            dl->AddRectFilled(ImVec2(sx, p0.y + 3.0f), ImVec2(ex, p1.y - 3.0f), u32(col_l), 0.0f);
        }
        return;
    }
    if (g_ui_style == UiStyle::Neon || g_ui_style == UiStyle::Blueprint || g_ui_style == UiStyle::Scope) {
        const ImVec4 trk = theme.is_light ? rgb_hex(0xE8F1FA) : rgb_hex(0x040814);
        if (g_ui_style == UiStyle::Neon) {
            draw_chamfer_poly(dl, p0, p1, 5.0f, u32(trk), u32(with_alpha(col_r, 0.65f)), 1.2f);
        } else {
            dl->AddRectFilled(p0, p1, u32(with_alpha(theme.well_bg, 0.85f)), 0.0f);
            dl->AddRect(p0, p1, u32(with_alpha(col_r, 0.75f)), 0.0f, 0, 1.2f);
        }
        dl->AddRectFilledMultiColor(ImVec2(cx0, p0.y + 2.0f), ImVec2(cx1, p1.y - 2.0f),
                                    u32(moving_right ? col_l : col_r), u32(moving_right ? col_r : col_l),
                                    u32(moving_right ? col_r : col_l), u32(moving_right ? col_l : col_r));
        return;
    }
    if (style_is_editorial(g_ui_style) || g_ui_style == UiStyle::Mica ||
        g_ui_style == UiStyle::Omarchy || g_ui_style == UiStyle::Teenage) {
        const float cy = (p0.y + p1.y) * 0.5f;
        const float th = (g_ui_style == UiStyle::Mica || g_ui_style == UiStyle::Omarchy) ? 5.0f : 4.0f;
        dl->AddRectFilled(ImVec2(p0.x, cy - th * 0.5f), ImVec2(p1.x, cy + th * 0.5f),
                          u32(with_alpha(theme.border, 0.65f)), th * 0.5f);
        dl->AddRectFilled(ImVec2(cx0, cy - th * 0.5f), ImVec2(cx1, cy + th * 0.5f),
                          u32(g_ui_style == UiStyle::Teenage ? rgb_hex(0xFF5500) : col_l), th * 0.5f);
        return;
    }

    const float r = h * 0.5f;
    const float cy = (p0.y + p1.y) * 0.5f;

    /* Recessed glass track */
    dl->AddRectFilled(p0, p1, u32(theme.well_bg), r);
    dl->AddRect(p0, p1, u32(with_alpha(theme.border, 0.85f)), r, 0, 1.0f);

    const float fr = std::min(r, comet_w * 0.5f);
    const float mid_x0 = cx0 + fr;
    const float mid_x1 = cx1 - fr;

    const ImVec4 c_left  = moving_right ? col_l : col_r;
    const ImVec4 c_right = moving_right ? col_r : col_l;

    /* Soft trailing ambient glow clipped to track interior */
    dl->PushClipRect(ImVec2(p0.x + 1.0f, p0.y + 1.0f), ImVec2(p1.x - 1.0f, p1.y - 1.0f), true);
    const float glow_pad = std::max(28.0f, comet_w * 0.24f);
    dl->AddRectFilledMultiColor(ImVec2(cx0 - glow_pad, p0.y), ImVec2(cx0, p1.y),
                                u32(with_alpha(c_left, 0.0f)),  u32(with_alpha(c_left, 0.30f)),
                                u32(with_alpha(c_left, 0.30f)), u32(with_alpha(c_left, 0.0f)));
    dl->AddRectFilledMultiColor(ImVec2(cx1, p0.y), ImVec2(cx1 + glow_pad, p1.y),
                                u32(with_alpha(c_right, 0.30f)), u32(with_alpha(c_right, 0.0f)),
                                u32(with_alpha(c_right, 0.0f)),  u32(with_alpha(c_right, 0.30f)));
    dl->PopClipRect();

    /* Anti-aliased pill caps + gradient core + top gloss sheen */
    dl->AddCircleFilled(ImVec2(mid_x0, cy), fr, u32(c_left), 32);
    dl->AddCircleFilled(ImVec2(mid_x1, cy), fr, u32(c_right), 32);
    if (mid_x1 > mid_x0) {
        dl->AddRectFilledMultiColor(ImVec2(mid_x0, p0.y), ImVec2(mid_x1, p1.y),
                                    u32(c_left), u32(c_right), u32(c_right), u32(c_left));
        dl->AddRectFilledMultiColor(ImVec2(mid_x0, p0.y + 1.0f), ImVec2(mid_x1, cy),
                                    IM_COL32(255, 255, 255, 48), IM_COL32(255, 255, 255, 48),
                                    IM_COL32(255, 255, 255, 0),  IM_COL32(255, 255, 255, 0));
    }

    /* Specular tip at the leading edge of travel */
    const ImVec2 tip(moving_right ? (cx1 - fr * 0.55f) : (cx0 + fr * 0.55f), cy);
    const ImVec4 tip_col = moving_right ? c_right : c_left;
    dl->AddCircleFilled(tip, r * 1.40f, u32(with_alpha(tip_col, 0.24f)), 24);
    dl->AddCircleFilled(tip, r * 0.72f, IM_COL32(255, 255, 255, 145), 20);
}

/* Smooth area-filled throughput / velocity sparkline (inspired by SDL_kittyhud.c) */
static void draw_sparkline_panel(ImDrawList *dl, ImFont *font, float base_sz,
                                 ImVec2 p0, ImVec2 p1,
                                 const float *ring, int head, int count,
                                 const char *label, const char *metric_str,
                                 const AskTheme &theme)
{
    draw_styled_well(dl, p0, p1, theme, false);

    const float pad_x = 12.0f;
    const float pad_y = 8.0f;
    const float micro_sz = base_sz * 0.66f;

    /* Header row inside sparkline well */
    dl->AddText(font, micro_sz, ImVec2(p0.x + pad_x, p0.y + pad_y),
                u32(theme.text_muted), label);
    const ImVec2 msz = font->CalcTextSizeA(micro_sz, FLT_MAX, 0.0f, metric_str);
    dl->AddText(font, micro_sz, ImVec2(p1.x - pad_x - msz.x, p0.y + pad_y),
                u32(theme.accent2), metric_str);

    const float gx0 = p0.x + pad_x;
    const float gx1 = p1.x - pad_x;
    const float gy0 = p0.y + pad_y + micro_sz + 5.0f;
    const float gy1 = p1.y - pad_y;
    const float gw = gx1 - gx0;
    const float gh = gy1 - gy0;
    if (gw < 20.0f || gh < 12.0f) {
        return;
    }

    /* Subtle reference gridlines */
    const ImU32 grid_col = u32(with_alpha(theme.border, 0.40f));
    dl->AddLine(ImVec2(gx0, gy0 + gh * 0.5f), ImVec2(gx1, gy0 + gh * 0.5f), grid_col, 1.0f);
    dl->AddLine(ImVec2(gx0, gy1), ImVec2(gx1, gy1), grid_col, 1.0f);

    if (count < 2) {
        /* Idle flat baseline */
        dl->AddLine(ImVec2(gx0, gy1 - 1.5f), ImVec2(gx1, gy1 - 1.5f),
                    u32(with_alpha(theme.accent2, 0.35f)), 1.6f);
        return;
    }

    float vmax = 0.001f;
    for (int i = 0; i < count; ++i) {
        const int idx = (head - count + i + kSparkSamples) % kSparkSamples;
        if (ring[idx] > vmax) {
            vmax = ring[idx];
        }
    }
    vmax *= 1.18f;

    std::vector<ImVec2> pts;
    pts.reserve((size_t)count);
    const int n = count;
    const float denom = (float)std::max(1, n - 1);
    const float step = gw / denom;
    const float x_start = gx0;

    for (int i = 0; i < n; ++i) {
        const int idx = (head - n + i + kSparkSamples) % kSparkSamples;
        const float v = clampf(ring[idx] / vmax, 0.0f, 1.0f);
        pts.push_back(ImVec2(x_start + step * (float)i, gy1 - v * (gh - 2.0f)));
    }

    /* Gradient area fill under curve */
    const ImU32 fill_top = u32(with_alpha(theme.accent2, theme.is_light ? 0.28f : 0.32f));
    const ImU32 fill_bot = u32(with_alpha(theme.accent, 0.02f));
    for (int i = 0; i + 1 < n; ++i) {
        const ImVec2 a = pts[(size_t)i];
        const ImVec2 b = pts[(size_t)(i + 1)];
        const ImVec2 c(b.x, gy1);
        const ImVec2 d(a.x, gy1);
        /* Two triangles with vertical alpha gradient */
        dl->PrimReserve(6, 4);
        const ImDrawIdx vidx = (ImDrawIdx)dl->_VtxCurrentIdx;
        const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
        dl->PrimWriteVtx(a, uv, fill_top);
        dl->PrimWriteVtx(b, uv, fill_top);
        dl->PrimWriteVtx(c, uv, fill_bot);
        dl->PrimWriteVtx(d, uv, fill_bot);
        dl->PrimWriteIdx(vidx + 0); dl->PrimWriteIdx(vidx + 1); dl->PrimWriteIdx(vidx + 2);
        dl->PrimWriteIdx(vidx + 0); dl->PrimWriteIdx(vidx + 2); dl->PrimWriteIdx(vidx + 3);
    }

    /* Crisp curve stroke */
    dl->AddPolyline(pts.data(), n, u32(theme.accent2), ImDrawFlags_None, 2.2f);

    /* Luminous leading point */
    const ImVec2 last = pts.back();
    dl->AddCircleFilled(last, 5.2f, u32(with_alpha(theme.accent2, 0.26f)), 16);
    dl->AddCircleFilled(last, 2.6f, u32(theme.accent2), 16);
}

/* Draw single-line text clipped cleanly with "..." ellipsis if it exceeds max_w */
static void draw_text_ellipsis(ImDrawList *dl, ImFont *font, float sz,
                               ImVec2 pos, float max_w, ImU32 col, const std::string &s)
{
    if (s.empty() || max_w <= 4.0f) {
        return;
    }
    const ImVec2 full = font->CalcTextSizeA(sz, FLT_MAX, 0.0f, s.c_str());
    if (full.x <= max_w) {
        dl->AddText(font, sz, pos, col, s.c_str());
        return;
    }
    const ImVec2 ell_sz = font->CalcTextSizeA(sz, FLT_MAX, 0.0f, "...");
    const float avail = std::max(0.0f, max_w - ell_sz.x);
    /* Binary search UTF-8-safe cut point */
    size_t lo = 0, hi = s.size();
    while (lo < hi) {
        size_t mid = (lo + hi + 1) / 2;
        while (mid > lo && ((unsigned char)s[mid] & 0xC0) == 0x80) {
            --mid;
        }
        if (mid == lo) {
            break;
        }
        const ImVec2 w = font->CalcTextSizeA(sz, FLT_MAX, 0.0f, s.c_str(), s.c_str() + mid);
        if (w.x <= avail) {
            lo = mid;
        } else {
            hi = mid - 1;
        }
    }
    std::string out = s.substr(0, lo) + "...";
    dl->AddText(font, sz, pos, col, out.c_str());
}

/* Draw option label with fuzzy-match character highlights */
static void draw_label_with_hits(ImDrawList *dl, ImFont *font, float sz,
                                 ImVec2 pos, float max_w, ImU32 col_norm, ImU32 col_hit,
                                 const std::string &s, const std::vector<int> &hits)
{
    if (hits.empty()) {
        draw_text_ellipsis(dl, font, sz, pos, max_w, col_norm, s);
        return;
    }
    /* Fast path: render char-by-char clipped to max_w */
    dl->PushClipRect(pos, ImVec2(pos.x + max_w, pos.y + sz * 1.4f), true);
    float x = pos.x;
    size_t hi = 0;
    for (size_t i = 0; i < s.size(); ) {
        size_t clen = 1;
        const unsigned char c0 = (unsigned char)s[i];
        if ((c0 & 0xE0) == 0xC0 && i + 1 < s.size()) clen = 2;
        else if ((c0 & 0xF0) == 0xE0 && i + 2 < s.size()) clen = 3;
        else if ((c0 & 0xF8) == 0xF0 && i + 3 < s.size()) clen = 4;

        bool is_hit = false;
        while (hi < hits.size() && (size_t)hits[hi] < i) {
            ++hi;
        }
        if (hi < hits.size() && (size_t)hits[hi] == i) {
            is_hit = true;
            ++hi;
        }
        const char *p0 = s.c_str() + i;
        const char *p1 = p0 + clen;
        const ImVec2 adv = font->CalcTextSizeA(sz, FLT_MAX, 0.0f, p0, p1);
        if (is_hit) {
            /* Subtle accent highlight chip behind matched char */
            dl->AddRectFilled(ImVec2(x - 0.5f, pos.y + sz * 0.06f),
                              ImVec2(x + adv.x + 0.5f, pos.y + sz * 1.04f),
                              (col_hit & 0x00FFFFFFu) | 0x30000000u, 3.0f);
        }
        dl->AddText(font, sz, ImVec2(x, pos.y), is_hit ? col_hit : col_norm, p0, p1);
        x += adv.x;
        i += clen;
        if (x > pos.x + max_w) {
            break;
        }
    }
    dl->PopClipRect();
}

/* Parse & sanitize log line so Geist NEVER renders missing-glyph '?' tofu */
struct ParsedLog {
    VecIcon icon = VecIcon::Dot;
    ImVec4 col;
    std::string text;
    Uint64 added_ms = 0;
};

static std::string sanitize_display_text(const std::string &in)
{
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); ) {
        const unsigned char c = (unsigned char)in[i];
        if (c < 0x80) {
            out.push_back((char)c);
            ++i;
            continue;
        }
        /* Keep common punctuation & Latin-1 Supplement (U+00A0..U+00FF) and em/en dashes */
        if (c == 0xE2 && i + 2 < in.size()) {
            const unsigned char c1 = (unsigned char)in[i + 1];
            const unsigned char c2 = (unsigned char)in[i + 2];
            if (c1 == 0x80 && (c2 == 0x93 || c2 == 0x94)) { /* en/em dash */
                out.append(" - ");
                i += 3;
                continue;
            }
            if (c1 == 0x80 && c2 == 0xA6) { /* ellipsis */
                out.append("...");
                i += 3;
                continue;
            }
            if (c1 == 0x80 && (c2 == 0x98 || c2 == 0x99)) { /* curly single quotes */
                out.push_back('\'');
                i += 3;
                continue;
            }
            if (c1 == 0x80 && (c2 == 0x9C || c2 == 0x9D)) { /* curly double quotes */
                out.push_back('"');
                i += 3;
                continue;
            }
            if (c1 == 0x86 && c2 == 0x92) { /* right arrow */
                out.append("->");
                i += 3;
                continue;
            }
            if (c1 == 0x80 && c2 == 0xA2) { /* bullet */
                out.append(" * ");
                i += 3;
                continue;
            }
        }
        if ((c & 0xE0) == 0xC0 && i + 1 < in.size()) {
            /* 2-byte UTF-8: U+0080..U+00FF is safe in Geist's default Latin range */
            if (c == 0xC2 || c == 0xC3) {
                out.push_back((char)in[i]);
                out.push_back((char)in[i + 1]);
            }
            i += 2;
        } else if ((c & 0xF0) == 0xE0 && i + 2 < in.size()) {
            i += 3;
        } else if ((c & 0xF8) == 0xF0 && i + 3 < in.size()) {
            i += 4;
        } else {
            ++i;
        }
    }
    return out;
}

static ParsedLog classify_log(const std::string &raw, const AskTheme &theme, Uint64 now_ms)
{
    ParsedLog pl;
    pl.added_ms = now_ms;
    pl.icon = VecIcon::Dot;
    pl.col = theme.text_muted;

    std::string body = raw;
    auto starts = [&](const char *pfx) -> bool {
        const size_t n = std::strlen(pfx);
        if (body.size() >= n && body.compare(0, n, pfx) == 0) {
            body.erase(0, n);
            while (!body.empty() && body[0] == ' ') {
                body.erase(0, 1);
            }
            return true;
        }
        return false;
    };

    if (starts("\xE2\x9C\x93") || starts("\xE2\x9C\x94") || starts("+ ")) {
        pl.icon = VecIcon::Check;
        pl.col = theme.ok;
    } else if (starts("\xE2\x9C\x97") || starts("\xE2\x9C\x98") || starts("\xC3\x97")) {
        pl.icon = VecIcon::Cross;
        pl.col = theme.err;
    } else if (starts("\xE2\x86\x93") || starts("\xE2\xAC\x87")) {
        pl.icon = VecIcon::Download;
        pl.col = theme.accent2;
    } else if (starts("\xE2\x86\x92") || starts("\xE2\x9E\x9C") || starts("-> ")) {
        pl.icon = VecIcon::Arrow;
        pl.col = theme.accent;
    } else if (starts("! ") || starts("\xE2\x9A\xA0")) {
        pl.icon = VecIcon::Warn;
        pl.col = theme.warn;
    } else if (starts("\xE2\x80\xA2") || starts("\xC2\xB7") || starts("* ") || starts("- ")) {
        pl.icon = VecIcon::Dot;
        pl.col = theme.text_muted;
    }

    pl.text = sanitize_display_text(body);
    return pl;
}

static void format_mmss(char *buf, size_t cap, double secs)
{
    if (secs < 0.0) secs = 0.0;
    const int total = (int)std::floor(secs);
    const int h = total / 3600;
    const int m = (total % 3600) / 60;
    const int s = total % 60;
    if (h > 0) {
        std::snprintf(buf, cap, "%d:%02d:%02d", h, m, s);
    } else {
        std::snprintf(buf, cap, "%02d:%02d", m, s);
    }
}

/* -------------------------------------------------------------------------
 * CLI parsing & exit code helpers
 * ------------------------------------------------------------------------- */

static void usage(const char *argv0)
{
    std::fprintf(stderr,
                 "Usage:\n"
                 "  %s [--multi|-m] [--limit N] [--selected A,B] [--filter] [--default IDX|LABEL] [--print] [--out FILE]\n"
                 "     [--subtitle TEXT] [--placeholder TEXT] [--preview] [--font-size PX] [--theme NAME] [--style NAME]\n"
                 "     \"Question\" [--tab \"Name\"] \"Opt[|Sub[|img.png]]\" ...\n"
                 "  %s --confirm [--affirmative YES] [--negative NO] [--default-no] [--subtitle TEXT] \"Question\"\n"
                 "  %s --input [--placeholder TEXT] [--value TEXT] [--password] [--char-limit N] [--out FILE] \"Prompt\"\n"
                 "  %s --slider [--min N] [--max N] [--step N] [--value N] [--unit TEXT] [--out FILE] \"Prompt\"\n"
                 "  %s --progress --feed FILE [--indeterminate] [--wait] [--auto-close MS] [--subtitle TEXT] \"Title\"\n"
                 "  Themes: tokyo (default), catppuccin, nord, amber, light.\n"
                 "  Styles: mica (default), aqua, platinum, cube, minimal, neon.\n"
                 "  Env: SDL_KITTY_ASK_THEME, SDL_KITTY_ASK_STYLE, SDL_KITTY_ASK_FONT_SIZE (px), SDL_KITTY_ASK_FONT.\n"
                 "  Cancel / Esc: %d\n",
                 argv0, argv0, argv0, argv0, argv0, kExitCancel);
}

static bool parse_args(int argc, char **argv, AskConfig *cfg)
{
    bool have_question = false;
    int cur_tab = -1;

    for (int i = 1; i < argc; ++i) {
        const char *a = argv[i];
        if (std::strcmp(a, "--multi") == 0 || std::strcmp(a, "-m") == 0) {
            cfg->multi = true;
        } else if (std::strcmp(a, "--confirm") == 0) {
            cfg->confirm_mode = true;
            cfg->mode = CardMode::Confirm;
        } else if (std::strcmp(a, "--progress") == 0) {
            cfg->progress = true;
            cfg->mode = CardMode::Progress;
        } else if (std::strcmp(a, "--indeterminate") == 0) {
            cfg->indeterminate = true;
        } else if (std::strcmp(a, "--input") == 0) {
            cfg->mode = CardMode::Input;
        } else if (std::strcmp(a, "--slider") == 0) {
            cfg->mode = CardMode::Slider;
        } else if (std::strcmp(a, "--file-browser") == 0) {
            cfg->mode = CardMode::File;
        } else if (std::strcmp(a, "--table") == 0) {
            cfg->mode = CardMode::Table;
        } else if (std::strcmp(a, "--write") == 0) {
            cfg->mode = CardMode::Write;
            if (cfg->char_limit == 256) cfg->char_limit = 0; /* unlimited by default in write */
        } else if (std::strcmp(a, "--pager") == 0) {
            cfg->mode = CardMode::Pager;
        } else if (std::strcmp(a, "--render") == 0) {
            cfg->mode = CardMode::Render;
            cfg->static_print = true;
        } else if (std::strcmp(a, "--styles") == 0 || std::strcmp(a, "--gallery") == 0) {
            cfg->mode = CardMode::Styles;
        } else if (std::strcmp(a, "--chart") == 0) {
            cfg->mode = CardMode::Chart;
        } else if (std::strcmp(a, "--chart-type") == 0) {
            if (i + 1 >= argc) { std::fprintf(stderr, "--chart-type requires a type\n"); return false; }
            cfg->chart_type = argv[++i];
        } else if (std::strcmp(a, "--live") == 0) {
            cfg->chart_live = true;
        } else if (std::strcmp(a, "--demo") == 0) {
            cfg->chart_demo = true;
        } else if (std::strcmp(a, "--smooth") == 0 || std::strcmp(a, "--smooth-scroll") == 0) {
            cfg->chart_smooth = true;
        } else if (std::strcmp(a, "--no-smooth") == 0 || std::strcmp(a, "--no-smooth-scroll") == 0) {
            cfg->chart_smooth = false;
        } else if (std::strcmp(a, "--latest-point") == 0 || std::strcmp(a, "--new-point") == 0) {
            cfg->chart_latest_point = true;
        } else if (std::strcmp(a, "--no-latest-point") == 0 || std::strcmp(a, "--no-new-point") == 0) {
            cfg->chart_latest_point = false;
        } else if (std::strcmp(a, "--window") == 0) {
            if (i + 1 >= argc) { std::fprintf(stderr, "--window requires a number\n"); return false; }
            cfg->chart_window = std::max(8, std::atoi(argv[++i]));
        } else if (std::strcmp(a, "--all") == 0) {
            cfg->show_hidden = true;
        } else if (std::strcmp(a, "--directory") == 0) {
            cfg->pick_dirs = true;
        } else if (std::strcmp(a, "--directory-only") == 0) {
            cfg->pick_dirs = true;
            cfg->pick_files = false;
        } else if (std::strcmp(a, "--file-only") == 0) {
            cfg->pick_files = true;
            cfg->pick_dirs = false;
        } else if (std::strcmp(a, "--show-line-numbers") == 0) {
            cfg->show_line_numbers = true;
        } else if (std::strcmp(a, "--static") == 0) {
            cfg->static_print = true;
        } else if (std::strcmp(a, "--export-png") == 0) {
            if (i + 1 >= argc) { std::fprintf(stderr, "--export-png requires a path\n"); return false; }
            cfg->export_png = argv[++i];
            cfg->static_print = true;
        } else if (std::strcmp(a, "--size") == 0) {
            if (i + 1 >= argc) { std::fprintf(stderr, "--size requires WxH\n"); return false; }
            int sw = 0, sh = 0;
            if (std::sscanf(argv[++i], "%dx%d", &sw, &sh) == 2 && sw >= 320 && sh >= 240) {
                cfg->export_w = std::min(sw, 3840);
                cfg->export_h = std::min(sh, 2160);
            }
        } else if (std::strcmp(a, "--input-file") == 0) {
            if (i + 1 >= argc) { std::fprintf(stderr, "--input-file requires a path\n"); return false; }
            cfg->input_path = argv[++i];
        } else if (std::strcmp(a, "--separator") == 0) {
            if (i + 1 >= argc) { std::fprintf(stderr, "--separator requires a string\n"); return false; }
            cfg->separator = argv[++i];
        } else if (std::strcmp(a, "--kind") == 0) {
            if (i + 1 >= argc) { std::fprintf(stderr, "--kind requires a type\n"); return false; }
            cfg->render_kind = argv[++i];
        } else if (std::strcmp(a, "--border") == 0) {
            if (i + 1 >= argc) { std::fprintf(stderr, "--border requires a style\n"); return false; }
            cfg->border_style = argv[++i];
        } else if (std::strcmp(a, "--print") == 0) {
            cfg->print_labels = true;
        } else if (std::strcmp(a, "--filter") == 0) {
            cfg->start_filter = true;
        } else if (std::strcmp(a, "--password") == 0) {
            cfg->password = true;
        } else if (std::strcmp(a, "--default-no") == 0) {
            cfg->default_yes = false;
        } else if (std::strcmp(a, "--default-yes") == 0) {
            cfg->default_yes = true;
        } else if (std::strcmp(a, "--wait") == 0) {
            cfg->wait_on_done = true;
        } else if (std::strcmp(a, "--preview") == 0) {
            cfg->force_preview = true;
        } else if (std::strcmp(a, "--default") == 0) {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "--default requires an index or label\n");
                return false;
            }
            cfg->default_sel = argv[++i];
        } else if (std::strcmp(a, "--limit") == 0) {
            if (i + 1 >= argc) { std::fprintf(stderr, "--limit requires a number\n"); return false; }
            cfg->multi_limit = std::max(0, std::atoi(argv[++i]));
            if (cfg->multi_limit != 1) cfg->multi = true;
        } else if (std::strcmp(a, "--char-limit") == 0) {
            if (i + 1 >= argc) { std::fprintf(stderr, "--char-limit requires a number\n"); return false; }
            cfg->char_limit = (int)clampf((float)std::atoi(argv[++i]), 1.0f, 4096.0f);
        } else if (std::strcmp(a, "--affirmative") == 0) {
            if (i + 1 >= argc) { std::fprintf(stderr, "--affirmative requires text\n"); return false; }
            cfg->affirmative = argv[++i];
        } else if (std::strcmp(a, "--negative") == 0) {
            if (i + 1 >= argc) { std::fprintf(stderr, "--negative requires text\n"); return false; }
            cfg->negative = argv[++i];
        } else if (std::strcmp(a, "--placeholder") == 0) {
            if (i + 1 >= argc) { std::fprintf(stderr, "--placeholder requires text\n"); return false; }
            cfg->placeholder = argv[++i];
        } else if (std::strcmp(a, "--value") == 0) {
            if (i + 1 >= argc) { std::fprintf(stderr, "--value requires text\n"); return false; }
            cfg->initial_value = argv[++i];
            cfg->slider_val = std::atof(cfg->initial_value.c_str());
            cfg->slider_val_set = true;
        } else if (std::strcmp(a, "--min") == 0) {
            if (i + 1 >= argc) { std::fprintf(stderr, "--min requires a number\n"); return false; }
            cfg->slider_min = std::atof(argv[++i]);
        } else if (std::strcmp(a, "--max") == 0) {
            if (i + 1 >= argc) { std::fprintf(stderr, "--max requires a number\n"); return false; }
            cfg->slider_max = std::atof(argv[++i]);
        } else if (std::strcmp(a, "--step") == 0) {
            if (i + 1 >= argc) { std::fprintf(stderr, "--step requires a number\n"); return false; }
            cfg->slider_step = std::atof(argv[++i]);
            if (cfg->slider_step <= 0.0) cfg->slider_step = 1.0;
        } else if (std::strcmp(a, "--unit") == 0) {
            if (i + 1 >= argc) { std::fprintf(stderr, "--unit requires text\n"); return false; }
            cfg->unit = argv[++i];
        } else if (std::strcmp(a, "--selected") == 0) {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "--selected requires comma-separated labels or indices\n");
                return false;
            }
            std::string raw = argv[++i];
            size_t pos = 0;
            while (pos <= raw.size()) {
                const size_t comma = raw.find(',', pos);
                std::string tok = (comma == std::string::npos) ? raw.substr(pos) : raw.substr(pos, comma - pos);
                while (!tok.empty() && tok.front() == ' ') tok.erase(0, 1);
                while (!tok.empty() && tok.back() == ' ') tok.pop_back();
                if (!tok.empty()) {
                    cfg->preselected.push_back(tok);
                }
                if (comma == std::string::npos) break;
                pos = comma + 1;
            }
        } else if (std::strcmp(a, "--subtitle") == 0) {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "--subtitle requires text\n");
                return false;
            }
            cfg->subtitle = argv[++i];
        } else if (std::strcmp(a, "--feed") == 0) {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "--feed requires a path\n");
                return false;
            }
            cfg->feed_path = argv[++i];
        } else if (std::strcmp(a, "--auto-close") == 0) {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "--auto-close requires milliseconds\n");
                return false;
            }
            cfg->auto_close_ms = std::max(0, std::atoi(argv[++i]));
        } else if (std::strcmp(a, "--out") == 0 || std::strcmp(a, "-o") == 0) {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "--out requires a path\n");
                return false;
            }
            cfg->out_path = argv[++i];
        } else if (std::strcmp(a, "--font-size") == 0) {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "--font-size requires a pixel size\n");
                return false;
            }
            cfg->font_size = (float)std::atof(argv[++i]);
        } else if (std::strcmp(a, "--theme") == 0) {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "--theme requires a theme name\n");
                return false;
            }
            cfg->theme = argv[++i];
        } else if (std::strcmp(a, "--style") == 0 || std::strcmp(a, "--ui-style") == 0) {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "--style requires a style name (mica|aqua|platinum|cube|minimal|neon)\n");
                return false;
            }
            cfg->ui_style = argv[++i];
        } else if (std::strcmp(a, "--tab") == 0) {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "--tab requires a label\n");
                return false;
            }
            AskTab t;
            t.name = argv[++i];
            cfg->tabs.push_back(t);
            cur_tab = (int)cfg->tabs.size() - 1;
        } else if (std::strcmp(a, "--help") == 0 || std::strcmp(a, "-h") == 0) {
            usage(argv[0]);
            std::exit(0);
        } else if (a[0] == '-' && a[1] != '\0') {
            std::fprintf(stderr, "unknown flag: %s\n", a);
            return false;
        } else if (!have_question) {
            cfg->question = a;
            have_question = true;
        } else {
            const int idx = (int)cfg->options.size();
            cfg->options.push_back(parse_option_string(a));
            if (cur_tab < 0) {
                AskTab t;
                t.name = "Options";
                cfg->tabs.push_back(t);
                cur_tab = 0;
            }
            cfg->tabs[(size_t)cur_tab].indices.push_back(idx);
        }
    }

    if (cfg->mode == CardMode::Progress) {
        if (cfg->question.empty()) {
            cfg->question = "Working...";
        }
        if (cfg->feed_path.empty()) {
            std::fprintf(stderr, "--progress requires --feed FILE\n");
            return false;
        }
        return true;
    }
    if (cfg->mode == CardMode::Confirm) {
        if (cfg->options.size() >= 2) {
            /* 2 rich Label|Subtitle options passed -> use compact Ask confirm layout */
            cfg->mode = CardMode::Ask;
        } else {
            if (cfg->question.empty()) cfg->question = "Are you sure?";
            return true;
        }
    }
    if (cfg->mode == CardMode::Input) {
        if (cfg->question.empty()) cfg->question = "Enter a value";
        return true;
    }
    if (cfg->mode == CardMode::Slider) {
        if (cfg->question.empty()) cfg->question = "Select a value";
        if (cfg->slider_max <= cfg->slider_min) cfg->slider_max = cfg->slider_min + 100.0;
        if (!cfg->slider_val_set) cfg->slider_val = (cfg->slider_min + cfg->slider_max) * 0.5;
        if (cfg->slider_val < cfg->slider_min) cfg->slider_val = cfg->slider_min;
        if (cfg->slider_val > cfg->slider_max) cfg->slider_val = cfg->slider_max;
        return true;
    }
    if (cfg->mode == CardMode::File) {
        if (cfg->input_path.empty()) cfg->input_path = ".";
        if (cfg->question.empty()) cfg->question = "Select a file";
        return true;
    }
    if (cfg->mode == CardMode::Table) {
        if (cfg->question.empty()) cfg->question = "Select a row";
        return true;
    }
    if (cfg->mode == CardMode::Write) {
        if (cfg->question.empty()) cfg->question = "Write";
        return true;
    }
    if (cfg->mode == CardMode::Pager) {
        if (cfg->question.empty()) cfg->question = "Viewer";
        return true;
    }
    if (cfg->mode == CardMode::Render) {
        return true;
    }
    if (cfg->mode == CardMode::Styles) {
        if (cfg->question.empty()) cfg->question = "UI Style Time Machine";
        return true;
    }
    if (cfg->mode == CardMode::Chart) {
        if (cfg->question.empty()) cfg->question = "Telemetry Chart";
        return true;
    }

    if (!have_question) {
        std::fprintf(stderr, "need a question and at least %d options\n", kMinOptions);
        return false;
    }

    std::vector<AskTab> nonempty;
    for (size_t i = 0; i < cfg->tabs.size(); ++i) {
        if (!cfg->tabs[i].indices.empty()) {
            nonempty.push_back(cfg->tabs[i]);
        }
    }
    cfg->tabs.swap(nonempty);

    const size_t nopt = cfg->options.size();
    const bool file_or_print = !cfg->out_path.empty() || cfg->print_labels;
    const size_t min_opt = file_or_print ? 1u : (size_t)kMinOptions;
    const size_t max_opt = file_or_print
                               ? (size_t)kMaxFileOptions
                               : (cfg->multi ? (size_t)kMaxExitMultiOptions
                                             : (size_t)kMaxExitSingleOptions);

    if (nopt < min_opt) {
        std::fprintf(stderr, "need at least %zu option(s)\n", min_opt);
        return false;
    }
    if (nopt > max_opt) {
        std::fprintf(stderr, "at most %zu options%s (use --out FILE for more)\n",
                     max_opt, cfg->multi ? " in --multi exit-code mode" : "");
        return false;
    }
    return true;
}

static int write_text_result(const AskConfig &cfg, const std::string &text)
{
    if (!cfg.out_path.empty()) {
        FILE *fp = std::fopen(cfg.out_path.c_str(), "w");
        if (!fp) {
            std::fprintf(stderr, "failed to open --out file: %s\n", cfg.out_path.c_str());
            return 2;
        }
        std::fprintf(fp, "%s\n", text.c_str());
        if (std::fclose(fp) != 0) {
            std::fprintf(stderr, "failed to close --out file: %s\n", cfg.out_path.c_str());
            return 2;
        }
        return 0;
    }
    std::fprintf(stdout, "%s\n", text.c_str());
    std::fflush(stdout);
    return 0;
}

static int write_out_file(const AskConfig &cfg, const std::vector<bool> &selected)
{
    FILE *fp = cfg.out_path.empty() ? stdout : std::fopen(cfg.out_path.c_str(), "w");
    if (!fp) {
        std::fprintf(stderr, "failed to open --out file: %s\n", cfg.out_path.c_str());
        return 2;
    }
    for (size_t i = 0; i < selected.size(); ++i) {
        if (selected[i]) {
            if (cfg.print_labels) {
                std::fprintf(fp, "%s\n", cfg.options[i].label.c_str());
            } else {
                std::fprintf(fp, "%zu\n", i);
            }
        }
    }
    if (!cfg.out_path.empty()) {
        if (std::fclose(fp) != 0) {
            std::fprintf(stderr, "failed to close --out file: %s\n", cfg.out_path.c_str());
            return 2;
        }
    } else {
        std::fflush(fp);
    }
    return 0;
}

static int exit_code_for_selection(const AskConfig &cfg, const std::vector<bool> &selected)
{
    if (!cfg.out_path.empty() || cfg.print_labels) {
        return write_out_file(cfg, selected);
    }
    const int n = (int)selected.size();
    if (cfg.multi) {
        int mask = 0;
        for (int i = 0; i < n; ++i) {
            if (selected[(size_t)i]) {
                mask |= (1 << i);
            }
        }
        return mask;
    }
    for (int i = 0; i < n; ++i) {
        if (selected[(size_t)i]) {
            return i;
        }
    }
    return kExitCancel;
}

/* -------------------------------------------------------------------------
 * Progress card mode
 * ------------------------------------------------------------------------- */

static int run_progress_mode(const AskConfig &cfg, const AskTheme &initial_theme,
                             SDL_Window *window, SDL_Renderer *renderer,
                             ImFont *font, float font_size)
{
    const float base_font_size = font_size;
    AskTheme theme = initial_theme;
    int theme_idx = theme_index_for_name(cfg.theme);
    Uint64 theme_toast_ms = 0;
    bool theme_toast_saved = false;
    GlassFrameCache glass_cache;
    int feed_fd = open(cfg.feed_path.c_str(), O_RDONLY | O_NONBLOCK);
    if (feed_fd < 0) {
        std::fprintf(stderr, "failed to open --feed %s: %s\n",
                     cfg.feed_path.c_str(), std::strerror(errno));
        return 2;
    }
    struct stat st;
    const bool feed_is_fifo = (fstat(feed_fd, &st) == 0 && S_ISFIFO(st.st_mode));
    bool seen_writer = false;
    bool feed_eof = false;
    std::string line_buf;

    std::string title = sanitize_display_text(cfg.question);
    std::string subtitle = sanitize_display_text(cfg.subtitle);
    std::string status = "Starting...";
    bool indeterminate = cfg.indeterminate;
    float pct = 0.0f;
    float display_pct = 0.0f;
    bool sub_active = false;
    float sub_pct = 0.0f;
    float display_sub_pct = 0.0f;
    std::string sub_label;
    std::deque<ParsedLog> logs;
    Uint64 total_log_events = 0;
    bool scroll_bottom = false;
    bool auto_follow = true;
    int log_scroll_delta_rows = 0;
    int log_scroll_jump = 0;
    bool log_has_overflow = false;
    bool finished = false;
    bool had_error = false;
    Uint64 start_ms = SDL_GetTicks();
    Uint64 finished_at_ms = 0;
    Uint64 last_tick_ms = start_ms;

    /* Live throughput / velocity sparkline ring */
    float spark_ring[kSparkSamples] = {};
    int spark_head = 0;
    int spark_count = 0;
    bool explicit_rate = false;
    std::string rate_unit = "%/s";
    float ewma_rate = 0.0f;
    float last_sample_pct = 0.0f;
    Uint64 last_sample_logs = 0;
    Uint64 last_sample_ms = start_ms;

    auto push_spark = [&](float v) {
        if (v < 0.0f) v = 0.0f;
        ewma_rate = (spark_count == 0) ? v : (ewma_rate * 0.65f + v * 0.35f);
        spark_ring[spark_head] = ewma_rate;
        spark_head = (spark_head + 1) % kSparkSamples;
        if (spark_count < kSparkSamples) {
            ++spark_count;
        }
    };

    /* Clean duplicate "(76%)" suffix from sub_label if caller included it */
    auto clean_sub_label = [](const std::string &raw_s, std::string &badge_out) -> std::string {
        std::string s = sanitize_display_text(raw_s);
        badge_out.clear();
        const size_t lp = s.rfind(" (");
        if (lp != std::string::npos && !s.empty() && s.back() == ')') {
            std::string inside = s.substr(lp + 2, s.size() - lp - 3);
            if (!inside.empty() && inside.back() == '%') {
                /* Drop redundant "(76%)" since we draw clean right-aligned tabular % */
                s.erase(lp);
            } else {
                /* Keep size badge like "142 KB" on the right */
                badge_out = inside;
                s.erase(lp);
            }
        }
        return s;
    };

    auto handle_line = [&](const std::string &raw) {
        std::string s = raw;
        while (!s.empty() && (s.back() == '\r' || s.back() == '\n')) {
            s.pop_back();
        }
        if (s.empty()) {
            return;
        }
        const Uint64 now_ms = SDL_GetTicks();
        if (s.rfind("log ", 0) == 0) {
            logs.push_back(classify_log(s.substr(4), theme, now_ms));
            ++total_log_events;
            if (logs.size() > 2000) {
                logs.pop_front();
            }
            scroll_bottom = true;
        } else if (s == "indeterminate" || s.rfind("indeterminate ", 0) == 0) {
            indeterminate = true;
            if (s.size() > 14) {
                status = sanitize_display_text(s.substr(14));
            }
        } else if (s.rfind("title ", 0) == 0) {
            title = sanitize_display_text(s.substr(6));
        } else if (s.rfind("subtitle ", 0) == 0) {
            subtitle = sanitize_display_text(s.substr(9));
        } else if (s.rfind("rate ", 0) == 0) {
            const char *p = s.c_str() + 5;
            char *endp = nullptr;
            const float v = std::strtof(p, &endp);
            if (endp != p) {
                if (!explicit_rate) {
                    /* First explicit throughput sample: clear any auto-velocity samples */
                    explicit_rate = true;
                    spark_head = 0;
                    spark_count = 0;
                    ewma_rate = 0.0f;
                }
                while (*endp == ' ') ++endp;
                if (*endp) {
                    rate_unit = sanitize_display_text(endp);
                }
                push_spark(v);
            }
        } else if (s.rfind("sub ", 0) == 0) {
            const char *p = s.c_str() + 4;
            char *endp = nullptr;
            const float v = std::strtof(p, &endp);
            if (endp != p) {
                if (v < 0.0f) {
                    sub_active = false;
                    sub_pct = 0.0f;
                    display_sub_pct = 0.0f;
                    sub_label.clear();
                } else {
                    const float next_sub = clampf(v / 100.0f, 0.0f, 1.0f);
                    if (!sub_active || next_sub < sub_pct) {
                        display_sub_pct = next_sub;
                    }
                    sub_active = true;
                    sub_pct = next_sub;
                    while (*endp == ' ') ++endp;
                    sub_label = endp;
                }
            }
        } else if (s == "done" || s.rfind("done ", 0) == 0) {
            indeterminate = false;
            pct = 1.0f;
            sub_active = false;
            status = (s.size() > 5) ? sanitize_display_text(s.substr(5)) : "Done";
            if (!finished) {
                finished = true;
                finished_at_ms = now_ms;
            }
        } else if (s == "error" || s.rfind("error ", 0) == 0) {
            indeterminate = false;
            sub_active = false;
            had_error = true;
            status = (s.size() > 6) ? sanitize_display_text(s.substr(6)) : "Failed";
            if (!finished) {
                finished = true;
                finished_at_ms = now_ms;
            }
        } else {
            char *endp = nullptr;
            const float v = std::strtof(s.c_str(), &endp);
            if (endp != s.c_str()) {
                if (indeterminate) {
                    /* Seamless handoff from comet mode to determinate percentage */
                    indeterminate = false;
                    if (!explicit_rate) {
                        spark_head = 0;
                        spark_count = 0;
                        ewma_rate = 0.0f;
                        last_sample_pct = 0.0f;
                    }
                }
                pct = clampf(v / 100.0f, 0.0f, 1.0f);
                while (*endp == ' ') ++endp;
                if (*endp) {
                    status = sanitize_display_text(endp);
                }
            } else {
                status = sanitize_display_text(s);
            }
        }
    };

    bool running = true;
    bool cancelled = false;
    bool has_pending_ev = false;
    SDL_Event pending_ev{};
    int settle_frames = 4;
    (void)window;

    while (running) {
        const Uint64 frame_start_ms = SDL_GetTicks();
        SDL_Event event;
        auto handle_prog_event = [&](const SDL_Event &ev) {
            settle_frames = 3;
            ImGui_ImplSDL3_ProcessEvent(&ev);
            if (ev.type == SDL_EVENT_QUIT) {
                cancelled = !finished;
                running = false;
            } else if (ev.type == SDL_EVENT_KEY_DOWN) {
                if (ev.key.key == SDLK_T && (ev.key.mod & SDL_KMOD_CTRL)) {
                    theme_idx = (theme_idx + 1) % kNumThemes;
                    theme = resolve_theme(kThemeNames[theme_idx]);
                    apply_base_style(ImGui::GetStyle(), theme);
                    theme_toast_saved = false;
                    theme_toast_ms = SDL_GetTicks();
                } else if (ev.key.key == SDLK_Y && (ev.key.mod & SDL_KMOD_CTRL)) {
                    set_ui_style_index(g_ui_style_idx + 1);
                    theme_toast_saved = false;
                    theme_toast_ms = SDL_GetTicks();
                } else if (ev.key.key == SDLK_S && (ev.key.mod & SDL_KMOD_CTRL)) {
                    if (persist_theme_to_env(kThemeNames[theme_idx])) {
                        theme_toast_saved = true;
                        theme_toast_ms = SDL_GetTicks();
                    }
                } else if (ev.key.key == SDLK_ESCAPE) {
                    cancelled = !finished;
                    running = false;
                } else if (ev.key.key == SDLK_UP || ev.key.key == SDLK_K) {
                    log_scroll_delta_rows -= 2;
                    auto_follow = false;
                } else if (ev.key.key == SDLK_DOWN || ev.key.key == SDLK_J) {
                    log_scroll_delta_rows += 2;
                } else if (ev.key.key == SDLK_PAGEUP) {
                    log_scroll_delta_rows -= 8;
                    auto_follow = false;
                } else if (ev.key.key == SDLK_PAGEDOWN) {
                    log_scroll_delta_rows += 8;
                } else if (ev.key.key == SDLK_HOME ||
                           (ev.key.key == SDLK_G && !(ev.key.mod & SDL_KMOD_SHIFT))) {
                    log_scroll_jump = -1;
                    auto_follow = false;
                } else if (ev.key.key == SDLK_END ||
                           (ev.key.key == SDLK_G && (ev.key.mod & SDL_KMOD_SHIFT))) {
                    log_scroll_jump = 1;
                    auto_follow = true;
                } else if (finished &&
                           (ev.key.key == SDLK_RETURN ||
                            ev.key.key == SDLK_KP_ENTER ||
                            ev.key.key == SDLK_SPACE)) {
                    running = false;
                }
            } else if (ev.type == SDL_EVENT_MOUSE_WHEEL && ev.wheel.y > 0.0f) {
                auto_follow = false;
            }
        };
        if (has_pending_ev) {
            has_pending_ev = false;
            handle_prog_event(pending_ev);
        }
        while (SDL_PollEvent(&event)) {
            handle_prog_event(event);
        }

        if (!feed_eof && feed_fd >= 0) {
            char buf[2048];
            for (;;) {
                const ssize_t n = read(feed_fd, buf, sizeof(buf));
                if (n > 0) {
                    seen_writer = true;
                    line_buf.append(buf, (size_t)n);
                    size_t nl;
                    while ((nl = line_buf.find('\n')) != std::string::npos) {
                        handle_line(line_buf.substr(0, nl));
                        line_buf.erase(0, nl + 1);
                    }
                } else if (n == 0) {
                    if (!feed_is_fifo || seen_writer) {
                        if (!line_buf.empty()) {
                            handle_line(line_buf);
                            line_buf.clear();
                        }
                        feed_eof = true;
                        if (!finished) {
                            finished = true;
                            finished_at_ms = SDL_GetTicks();
                            if (!had_error && pct >= 0.99f) {
                                pct = 1.0f;
                            }
                        }
                    }
                    break;
                } else {
                    if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
                        break;
                    }
                    feed_eof = true;
                    break;
                }
            }
        }

        const Uint64 now_ms = SDL_GetTicks();
        const float dt = clampf((float)(now_ms - last_tick_ms) / 1000.0f, 0.001f, 0.1f);
        last_tick_ms = now_ms;
        const float now_sec = (float)now_ms * 0.001f;

        /* Smooth exponential bar interpolation (snap within ~0.2% to avoid sub-pixel tail churn) */
        const float alpha = 1.0f - std::exp(-13.0f * dt);
        display_pct += (pct - display_pct) * alpha;
        if (std::fabs(pct - display_pct) < 0.0025f) display_pct = pct;
        display_sub_pct += (sub_pct - display_sub_pct) * (1.0f - std::exp(-16.0f * dt));
        if (std::fabs(sub_pct - display_sub_pct) < 0.0025f) display_sub_pct = sub_pct;

        /* Sample automatic velocity (%/s, or events/s while indeterminate) every ~160ms */
        if (!explicit_rate && !finished && (now_ms - last_sample_ms) >= 160) {
            const float dsec = (float)(now_ms - last_sample_ms) * 0.001f;
            if (indeterminate) {
                const float ev_rate = (float)(total_log_events - last_sample_logs) / std::max(0.05f, dsec);
                push_spark(ev_rate);
                last_sample_logs = total_log_events;
            } else {
                /* Combine main bar progress + sub-bar delta so downloads visibly pulse */
                const float cur_eff = pct + (sub_active ? sub_pct * 0.08f : 0.0f);
                float vel = (cur_eff - last_sample_pct) * 100.0f / std::max(0.05f, dsec);
                if (vel < 0.0f) vel = ewma_rate * 0.6f;
                push_spark(vel);
                last_sample_pct = cur_eff;
            }
            last_sample_ms = now_ms;
        }

        if (finished && !cfg.wait_on_done) {
            if (cfg.auto_close_ms == 0 ||
                (int)(now_ms - finished_at_ms) >= cfg.auto_close_ms) {
                running = false;
            }
        }

        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        font = font_for_style(g_ui_style, g_era_fonts.sans ? g_era_fonts.sans : font);

        const ImGuiViewport *vp = ImGui::GetMainViewport();
        font_size = responsive_font_size(cfg, base_font_size, (int)vp->WorkSize.x, (int)vp->WorkSize.y);
        ImGui::SetNextWindowPos(vp->WorkPos);
        ImGui::SetNextWindowSize(vp->WorkSize);
        ImGui::Begin("##progress_canvas", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoBackground);

        ImDrawList *dl = ImGui::GetWindowDrawList();
        const float ideal_card_h = clampf(font_size * 20.5f + (float)std::min(logs.size(), (size_t)8) * font_size * 0.90f,
                                          font_size * 18.0f, font_size * 30.0f);
        ImVec2 cmin, cmax;
        compute_glass_card_bounds(vp->WorkPos, vp->WorkSize, cmin, cmax, ideal_card_h);

        const float cw = cmax.x - cmin.x;
        const float ch = cmax.y - cmin.y;
        const float pad_x = clampf(cw * 0.032f, 18.0f, 34.0f);
        const float pad_y = clampf(ch * 0.032f, 16.0f, 28.0f);
        const float ix0 = cmin.x + pad_x;
        const float ix1 = cmax.x - pad_x;
        const float iw = ix1 - ix0;
        float y = cmin.y + pad_y;

        /* --- Header Row: Status Icon + Hero Title + Elapsed/ETA Pills --- */
        const float title_sz = font_size * 1.22f;
        const float badge_sz = font_size * 0.68f;
        const float icon_r = title_sz * 0.38f;
        const ImVec2 icon_c(ix0 + icon_r + 2.0f, y + title_sz * 0.50f);

        if (!finished) {
            draw_vec_icon(dl, icon_c, icon_r, VecIcon::Spinner, theme.accent2, now_sec);
        } else if (had_error) {
            draw_vec_icon(dl, icon_c, icon_r, VecIcon::Cross, theme.err, now_sec);
        } else {
            /* Completion emerald pulse ring */
            const float age = (float)(now_ms - finished_at_ms) * 0.001f;
            if (age < 0.75f) {
                const float t = age / 0.75f;
                dl->AddCircle(icon_c, icon_r * (1.0f + t * 1.35f),
                              u32(with_alpha(theme.ok, (1.0f - t) * 0.55f)), 32, 2.0f);
            }
            draw_vec_icon(dl, icon_c, icon_r, VecIcon::Check, theme.ok, now_sec);
        }

        /* Right-aligned elapsed + ETA pills */
        const double elapsed_s = (double)((finished ? finished_at_ms : now_ms) - start_ms) / 1000.0;
        char el_buf[32];
        format_mmss(el_buf, sizeof(el_buf), elapsed_s);
        char el_pill[48];
        std::snprintf(el_pill, sizeof(el_pill), "Elapsed %s", el_buf);
        const ImVec2 el_tsz = font->CalcTextSizeA(badge_sz, FLT_MAX, 0.0f, el_pill);
        const float el_w = el_tsz.x + badge_sz * 1.16f;
        float right_x = ix1 - el_w;
        draw_pill_badge(dl, font, badge_sz, ImVec2(right_x, y + (title_sz - badge_sz * 1.48f) * 0.5f),
                        el_pill, theme.surface, theme.border, theme.text_muted);

        if (!finished && !indeterminate && pct > 0.02f && pct < 0.995f && elapsed_s > 0.6) {
            const double eta_s = elapsed_s * ((1.0 - (double)pct) / (double)pct);
            char eta_t[32], eta_pill[48];
            format_mmss(eta_t, sizeof(eta_t), eta_s);
            std::snprintf(eta_pill, sizeof(eta_pill), "ETA %s", eta_t);
            const ImVec2 et_tsz = font->CalcTextSizeA(badge_sz, FLT_MAX, 0.0f, eta_pill);
            const float et_w = et_tsz.x + badge_sz * 1.16f;
            right_x -= (et_w + 8.0f);
            draw_pill_badge(dl, font, badge_sz, ImVec2(right_x, y + (title_sz - badge_sz * 1.48f) * 0.5f),
                            eta_pill, with_alpha(theme.accent, 0.14f),
                            with_alpha(theme.accent, 0.40f), theme.accent);
        } else if (finished) {
            const char *st_pill = had_error ? "Failed" : "Complete";
            const ImVec4 st_col = had_error ? theme.err : theme.ok;
            const ImVec2 st_tsz = font->CalcTextSizeA(badge_sz, FLT_MAX, 0.0f, st_pill);
            const float st_w = st_tsz.x + badge_sz * 1.16f;
            right_x -= (st_w + 8.0f);
            draw_pill_badge(dl, font, badge_sz, ImVec2(right_x, y + (title_sz - badge_sz * 1.48f) * 0.5f),
                            st_pill, with_alpha(st_col, 0.16f),
                            with_alpha(st_col, 0.48f), st_col);
        }

        const float title_x = icon_c.x + icon_r + 12.0f;
        const float title_max_w = std::max(80.0f, right_x - title_x - 14.0f);
        draw_text_ellipsis(dl, font, title_sz, ImVec2(title_x, y), title_max_w,
                           u32(theme.text), title);
        y += title_sz + 4.0f;

        if (!subtitle.empty()) {
            const float sub_sz = font_size * 0.78f;
            draw_text_ellipsis(dl, font, sub_sz, ImVec2(title_x, y), iw - (title_x - ix0),
                               u32(theme.text_muted), subtitle);
            y += sub_sz + 6.0f;
        }
        y += 8.0f;

        /* --- Primary Progress Card + Live Sparkline (side-by-side when wide enough) --- */
        const bool show_spark = (!cfg.indeterminate && iw >= 540.0f && ch >= 360.0f);
        const float spark_w = show_spark ? clampf(iw * 0.30f, 180.0f, 290.0f) : 0.0f;
        const float gap_x = show_spark ? 14.0f : 0.0f;
        const float bar_area_w = iw - spark_w - gap_x;

        const float status_sz = font_size * 0.88f;
        const float pct_sz = font_size * 1.10f;
        const float bar_h = clampf(font_size * 0.52f, 12.0f, 18.0f);
        const float sub_bar_h = clampf(font_size * 0.36f, 8.0f, 12.0f);
        const float sub_lbl_sz = font_size * 0.76f;

        const float block_top = y;
        const float box_pad_x = 16.0f;
        const float box_pad_y = 13.0f;
        float main_block_h = box_pad_y * 2.0f + pct_sz + 10.0f + bar_h;
        if (sub_active) {
            main_block_h += 14.0f + sub_lbl_sz + 7.0f + sub_bar_h;
        }

        const ImVec2 m0(ix0, block_top);
        const ImVec2 m1(ix0 + bar_area_w, block_top + main_block_h);
        draw_styled_well(dl, m0, m1, theme, false);

        float by = block_top + box_pad_y;
        const float bx0 = m0.x + box_pad_x;
        const float bx1 = m1.x - box_pad_x;

        /* Primary bar header row: Status on left, crisp tabular % (or "Live" comet badge) on right */
        char pct_buf[24];
        if (indeterminate && !finished) {
            std::snprintf(pct_buf, sizeof(pct_buf), "Live");
        } else {
            std::snprintf(pct_buf, sizeof(pct_buf), "%d%%", (int)std::lroundf(display_pct * 100.0f));
        }
        const ImVec2 pct_tsz = font->CalcTextSizeA(pct_sz, FLT_MAX, 0.0f, pct_buf);
        const ImVec4 pct_col = had_error ? theme.err
                                         : (finished ? theme.ok
                                                     : (indeterminate ? theme.accent2 : theme.heading));
        dl->AddText(font, pct_sz, ImVec2(bx1 - pct_tsz.x, by), u32(pct_col), pct_buf);

        const float st_max_w = std::max(40.0f, (bx1 - pct_tsz.x - 14.0f) - bx0);
        draw_text_ellipsis(dl, font, status_sz,
                           ImVec2(bx0, by + (pct_sz - status_sz) * 0.65f),
                           st_max_w, u32(theme.text), status);
        by += pct_sz + 10.0f;

        /* Liquid-gradient primary bar (or luminous sliding comet while indeterminate) */
        const ImVec4 c_l = had_error ? theme.err : (finished ? theme.ok : theme.accent);
        const ImVec4 c_r = had_error ? lerp_col(theme.err, theme.warn, 0.35f)
                                     : (finished ? theme.accent2 : theme.accent2);
        if (indeterminate && !finished) {
            draw_comet_bar(dl, ImVec2(bx0, by), ImVec2(bx1, by + bar_h),
                           c_l, c_r, theme, now_sec);
        } else {
            draw_liquid_bar(dl, ImVec2(bx0, by), ImVec2(bx1, by + bar_h),
                            display_pct, c_l, c_r, theme, now_sec, !finished);
        }
        by += bar_h;

        /* Optional secondary bar (clean label left, tabular %/size right — zero overlap!) */
        if (sub_active) {
            by += 14.0f;
            std::string sub_badge;
            const std::string clean_lbl = clean_sub_label(sub_label, sub_badge);
            char sub_right[48];
            if (!sub_badge.empty()) {
                std::snprintf(sub_right, sizeof(sub_right), "%s", sub_badge.c_str());
            } else {
                std::snprintf(sub_right, sizeof(sub_right), "%d%%",
                              (int)std::lroundf(display_sub_pct * 100.0f));
            }
            const ImVec2 sr_sz = font->CalcTextSizeA(sub_lbl_sz, FLT_MAX, 0.0f, sub_right);
            dl->AddText(font, sub_lbl_sz, ImVec2(bx1 - sr_sz.x, by),
                        u32(theme.accent2), sub_right);
            draw_text_ellipsis(dl, font, sub_lbl_sz, ImVec2(bx0, by),
                               std::max(40.0f, (bx1 - sr_sz.x - 12.0f) - bx0),
                               u32(theme.text_muted), clean_lbl);
            by += sub_lbl_sz + 7.0f;

            draw_liquid_bar(dl, ImVec2(bx0, by), ImVec2(bx1, by + sub_bar_h),
                            display_sub_pct, theme.accent2, theme.accent, theme,
                            now_sec, !finished);
        }

        /* Live throughput sparkline card right beside the progress box */
        if (show_spark) {
            char m_buf[48];
            const char *spark_lbl = "VELOCITY";
            if (explicit_rate) {
                std::snprintf(m_buf, sizeof(m_buf), "%.1f %s", ewma_rate, rate_unit.c_str());
                spark_lbl = "THROUGHPUT";
            } else if (indeterminate && !finished) {
                std::snprintf(m_buf, sizeof(m_buf), "%.1f /s", ewma_rate);
                spark_lbl = "ACTIVITY";
            } else {
                std::snprintf(m_buf, sizeof(m_buf), "%.1f %%/s", ewma_rate);
            }
            draw_sparkline_panel(dl, font, font_size,
                                 ImVec2(m1.x + gap_x, block_top),
                                 ImVec2(ix1, block_top + main_block_h),
                                 spark_ring, spark_head, spark_count,
                                 spark_lbl, m_buf, theme);
        }

        y = block_top + main_block_h + 14.0f;

        /* --- Footer metrics & layout reserve --- */
        const float footer_h = std::max(font_size * 1.45f, 38.0f);
        const float log_bottom = cmax.y - pad_y - footer_h - 10.0f;

        /* --- Activity Log Card --- */
        if (log_bottom > y + 48.0f) {
            const ImVec2 l0(ix0, y);
            const ImVec2 l1(ix1, log_bottom);
            draw_styled_well(dl, l0, l1, theme, false);

            const float hdr_sz = font_size * 0.66f;
            const float hdr_h = hdr_sz + 14.0f;
            dl->AddText(font, hdr_sz, ImVec2(l0.x + 14.0f, l0.y + 8.0f),
                        u32(theme.text_muted), "ACTIVITY");
            char cnt_buf[32];
            std::snprintf(cnt_buf, sizeof(cnt_buf), "%llu events", (unsigned long long)total_log_events);
            const ImVec2 csz = font->CalcTextSizeA(hdr_sz, FLT_MAX, 0.0f, cnt_buf);
            const float cnt_x = l1.x - 14.0f - csz.x;
            dl->AddText(font, hdr_sz, ImVec2(cnt_x, l0.y + 8.0f),
                        u32(with_alpha(theme.text_muted, 0.75f)), cnt_buf);
            if (!auto_follow && log_has_overflow) {
                const char *p_txt = "Paused · G to follow";
                const float p_sz = font_size * 0.60f;
                const ImVec2 p_tsz = font->CalcTextSizeA(p_sz, FLT_MAX, 0.0f, p_txt);
                const float p_w = p_tsz.x + p_sz * 1.16f;
                const float p_h = p_sz * 1.48f;
                draw_pill_badge(dl, font, p_sz,
                                ImVec2(cnt_x - p_w - 10.0f, l0.y + (hdr_h - p_h) * 0.5f),
                                p_txt, with_alpha(theme.warn, 0.16f),
                                with_alpha(theme.warn, 0.48f), theme.warn);
            }
            dl->AddLine(ImVec2(l0.x + 1.0f, l0.y + hdr_h),
                        ImVec2(l1.x - 1.0f, l0.y + hdr_h),
                        u32(with_alpha(theme.border, 0.65f)), 1.0f);

            const float log_view_h = (l1.y - l0.y) - hdr_h - 10.0f;
            ImGui::SetCursorScreenPos(ImVec2(l0.x + 8.0f, l0.y + hdr_h + 4.0f));
            ImGui::BeginChild("##progress_logs",
                              ImVec2((l1.x - l0.x) - 20.0f, log_view_h),
                              0, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar);
            ImDrawList *cdl = ImGui::GetWindowDrawList();
            const float log_sz = font_size * 0.78f;
            const float ts_sz = font_size * 0.62f;
            const float row_h = log_sz * 1.48f;
            const float sp_y = ImGui::GetStyle().ItemSpacing.y;
            const float row_step = row_h + sp_y;
            const float row_w = ImGui::GetContentRegionAvail().x;
            const size_t n_logs = logs.size();
            const float total_h = (n_logs > 0) ? ((float)n_logs * row_step - sp_y) : 0.0f;
            const float max_scroll = std::max(0.0f, total_h - log_view_h);
            log_has_overflow = (max_scroll > 1.0f);

            /* Reserve exact virtual scroll height once and viewport-cull to visible rows only */
            const ImVec2 base_pos = ImGui::GetCursorScreenPos();
            if (total_h > 0.0f) {
                ImGui::Dummy(ImVec2(row_w, total_h));
            }
            const float cur_scroll = ImGui::GetScrollY();
            if (log_scroll_jump < 0) {
                ImGui::SetScrollY(0.0f);
                auto_follow = false;
                log_scroll_jump = 0;
                log_scroll_delta_rows = 0;
            } else if (log_scroll_jump > 0) {
                ImGui::SetScrollY(max_scroll);
                auto_follow = true;
                log_scroll_jump = 0;
                log_scroll_delta_rows = 0;
                scroll_bottom = false;
            } else if (log_scroll_delta_rows != 0) {
                const float target_y = clampf(cur_scroll + (float)log_scroll_delta_rows * row_step,
                                              0.0f, max_scroll);
                ImGui::SetScrollY(target_y);
                if (target_y >= max_scroll - 2.0f) {
                    auto_follow = true;
                }
                log_scroll_delta_rows = 0;
            } else if (auto_follow && scroll_bottom) {
                ImGui::SetScrollY(max_scroll);
                scroll_bottom = false;
            } else if (!auto_follow && max_scroll > 1.0f && cur_scroll >= max_scroll - 2.0f) {
                auto_follow = true;
            }
            const size_t first_vis = (n_logs > 0 && cur_scroll > 0.0f)
                ? std::min(n_logs, (size_t)std::floor(cur_scroll / row_step))
                : 0;
            const size_t last_vis = (n_logs > 0)
                ? std::min(n_logs, (size_t)std::ceil((cur_scroll + log_view_h) / row_step) + 1)
                : 0;

            for (size_t i = first_vis; i < last_vis; ++i) {
                const ParsedLog &pl = logs[i];
                const float fade = clampf((float)(now_ms - pl.added_ms) / 160.0f, 0.0f, 1.0f);
                const ImVec2 rp(base_pos.x, base_pos.y + (float)i * row_step);
                const float ir = log_sz * 0.34f;
                const ImVec2 ic(rp.x + ir + 8.0f, rp.y + row_h * 0.50f);
                draw_vec_icon(cdl, ic, ir, pl.icon, with_alpha(pl.col, fade), now_sec);

                /* Subtle relative timestamp on the right edge of each log row */
                char rel_t[16], rel_buf[20];
                const double rel_s = (pl.added_ms >= start_ms) ? (double)(pl.added_ms - start_ms) / 1000.0 : 0.0;
                format_mmss(rel_t, sizeof(rel_t), rel_s);
                std::snprintf(rel_buf, sizeof(rel_buf), "+%s", rel_t);
                const ImVec2 rts = font->CalcTextSizeA(ts_sz, FLT_MAX, 0.0f, rel_buf);
                const float ts_x = rp.x + row_w - rts.x - 6.0f;
                cdl->AddText(font, ts_sz, ImVec2(ts_x, rp.y + (row_h - ts_sz) * 0.5f),
                             u32(with_alpha(theme.text_muted, 0.58f * fade)), rel_buf);

                const float tx = ic.x + ir + 10.0f;
                const ImVec4 txt_col = (pl.icon == VecIcon::Cross)
                                           ? with_alpha(theme.err, fade)
                                           : with_alpha(theme.text, fade * 0.92f);
                draw_text_ellipsis(cdl, font, log_sz,
                                   ImVec2(tx, rp.y + (row_h - log_sz) * 0.5f),
                                   std::max(40.0f, ts_x - tx - 10.0f),
                                   u32(txt_col), pl.text);
            }
            const float log_scroll_y = ImGui::GetScrollY();
            const float log_scroll_max = ImGui::GetScrollMaxY();
            ImGui::EndChild();

            if (log_scroll_max > 1.0f) {
                const float sb_w = 4.0f;
                const float sb_x0 = l1.x - 8.0f;
                const float sb_y0 = l0.y + hdr_h + 6.0f;
                const float sb_y1 = l1.y - 8.0f;
                const float track_h = std::max(18.0f, sb_y1 - sb_y0);
                const float ratio = clampf(log_view_h / (log_view_h + log_scroll_max), 0.12f, 1.0f);
                const float thumb_h = clampf(track_h * ratio, 18.0f, track_h);
                const float frac = clampf(log_scroll_y / log_scroll_max, 0.0f, 1.0f);
                const float ty0 = sb_y0 + (track_h - thumb_h) * frac;
                dl->AddRectFilled(ImVec2(sb_x0, sb_y0), ImVec2(sb_x0 + sb_w, sb_y1),
                                  u32(with_alpha(theme.border, 0.35f)), sb_w * 0.5f);
                dl->AddRectFilled(ImVec2(sb_x0, ty0), ImVec2(sb_x0 + sb_w, ty0 + thumb_h),
                                  u32(with_alpha(theme.accent, 0.72f)), sb_w * 0.5f);
                if (log_scroll_y > 1.0f) {
                    dl->AddRectFilledMultiColor(
                        ImVec2(l0.x + 2.0f, l0.y + hdr_h + 2.0f),
                        ImVec2(l1.x - 12.0f, l0.y + hdr_h + 22.0f),
                        u32(with_alpha(theme.well_bg, 0.94f)), u32(with_alpha(theme.well_bg, 0.94f)),
                        u32(with_alpha(theme.well_bg, 0.0f)),  u32(with_alpha(theme.well_bg, 0.0f)));
                }
                if (log_scroll_y < log_scroll_max - 1.0f) {
                    dl->AddRectFilledMultiColor(
                        ImVec2(l0.x + 2.0f, l1.y - 22.0f),
                        ImVec2(l1.x - 12.0f, l1.y - 2.0f),
                        u32(with_alpha(theme.well_bg, 0.0f)),  u32(with_alpha(theme.well_bg, 0.0f)),
                        u32(with_alpha(theme.well_bg, 0.94f)), u32(with_alpha(theme.well_bg, 0.94f)));
                }
            }
        }

        /* --- Footer Row --- */
        const float fy = cmax.y - pad_y - footer_h;
        dl->AddLine(ImVec2(ix0, fy - 6.0f), ImVec2(ix1, fy - 6.0f),
                    u32(with_alpha(theme.border, 0.55f)), 1.0f);

        const float hint_sz = font_size * 0.70f;
        const float key_y = fy + (footer_h - hint_sz * 1.42f) * 0.5f;
        const float lbl_y = fy + (footer_h - hint_sz) * 0.5f;

        if (!finished) {
            float kx = ix0;
            kx += draw_keycap(dl, font, hint_sz, ImVec2(kx, key_y), "Esc", theme) + 8.0f;
            const ImVec2 csz_k = font->CalcTextSizeA(hint_sz, FLT_MAX, 0.0f, "Cancel");
            dl->AddText(font, hint_sz, ImVec2(kx, lbl_y), u32(theme.text_muted), "Cancel");
            kx += csz_k.x + 16.0f;
            kx += draw_keycap(dl, font, hint_sz, ImVec2(kx, key_y), "^T", theme) + 8.0f;
            const ImVec2 tsz_k = font->CalcTextSizeA(hint_sz, FLT_MAX, 0.0f, "Theme");
            dl->AddText(font, hint_sz, ImVec2(kx, lbl_y), u32(theme.text_muted), "Theme");
            if (log_has_overflow) {
                kx += tsz_k.x + 16.0f;
                kx += draw_keycap(dl, font, hint_sz, ImVec2(kx, key_y), "j/k", theme) + 8.0f;
                dl->AddText(font, hint_sz, ImVec2(kx, lbl_y), u32(theme.text_muted), "Scroll");
            }
        } else {
            char done_msg[96];
            if (had_error) {
                std::snprintf(done_msg, sizeof(done_msg), "Finished with errors in %s", el_buf);
            } else {
                std::snprintf(done_msg, sizeof(done_msg), "Completed in %s", el_buf);
            }
            dl->AddText(font, hint_sz, ImVec2(ix0, lbl_y),
                        u32(had_error ? theme.err : theme.ok), done_msg);

            if (cfg.wait_on_done) {
                const float btn_w = std::max(108.0f, font_size * 3.8f);
                const float btn_h = footer_h * 0.86f;
                const ImVec2 bp0(ix1 - btn_w, fy + (footer_h - btn_h) * 0.5f);
                const ImVec2 bp1(ix1, bp0.y + btn_h);
                ImGui::SetCursorScreenPos(bp0);
                if (ImGui::InvisibleButton("##close_btn", ImVec2(btn_w, btn_h))) {
                    running = false;
                }
                const bool hov = ImGui::IsItemHovered();
                const ImVec4 bc = had_error ? theme.err : (hov ? theme.accent_hover : theme.accent);
                dl->AddRectFilled(bp0, bp1, u32(bc), btn_h * 0.5f);
                const float bsz = font_size * 0.82f;
                const ImVec2 tsz = font->CalcTextSizeA(bsz, FLT_MAX, 0.0f, "Close");
                dl->AddText(font, bsz,
                            ImVec2(bp0.x + (btn_w - tsz.x) * 0.5f, bp0.y + (btn_h - tsz.y) * 0.5f),
                            u32(theme.accent_text), "Close");
            } else if (cfg.auto_close_ms > 0) {
                const int rem = std::max(0, cfg.auto_close_ms - (int)(now_ms - finished_at_ms));
                char ac_buf[48];
                std::snprintf(ac_buf, sizeof(ac_buf), "Closing in %.1fs...", (double)rem / 1000.0);
                const ImVec2 asz = font->CalcTextSizeA(hint_sz, FLT_MAX, 0.0f, ac_buf);
                dl->AddText(font, hint_sz, ImVec2(ix1 - asz.x, lbl_y),
                            u32(theme.text_muted), ac_buf);
            }
        }

        const bool toast_visible = draw_theme_toast(dl, font, font_size, cmin, cmax,
                                                    theme, theme_idx, theme_toast_ms, now_ms,
                                                    theme_toast_saved);

        ImGui::End();

        ImGui::Render();
        int cur_w = 0, cur_h = 0;
        SDL_GetCurrentRenderOutputSize(renderer, &cur_w, &cur_h);
        if (!glass_cache.blit(renderer, theme, theme_idx, cur_w, cur_h, ideal_card_h)) {
            SDL_SetRenderDrawColorFloat(renderer, theme.bg_bot.x, theme.bg_bot.y, theme.bg_bot.z, 1.0f);
            SDL_RenderClear(renderer);
        }
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
        SDL_RenderPresent(renderer);

        if (!running) break;
        if (settle_frames > 0) --settle_frames;
        const bool bars_moving = (std::fabs(pct - display_pct) >= 0.0025f) ||
                                 (std::fabs(sub_pct - display_sub_pct) >= 0.0025f);
        const bool log_fading = !logs.empty() && (SDL_GetTicks() - logs.back().added_ms) < 200;
        const bool pulse_active = finished && !had_error && (SDL_GetTicks() - finished_at_ms) < 800;
        const bool high_rate = bars_moving || log_fading || toast_visible || pulse_active || (settle_frames > 0);
        const bool prog_animating = !finished || (cfg.auto_close_ms > 0 && !had_error) || high_rate;
        if (prog_animating) {
            static const bool over_ssh = (std::getenv("SSH_CONNECTION") != nullptr);
            /* 33ms (30fps) on active bar glides (24fps over SSH), 42ms (24fps) ambient shimmer
             * (50ms over SSH) — poll() wakes in <0.1ms whenever new FIFO data or input arrives. */
            const Uint64 budget_ms = high_rate ? (over_ssh ? 33 : 25) : (over_ssh ? 50 : 42);
            const Uint64 elapsed = SDL_GetTicks() - frame_start_ms;
            if (elapsed < budget_ms) {
                const int wfd = (!feed_eof && feed_fd >= 0) ? feed_fd : -1;
                if (wait_for_input_ms((int)(budget_ms - elapsed), &pending_ev, nullptr, wfd)) {
                    has_pending_ev = true;
                }
            }
        } else {
            while (running) {
                bool tty_wake = false;
                if (wait_for_input_ms(120, &pending_ev, &tty_wake, -1)) {
                    has_pending_ev = true;
                    break;
                }
                if (tty_wake) {
                    /* SIGWINCH or F10/F12 arrived: run settle frames so KITTY_HandleWinch
                     * fires after resize_settle_ms and reflows the card to the new pane size. */
                    SDL_RenderPresent(renderer);
                    for (int sf = 0; sf < 8 && running; ++sf) {
                        if (wait_for_input_ms(16, &pending_ev, nullptr, -1)) {
                            has_pending_ev = true;
                            break;
                        }
                    }
                    break;
                }
            }
        }
    }

    if (feed_fd >= 0) {
        close(feed_fd);
    }
    return cancelled ? kExitCancel : (had_error ? 1 : 0);
}

/* -------------------------------------------------------------------------
 * Interactive Raycast-style Picker mode (`sdlk ask`)
 * ------------------------------------------------------------------------- */

static int run_ask_mode(const AskConfig &cfg, const AskTheme &initial_theme,
                        SDL_Window *window, SDL_Renderer *renderer,
                        ImFont *font, float font_size)
{
    const float base_font_size = font_size;
    AskTheme theme = initial_theme;
    int theme_idx = theme_index_for_name(cfg.theme);
    Uint64 theme_toast_ms = 0;
    bool theme_toast_saved = false;
    GlassFrameCache glass_cache;
    const int nopt = (int)cfg.options.size();
    const int ntabs = (int)cfg.tabs.size();
    const bool use_tabs = (ntabs > 1);

    /* Auto-enable live preview pane if any option carries an image path or --preview is set */
    bool any_image = cfg.force_preview;
    for (int i = 0; i < nopt; ++i) {
        if (!cfg.options[(size_t)i].image_path.empty()) {
            any_image = true;
            break;
        }
    }

    std::vector<bool> selected((size_t)nopt, false);
    int active_tab = 0;
    int focus_global = (!cfg.tabs.empty() && !cfg.tabs[0].indices.empty())
                           ? cfg.tabs[0].indices[0]
                           : 0;
    bool ensure_focus_visible = false;
    if (!cfg.default_sel.empty() && nopt > 0) {
        int want_idx = -1;
        char *endp = nullptr;
        const long parsed = std::strtol(cfg.default_sel.c_str(), &endp, 10);
        if (endp && *endp == '\0' && parsed >= 0 && parsed < nopt) {
            want_idx = (int)parsed;
        } else {
            for (int i = 0; i < nopt; ++i) {
                if (cfg.options[(size_t)i].label == cfg.default_sel) {
                    want_idx = i;
                    break;
                }
            }
        }
        if (want_idx >= 0) {
            focus_global = want_idx;
            for (int t = 0; t < ntabs; ++t) {
                for (int idx : cfg.tabs[(size_t)t].indices) {
                    if (idx == want_idx) { active_tab = t; break; }
                }
            }
            ensure_focus_visible = true;
        }
    }
    if (!cfg.multi && nopt > 0) {
        if (!cfg.preselected.empty()) {
            const std::string &tok = cfg.preselected[0];
            for (int i = 0; i < nopt; ++i) {
                if (cfg.options[(size_t)i].label == tok || cfg.options[(size_t)i].raw == tok) {
                    focus_global = i;
                    break;
                }
            }
        }
        selected[(size_t)focus_global] = true;
    } else if (cfg.multi && !cfg.preselected.empty() && nopt > 0) {
        int pre_cnt = 0;
        int first_pre = -1;
        for (size_t pi = 0; pi < cfg.preselected.size(); ++pi) {
            if (cfg.multi_limit > 0 && pre_cnt >= cfg.multi_limit) break;
            const std::string &tok = cfg.preselected[pi];
            int want_idx = -1;
            char *endp = nullptr;
            const long parsed = std::strtol(tok.c_str(), &endp, 10);
            if (endp && *endp == '\0' && parsed >= 0 && parsed < nopt) {
                want_idx = (int)parsed;
            } else {
                for (int i = 0; i < nopt; ++i) {
                    if (cfg.options[(size_t)i].label == tok || cfg.options[(size_t)i].raw == tok) {
                        want_idx = i;
                        break;
                    }
                }
            }
            if (want_idx >= 0 && !selected[(size_t)want_idx]) {
                selected[(size_t)want_idx] = true;
                ++pre_cnt;
                if (first_pre < 0) first_pre = want_idx;
            }
        }
        if (first_pre >= 0 && cfg.default_sel.empty()) {
            focus_global = first_pre;
            ensure_focus_visible = true;
        }
    }

    auto count_selected = [&]() -> int {
        int c = 0;
        for (int i = 0; i < nopt; ++i) {
            if (selected[(size_t)i]) ++c;
        }
        return c;
    };
    auto try_toggle_multi = [&](int g) {
        if (g < 0 || g >= nopt) return;
        if (selected[(size_t)g]) {
            selected[(size_t)g] = false;
        } else if (cfg.multi_limit <= 0 || count_selected() < cfg.multi_limit) {
            selected[(size_t)g] = true;
        }
    };

    bool search_open = cfg.start_filter;
    bool swallow_next_slash = false;
    std::string search_query;

    /* Smooth spring-eased animation state */
    float anim_tab_x = -1.0f;
    float anim_tab_w = 0.0f;
    float anim_focus_y = -1.0f;
    bool scroll_target_active = false;
    float target_scroll_y = 0.0f;
    int prev_preview_idx = focus_global;
    Uint64 preview_changed_ms = 0;
    Uint64 last_tick_ms = SDL_GetTicks();

    PreviewCache previews(renderer);
    SDL_StartTextInput(window);

    bool done = false;
    bool confirmed = false;
    bool cancelled = false;

    struct VisRow {
        int global_idx;
        int score;
        std::vector<int> hits;
    };

    auto build_visible = [&](int tab_idx) -> std::vector<VisRow> {
        std::vector<VisRow> rows;
        const AskTab &tab = cfg.tabs[(size_t)tab_idx];
        for (size_t k = 0; k < tab.indices.size(); ++k) {
            const int g = tab.indices[k];
            const AskOption &opt = cfg.options[(size_t)g];
            FuzzyResult fr = fuzzy_match(search_query, opt.label, opt.subtitle);
            if (fr.matched) {
                VisRow vr;
                vr.global_idx = g;
                vr.score = fr.score;
                vr.hits.swap(fr.label_hits);
                rows.push_back(std::move(vr));
            }
        }
        if (!search_query.empty()) {
            std::stable_sort(rows.begin(), rows.end(),
                             [](const VisRow &a, const VisRow &b) { return a.score > b.score; });
        }
        return rows;
    };

    auto set_single_focus = [&](int g) {
        focus_global = g;
        if (!cfg.multi) {
            for (int i = 0; i < nopt; ++i) {
                selected[(size_t)i] = (i == g);
            }
        }
    };

    auto switch_tab = [&](int next_tab) {
        if (!use_tabs) return;
        next_tab = (next_tab % ntabs + ntabs) % ntabs;
        if (next_tab == active_tab) return;
        active_tab = next_tab;
        search_query.clear();
        search_open = false;
        anim_focus_y = -1.0f;
        scroll_target_active = false;
        const AskTab &tab = cfg.tabs[(size_t)active_tab];
        if (!tab.indices.empty()) {
            bool in_tab = false;
            for (int idx : tab.indices) {
                if (idx == focus_global) {
                    in_tab = true;
                    break;
                }
            }
            if (!in_tab) {
                set_single_focus(tab.indices[0]);
            }
        }
        ensure_focus_visible = true;
    };

    bool has_pending_ev = false;
    SDL_Event pending_ev{};
    int settle_frames = 4;

    while (!done) {
        const Uint64 frame_start_ms = SDL_GetTicks();
        bool any_animating = false;
        std::vector<VisRow> vis = build_visible(active_tab);

        /* Ensure focus_global points to a visible row if any exist */
        int focus_vis_pos = -1;
        for (size_t k = 0; k < vis.size(); ++k) {
            if (vis[k].global_idx == focus_global) {
                focus_vis_pos = (int)k;
                break;
            }
        }
        if (focus_vis_pos < 0 && !vis.empty()) {
            focus_vis_pos = 0;
            set_single_focus(vis[0].global_idx);
        }

        SDL_Event event;
        auto next_event = [&](SDL_Event *out) -> bool {
            if (has_pending_ev) {
                has_pending_ev = false;
                *out = pending_ev;
                return true;
            }
            return SDL_PollEvent(out);
        };
        while (next_event(&event)) {
            settle_frames = 3;
            ImGui_ImplSDL3_ProcessEvent(&event);
            if (event.type == SDL_EVENT_QUIT) {
                cancelled = true;
                done = true;
            } else if (event.type == SDL_EVENT_TEXT_INPUT) {
                const char *txt = event.text.text;
                if (txt && txt[0]) {
                    if (swallow_next_slash && txt[0] == '/' && txt[1] == '\0') {
                        swallow_next_slash = false;
                    } else if (!search_open && txt[0] == '/' && txt[1] == '\0') {
                        search_open = true;
                        search_query.clear();
                    } else if (search_open) {
                        swallow_next_slash = false;
                        for (const char *p = txt; *p; ++p) {
                            const unsigned char ch = (unsigned char)*p;
                            if (ch >= 32 && ch < 127 && search_query.size() < 48) {
                                search_query.push_back((char)ch);
                            }
                        }
                        vis = build_visible(active_tab);
                        if (!vis.empty()) {
                            focus_vis_pos = 0;
                            set_single_focus(vis[0].global_idx);
                            ensure_focus_visible = true;
                        }
                    }
                }
            } else if (event.type == SDL_EVENT_KEY_DOWN) {
                const SDL_Keycode key = event.key.key;
                const SDL_Keymod mod = event.key.mod;

                if (key == SDLK_T && (mod & SDL_KMOD_CTRL)) {
                    theme_idx = (theme_idx + 1) % kNumThemes;
                    theme = resolve_theme(kThemeNames[theme_idx]);
                    apply_base_style(ImGui::GetStyle(), theme);
                    theme_toast_saved = false;
                    theme_toast_ms = SDL_GetTicks();
                } else if (key == SDLK_Y && (mod & SDL_KMOD_CTRL)) {
                    set_ui_style_index(g_ui_style_idx + 1);
                    theme_toast_saved = false;
                    theme_toast_ms = SDL_GetTicks();
                } else if (key == SDLK_S && (mod & SDL_KMOD_CTRL)) {
                    if (persist_theme_to_env(kThemeNames[theme_idx])) {
                        theme_toast_saved = true;
                        theme_toast_ms = SDL_GetTicks();
                    }
                } else if (cfg.multi && key == SDLK_A && (mod & SDL_KMOD_CTRL)) {
                    bool all_vis_sel = !vis.empty();
                    for (size_t i = 0; i < vis.size(); ++i) {
                        if (!selected[(size_t)vis[i].global_idx]) {
                            all_vis_sel = false;
                            break;
                        }
                    }
                    int cur_sel = count_selected();
                    const bool at_limit = (cfg.multi_limit > 0 && cur_sel >= cfg.multi_limit);
                    if (all_vis_sel || at_limit) {
                        for (size_t i = 0; i < vis.size(); ++i) {
                            selected[(size_t)vis[i].global_idx] = false;
                        }
                    } else {
                        for (size_t i = 0; i < vis.size(); ++i) {
                            const int g = vis[i].global_idx;
                            if (!selected[(size_t)g]) {
                                if (cfg.multi_limit > 0 && cur_sel >= cfg.multi_limit) break;
                                selected[(size_t)g] = true;
                                ++cur_sel;
                            }
                        }
                    }
                } else if (cfg.multi && key == SDLK_D && (mod & SDL_KMOD_CTRL)) {
                    std::fill(selected.begin(), selected.end(), false);
                } else if (key == SDLK_ESCAPE) {
                    if (search_open && !search_query.empty()) {
                        search_query.clear();
                        if (!cfg.start_filter) {
                            search_open = false;
                        }
                    } else if (search_open && !cfg.start_filter) {
                        search_open = false;
                    } else {
                        cancelled = true;
                        done = true;
                    }
                } else if (key == SDLK_RETURN || key == SDLK_KP_ENTER) {
                    int nsel = count_selected();
                    if (nsel == 0 && cfg.multi && focus_vis_pos >= 0 && focus_vis_pos < (int)vis.size()) {
                        try_toggle_multi(vis[(size_t)focus_vis_pos].global_idx);
                        nsel = count_selected();
                    }
                    if (nsel > 0) {
                        confirmed = true;
                        done = true;
                    }
                } else if (key == SDLK_UP || (!search_open && key == SDLK_K)) {
                    if (!vis.empty()) {
                        const int next = (focus_vis_pos <= 0) ? ((int)vis.size() - 1) : (focus_vis_pos - 1);
                        focus_vis_pos = next;
                        set_single_focus(vis[(size_t)next].global_idx);
                        ensure_focus_visible = true;
                    }
                } else if (key == SDLK_DOWN || (!search_open && key == SDLK_J)) {
                    if (!vis.empty()) {
                        const int next = (focus_vis_pos + 1) % (int)vis.size();
                        focus_vis_pos = next;
                        set_single_focus(vis[(size_t)next].global_idx);
                        ensure_focus_visible = true;
                    }
                } else if (key == SDLK_HOME || (!search_open && key == SDLK_G && !(mod & SDL_KMOD_SHIFT))) {
                    if (!vis.empty()) {
                        focus_vis_pos = 0;
                        set_single_focus(vis[0].global_idx);
                        ensure_focus_visible = true;
                    }
                } else if (key == SDLK_END || (!search_open && key == SDLK_G && (mod & SDL_KMOD_SHIFT))) {
                    if (!vis.empty()) {
                        focus_vis_pos = (int)vis.size() - 1;
                        set_single_focus(vis.back().global_idx);
                        ensure_focus_visible = true;
                    }
                } else if (key == SDLK_PAGEUP) {
                    if (!vis.empty()) {
                        const int next = std::max(0, focus_vis_pos - 5);
                        focus_vis_pos = next;
                        set_single_focus(vis[(size_t)next].global_idx);
                        ensure_focus_visible = true;
                    }
                } else if (key == SDLK_PAGEDOWN) {
                    if (!vis.empty()) {
                        const int next = std::min((int)vis.size() - 1, focus_vis_pos + 5);
                        focus_vis_pos = next;
                        set_single_focus(vis[(size_t)next].global_idx);
                        ensure_focus_visible = true;
                    }
                } else if (key == SDLK_TAB) {
                    if (use_tabs) {
                        switch_tab(active_tab + ((mod & SDL_KMOD_SHIFT) ? -1 : 1));
                        vis = build_visible(active_tab);
                    } else if (cfg.multi && focus_vis_pos >= 0 && focus_vis_pos < (int)vis.size()) {
                        try_toggle_multi(vis[(size_t)focus_vis_pos].global_idx);
                    }
                } else if (!search_open && use_tabs &&
                           (key == SDLK_LEFT || key == SDLK_LEFTBRACKET || key == SDLK_H)) {
                    switch_tab(active_tab - 1);
                    vis = build_visible(active_tab);
                } else if (!search_open && use_tabs &&
                           (key == SDLK_RIGHT || key == SDLK_RIGHTBRACKET || key == SDLK_L)) {
                    switch_tab(active_tab + 1);
                    vis = build_visible(active_tab);
                } else if (!search_open && (key == SDLK_SLASH || (key == SDLK_F && (mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI))))) {
                    search_open = true;
                    search_query.clear();
                    if (key == SDLK_SLASH) {
                        swallow_next_slash = true;
                    }
                } else if (search_open && key == SDLK_BACKSPACE) {
                    if (!search_query.empty()) {
                        search_query.pop_back();
                        vis = build_visible(active_tab);
                        if (!vis.empty()) {
                            focus_vis_pos = 0;
                            set_single_focus(vis[0].global_idx);
                        }
                    } else if (!cfg.start_filter) {
                        search_open = false;
                    }
                } else if (!search_open && cfg.confirm_mode && !cfg.multi && key == SDLK_Y && nopt >= 1) {
                    set_single_focus(0);
                    confirmed = true;
                    done = true;
                } else if (!search_open && cfg.confirm_mode && !cfg.multi && key == SDLK_N && nopt >= 2) {
                    set_single_focus(1);
                    confirmed = true;
                    done = true;
                } else if (!search_open && cfg.multi && key == SDLK_SPACE) {
                    if (focus_vis_pos >= 0 && focus_vis_pos < (int)vis.size()) {
                        try_toggle_multi(vis[(size_t)focus_vis_pos].global_idx);
                    }
                } else if (!search_open && key >= SDLK_1 && key <= SDLK_9) {
                    const int k = (int)(key - SDLK_1);
                    if (k < (int)vis.size()) {
                        const int g = vis[(size_t)k].global_idx;
                        focus_vis_pos = k;
                        if (cfg.multi) {
                            focus_global = g;
                            try_toggle_multi(g);
                        } else {
                            set_single_focus(g);
                        }
                        ensure_focus_visible = true;
                    }
                }
            }
        }

        const Uint64 now_ms = SDL_GetTicks();
        const float dt = clampf((float)(now_ms - last_tick_ms) / 1000.0f, 0.001f, 0.1f);
        last_tick_ms = now_ms;
        const float now_sec = (float)now_ms * 0.001f;

        if (focus_global != prev_preview_idx) {
            prev_preview_idx = focus_global;
            preview_changed_ms = now_ms;
        }

        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        font = font_for_style(g_ui_style, g_era_fonts.sans ? g_era_fonts.sans : font);

        const ImGuiViewport *vp = ImGui::GetMainViewport();
        font_size = responsive_font_size(cfg, base_font_size, (int)vp->WorkSize.x, (int)vp->WorkSize.y);
        ImGui::SetNextWindowPos(vp->WorkPos);
        ImGui::SetNextWindowSize(vp->WorkSize);
        ImGui::Begin("##ask_canvas", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoBackground);

        ImDrawList *dl = ImGui::GetWindowDrawList();
        bool any_sub_opt = false;
        for (int i = 0; i < nopt; ++i) {
            if (!cfg.options[(size_t)i].subtitle.empty()) { any_sub_opt = true; break; }
        }
        const float row_est = any_sub_opt ? (font_size * 2.75f) : (font_size * 1.95f);
        const float ideal_card_h = clampf(font_size * 6.5f + (use_tabs ? font_size * 2.0f : 0.0f) + (search_open ? font_size * 2.0f : 0.0f) +
                                          (float)std::max(3, (int)vis.size()) * row_est,
                                          any_image ? (font_size * 21.0f) : (font_size * 13.5f), font_size * 34.0f);
        ImVec2 cmin, cmax;
        compute_glass_card_bounds(vp->WorkPos, vp->WorkSize, cmin, cmax, ideal_card_h);

        const float cw = cmax.x - cmin.x;
        const float ch = cmax.y - cmin.y;
        const float pad_x = clampf(cw * 0.030f, 18.0f, 32.0f);
        const float pad_y = clampf(ch * 0.028f, 15.0f, 26.0f);
        const float ix0 = cmin.x + pad_x;
        const float ix1 = cmax.x - pad_x;
        const float iw = ix1 - ix0;
        float y = cmin.y + pad_y;

        int nsel = 0;
        for (int i = 0; i < nopt; ++i) {
            if (selected[(size_t)i]) ++nsel;
        }

        /* --- Header: Accent Pill Bar + Hero Geist Question + Mode/Search Pill --- */
        const float title_sz = font_size * 1.18f;
        const float badge_sz = font_size * 0.66f;

        /* Right-aligned mode pill (selected count in multi mode, Confirm badge, or pos/total) */
        char mode_buf[40];
        if (cfg.confirm_mode) {
            std::snprintf(mode_buf, sizeof(mode_buf), "Confirm");
        } else if (cfg.multi) {
            if (cfg.multi_limit > 0) {
                std::snprintf(mode_buf, sizeof(mode_buf), "%d / %d selected", nsel, cfg.multi_limit);
            } else if (nsel > 0) {
                std::snprintf(mode_buf, sizeof(mode_buf), "%d selected", nsel);
            } else {
                std::snprintf(mode_buf, sizeof(mode_buf), "Multi-select");
            }
        } else if (vis.size() > 6 && focus_vis_pos >= 0) {
            std::snprintf(mode_buf, sizeof(mode_buf), "%d / %zu", focus_vis_pos + 1, vis.size());
        } else {
            std::snprintf(mode_buf, sizeof(mode_buf), "%zu items", cfg.tabs[(size_t)active_tab].indices.size());
        }
        const ImVec2 msz = font->CalcTextSizeA(badge_sz, FLT_MAX, 0.0f, mode_buf);
        const float mode_w = msz.x + badge_sz * 1.16f;
        float right_x = ix1 - mode_w;
        const bool at_cap = cfg.multi && cfg.multi_limit > 0 && nsel >= cfg.multi_limit;
        const bool pill_accent = (cfg.multi && nsel > 0) || cfg.confirm_mode;
        const ImVec4 pill_col = at_cap ? theme.ok : theme.accent;
        draw_pill_badge(dl, font, badge_sz,
                        ImVec2(right_x, y + (title_sz - badge_sz * 1.48f) * 0.5f),
                        mode_buf,
                        pill_accent ? with_alpha(pill_col, 0.18f) : theme.surface,
                        pill_accent ? with_alpha(pill_col, 0.55f) : theme.border,
                        pill_accent ? pill_col : theme.text_muted);

        /* Subtle clickable search trigger pill on header right (only when list has >=5 items) */
        if (!search_open && !cfg.confirm_mode && nopt > 4 && iw > 500.0f) {
            const char *s_lbl = "Filter  /";
            const ImVec2 ssz = font->CalcTextSizeA(badge_sz, FLT_MAX, 0.0f, s_lbl);
            const float sw = ssz.x + badge_sz * 1.95f;
            const float sh = badge_sz * 1.48f;
            right_x -= (sw + 8.0f);
            const ImVec2 sp0(right_x, y + (title_sz - sh) * 0.5f);
            ImGui::SetCursorScreenPos(sp0);
            if (ImGui::InvisibleButton("##open_search", ImVec2(sw, sh))) {
                search_open = true;
            }
            const bool sh_hov = ImGui::IsItemHovered();
            dl->AddRectFilled(sp0, ImVec2(sp0.x + sw, sp0.y + sh),
                              u32(sh_hov ? theme.surface_hover : theme.well_bg), sh * 0.5f);
            dl->AddRect(sp0, ImVec2(sp0.x + sw, sp0.y + sh),
                        u32(sh_hov ? theme.accent : theme.border), sh * 0.5f, 0, 1.0f);
            draw_vec_icon(dl, ImVec2(sp0.x + badge_sz * 0.72f, sp0.y + sh * 0.5f),
                          badge_sz * 0.36f, VecIcon::Search, theme.text_muted);
            dl->AddText(font, badge_sz,
                        ImVec2(sp0.x + badge_sz * 1.38f, sp0.y + (sh - ssz.y) * 0.5f),
                        u32(theme.text_muted), s_lbl);
        }

        /* Style-aware header mark beside title */
        const float hmark_w = draw_styled_header_mark(dl, ix0, y, title_sz, theme);
        const std::string clean_q = sanitize_display_text(cfg.question);
        draw_text_ellipsis(dl, font, title_sz, ImVec2(ix0 + hmark_w, y),
                           std::max(80.0f, right_x - (ix0 + hmark_w) - 12.0f),
                           u32(theme.text), clean_q);
        y += title_sz + 4.0f;

        if (!cfg.subtitle.empty()) {
            const float sub_sz = font_size * 0.78f;
            draw_text_ellipsis(dl, font, sub_sz, ImVec2(ix0 + hmark_w, y),
                               iw - hmark_w, u32(theme.text_muted),
                               sanitize_display_text(cfg.subtitle));
            y += sub_sz + 4.0f;
        }
        y += 8.0f;

        /* --- Segmented Pill Tab Bar (with spring-animated sliding active pill) --- */
        if (use_tabs) {
            const float tab_sz = font_size * 0.80f;
            const float cnt_sz = font_size * 0.64f;
            const float track_h = tab_sz * 1.72f;
            const float track_pad = 4.0f;

            /* Measure tab widths */
            std::vector<float> tab_w((size_t)ntabs, 0.0f);
            float total_tw = track_pad * 2.0f;
            for (int t = 0; t < ntabs; ++t) {
                char cbuf[16];
                std::snprintf(cbuf, sizeof(cbuf), "%zu", cfg.tabs[(size_t)t].indices.size());
                const ImVec2 lsz = font->CalcTextSizeA(tab_sz, FLT_MAX, 0.0f, cfg.tabs[(size_t)t].name.c_str());
                const ImVec2 csz = font->CalcTextSizeA(cnt_sz, FLT_MAX, 0.0f, cbuf);
                tab_w[(size_t)t] = lsz.x + csz.x + tab_sz * 1.9f;
                total_tw += tab_w[(size_t)t] + ((t + 1 < ntabs) ? 4.0f : 0.0f);
            }
            /* Clamp / scale if many tabs */
            if (total_tw > iw) {
                const float sc = (iw - track_pad * 2.0f) / std::max(1.0f, total_tw - track_pad * 2.0f);
                total_tw = iw;
                for (float &w : tab_w) w *= sc;
            }

            const ImVec2 tr0(ix0, y);
            const ImVec2 tr1(ix0 + total_tw, y + track_h);
            dl->AddRectFilled(tr0, tr1, u32(theme.well_bg), track_h * 0.5f);
            dl->AddRect(tr0, tr1, u32(theme.border), track_h * 0.5f, 0, 1.0f);

            /* Target geometry for active pill */
            float tx = ix0 + track_pad;
            float target_px = tx;
            float target_pw = tab_w[0];
            for (int t = 0; t < ntabs; ++t) {
                if (t == active_tab) {
                    target_px = tx;
                    target_pw = tab_w[(size_t)t];
                    break;
                }
                tx += tab_w[(size_t)t] + 4.0f;
            }
            if (anim_tab_x < 0.0f) {
                anim_tab_x = target_px;
                anim_tab_w = target_pw;
            } else {
                const float sp = 1.0f - std::exp(-20.0f * dt);
                anim_tab_x += (target_px - anim_tab_x) * sp;
                anim_tab_w += (target_pw - anim_tab_w) * sp;
                if (std::fabs(target_px - anim_tab_x) < 0.35f) anim_tab_x = target_px;
                if (std::fabs(target_pw - anim_tab_w) < 0.35f) anim_tab_w = target_pw;
                if (anim_tab_x != target_px || anim_tab_w != target_pw) any_animating = true;
            }

            /* Sliding active pill */
            const float ph = track_h - track_pad * 2.0f;
            const ImVec2 ap0(anim_tab_x, y + track_pad);
            const ImVec2 ap1(anim_tab_x + anim_tab_w, y + track_pad + ph);
            dl->AddRectFilled(ap0, ap1, u32(theme.surface_active), ph * 0.5f);
            dl->AddRect(ap0, ap1, u32(with_alpha(theme.accent, 0.55f)), ph * 0.5f, 0, 1.2f);

            /* Render each tab button + label + count badge */
            tx = ix0 + track_pad;
            for (int t = 0; t < ntabs; ++t) {
                const float tw = tab_w[(size_t)t];
                const ImVec2 bp0(tx, y + track_pad);
                ImGui::SetCursorScreenPos(bp0);
                char bid[32];
                std::snprintf(bid, sizeof(bid), "##tab_%d", t);
                if (ImGui::InvisibleButton(bid, ImVec2(tw, ph))) {
                    switch_tab(t);
                    vis = build_visible(active_tab);
                }
                const bool hov = ImGui::IsItemHovered();
                const bool is_act = (t == active_tab);
                if (hov && !is_act) {
                    dl->AddRectFilled(bp0, ImVec2(bp0.x + tw, bp0.y + ph),
                                      u32(with_alpha(theme.surface_hover, 0.55f)), ph * 0.5f);
                }

                /* Count badge + name centered inside tab */
                char cbuf[16];
                std::snprintf(cbuf, sizeof(cbuf), "%zu", cfg.tabs[(size_t)t].indices.size());
                const ImVec2 lsz = font->CalcTextSizeA(tab_sz, FLT_MAX, 0.0f, cfg.tabs[(size_t)t].name.c_str());
                const ImVec2 csz = font->CalcTextSizeA(cnt_sz, FLT_MAX, 0.0f, cbuf);
                const float badge_w = csz.x + cnt_sz * 0.9f;
                const float content_w = lsz.x + 7.0f + badge_w;
                const float cx = bp0.x + (tw - content_w) * 0.5f;

                dl->AddText(font, tab_sz,
                            ImVec2(cx, bp0.y + (ph - lsz.y) * 0.5f),
                            u32(is_act ? theme.text : (hov ? theme.text : theme.text_muted)),
                            cfg.tabs[(size_t)t].name.c_str());

                const float bh = cnt_sz * 1.32f;
                const ImVec2 bc0(cx + lsz.x + 7.0f, bp0.y + (ph - bh) * 0.5f);
                const ImVec2 bc1(bc0.x + badge_w, bc0.y + bh);
                dl->AddRectFilled(bc0, bc1,
                                  u32(is_act ? with_alpha(theme.accent, 0.22f)
                                             : with_alpha(theme.border, 0.45f)),
                                  bh * 0.5f);
                dl->AddText(font, cnt_sz,
                            ImVec2(bc0.x + (badge_w - csz.x) * 0.5f, bc0.y + (bh - csz.y) * 0.5f),
                            u32(is_act ? theme.accent : theme.text_muted), cbuf);
                tx += tw + 4.0f;
            }

            /* Optional All / Clear quick pills on the right in multi mode */
            if (cfg.multi && (ix1 - (ix0 + total_tw)) > 150.0f) {
                const float bh = ph;
                const float bsz = font_size * 0.70f;
                auto mini_pill = [&](float rx, const char *lbl, const char *id) -> bool {
                    const ImVec2 tsz = font->CalcTextSizeA(bsz, FLT_MAX, 0.0f, lbl);
                    const float bw = tsz.x + bsz * 1.3f;
                    const ImVec2 p0(rx - bw, y + track_pad);
                    ImGui::SetCursorScreenPos(p0);
                    const bool clk = ImGui::InvisibleButton(id, ImVec2(bw, bh));
                    const bool hv = ImGui::IsItemHovered();
                    dl->AddRectFilled(p0, ImVec2(p0.x + bw, p0.y + bh),
                                      u32(hv ? theme.surface_hover : theme.surface), bh * 0.5f);
                    dl->AddRect(p0, ImVec2(p0.x + bw, p0.y + bh), u32(theme.border), bh * 0.5f, 0, 1.0f);
                    dl->AddText(font, bsz,
                                ImVec2(p0.x + (bw - tsz.x) * 0.5f, p0.y + (bh - tsz.y) * 0.5f),
                                u32(hv ? theme.text : theme.text_muted), lbl);
                    return clk;
                };
                if (mini_pill(ix1, "Clear", "##btn_clear_tab")) {
                    for (int g : cfg.tabs[(size_t)active_tab].indices) selected[(size_t)g] = false;
                }
                const ImVec2 csz = font->CalcTextSizeA(bsz, FLT_MAX, 0.0f, "Clear");
                const float clear_w = csz.x + bsz * 1.3f;
                if (mini_pill(ix1 - clear_w - 6.0f, "Select all", "##btn_all_tab")) {
                    int cur_sel = count_selected();
                    for (int g : cfg.tabs[(size_t)active_tab].indices) {
                        if (!selected[(size_t)g]) {
                            if (cfg.multi_limit > 0 && cur_sel >= cfg.multi_limit) break;
                            selected[(size_t)g] = true;
                            ++cur_sel;
                        }
                    }
                }
            }

            y += track_h + 12.0f;
        }

        /* --- Instant Fuzzy Search Pill Bar (when active) --- */
        if (search_open) {
            const float s_sz = font_size * 0.84f;
            const float sh = s_sz * 1.75f;
            const ImVec2 sp0(ix0, y);
            const ImVec2 sp1(ix1, y + sh);
            draw_styled_search_bar(dl, sp0, sp1, theme, true);

            draw_vec_icon(dl, ImVec2(sp0.x + sh * 0.52f, sp0.y + sh * 0.5f),
                          s_sz * 0.42f, VecIcon::Search, theme.accent);

            const float qx = sp0.x + sh * 0.96f;
            const float qy = sp0.y + (sh - s_sz) * 0.5f;
            if (search_query.empty()) {
                const std::string ph = cfg.placeholder.empty()
                                           ? std::string("Type to fuzzy-filter options...")
                                           : sanitize_display_text(cfg.placeholder);
                dl->AddText(font, s_sz, ImVec2(qx, qy),
                            u32(with_alpha(theme.text_muted, 0.75f)), ph.c_str());
            } else {
                dl->AddText(font, s_sz, ImVec2(qx, qy), u32(theme.text), search_query.c_str());
            }
            /* Crisp 530ms Spotlight-style caret blink (lets idle filter sleep at <1% CPU) */
            const ImVec2 qsz = font->CalcTextSizeA(s_sz, FLT_MAX, 0.0f, search_query.c_str());
            const bool caret_on = (((now_ms / 530) & 1) == 0);
            dl->AddLine(ImVec2(qx + qsz.x + 2.0f, sp0.y + sh * 0.24f),
                        ImVec2(qx + qsz.x + 2.0f, sp0.y + sh * 0.76f),
                        u32(with_alpha(theme.accent, caret_on ? 0.96f : 0.16f)), 2.0f);

            /* Match count pill on right */
            char mcnt[32];
            std::snprintf(mcnt, sizeof(mcnt), "%zu / %zu",
                          vis.size(), cfg.tabs[(size_t)active_tab].indices.size());
            const float m_sz = font_size * 0.68f;
            const ImVec2 mts = font->CalcTextSizeA(m_sz, FLT_MAX, 0.0f, mcnt);
            dl->AddText(font, m_sz,
                        ImVec2(sp1.x - mts.x - 16.0f, sp0.y + (sh - m_sz) * 0.5f),
                        u32(theme.text_muted), mcnt);

            y += sh + 10.0f;
        }

        /* --- Main Body: Tactile Option Cards (left) + Live Preview Pane (right) --- */
        const float footer_h = std::max(font_size * 1.62f, 44.0f);
        const float body_bottom = cmax.y - pad_y - footer_h - 10.0f;
        const float body_h = std::max(80.0f, body_bottom - y);

        const bool show_preview = any_image && (iw >= 560.0f);
        const float preview_w = show_preview ? clampf(iw * 0.38f, 220.0f, 460.0f) : 0.0f;
        const float split_gap = show_preview ? 16.0f : 0.0f;
        const float list_w = iw - preview_w - split_gap;

        /* Recessed list container */
        const ImVec2 list_p0(ix0, y);
        const ImVec2 list_p1(ix0 + list_w, y + body_h);
        draw_styled_well(dl, list_p0, list_p1, theme, false);

        ImGui::SetCursorScreenPos(ImVec2(list_p0.x + 8.0f, list_p0.y + 8.0f));
        const float list_view_h = body_h - 16.0f;
        ImGui::BeginChild("##ask_options", ImVec2(list_w - 20.0f, list_view_h),
                          0, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar);
        ImDrawList *ldl = ImGui::GetWindowDrawList();
        const float inner_w = ImGui::GetContentRegionAvail().x;
        const float lbl_sz = font_size * 0.94f;
        const float sub_sz = font_size * 0.74f;
        const float kc_sz = font_size * 0.68f;
        const float row_gap = 6.0f;

        if (vis.empty()) {
            const char *empty_msg = "No matching options";
            const ImVec2 esz = font->CalcTextSizeA(lbl_sz, FLT_MAX, 0.0f, empty_msg);
            const ImVec2 lp = ImGui::GetCursorScreenPos();
            ldl->AddText(font, lbl_sz,
                         ImVec2(lp.x + (inner_w - esz.x) * 0.5f, lp.y + (body_h - 40.0f) * 0.4f),
                         u32(theme.text_muted), empty_msg);
        } else {
            /* Pre-compute card heights & draw spring focus highlight behind cards */
            const ImVec2 list_origin = ImGui::GetCursorScreenPos();
            float cur_y = list_origin.y;
            float target_fy = -1.0f;
            float target_fh = 0.0f;

            std::vector<float> row_y(vis.size(), 0.0f);
            std::vector<float> row_h(vis.size(), 0.0f);
            for (size_t k = 0; k < vis.size(); ++k) {
                const AskOption &opt = cfg.options[(size_t)vis[k].global_idx];
                const bool has_sub = !opt.subtitle.empty();
                const float h = has_sub
                                    ? (lbl_sz + sub_sz + font_size * 0.78f)
                                    : (lbl_sz + font_size * 0.80f);
                row_y[k] = cur_y;
                row_h[k] = h;
                if (vis[k].global_idx == focus_global) {
                    target_fy = cur_y;
                    target_fh = h;
                }
                cur_y += h + row_gap;
            }

            if (target_fy >= 0.0f) {
                if (anim_focus_y < 0.0f) {
                    anim_focus_y = target_fy;
                } else {
                    anim_focus_y += (target_fy - anim_focus_y) * (1.0f - std::exp(-24.0f * dt));
                    if (std::fabs(target_fy - anim_focus_y) < 0.3f) {
                        anim_focus_y = target_fy;
                    } else {
                        any_animating = true;
                    }
                }
            }

            for (size_t k = 0; k < vis.size(); ++k) {
                const int g = vis[k].global_idx;
                const bool is_sel = selected[(size_t)g];
                const bool is_foc = (g == focus_global);
                const float h = row_h[k];
                const ImVec2 rp(list_origin.x, row_y[k]);
                const ImVec2 rp1(rp.x + inner_w, rp.y + h);

                ImGui::SetCursorScreenPos(rp);
                char cid[32];
                std::snprintf(cid, sizeof(cid), "##opt_%d", g);
                const bool clicked = ImGui::InvisibleButton(cid, ImVec2(inner_w, h));
                const bool hovered = ImGui::IsItemHovered();
                const bool dbl_clicked = hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);

                if (clicked) {
                    focus_global = g;
                    if (cfg.multi) {
                        try_toggle_multi(g);
                    } else {
                        set_single_focus(g);
                    }
                }
                if (dbl_clicked && !cfg.multi) {
                    set_single_focus(g);
                    confirmed = true;
                    done = true;
                }

                if (is_foc && ensure_focus_visible) {
                    const float local_y = row_y[k] - list_origin.y;
                    const float cur_sy = ImGui::GetScrollY();
                    const float max_sy = std::max(0.0f, (cur_y - list_origin.y) - list_view_h);
                    /* Keep focused row comfortably framed inside viewport; glide smoothly */
                    const float pad_top = h * 0.45f;
                    const float pad_bot = h * 0.45f;
                    if (local_y - pad_top < cur_sy) {
                        target_scroll_y = clampf(local_y - list_view_h * 0.35f, 0.0f, max_sy);
                        scroll_target_active = true;
                    } else if (local_y + h + pad_bot > cur_sy + list_view_h) {
                        target_scroll_y = clampf(local_y + h - list_view_h * 0.65f, 0.0f, max_sy);
                        scroll_target_active = true;
                    }
                    ensure_focus_visible = false;
                }

                /* Card surface */
                if (!is_foc) {
                    const float row_rad = style_is_sharp(g_ui_style)
                                              ? 0.0f
                                              : (style_is_editorial(g_ui_style) ? 3.0f
                                                 : ((g_ui_style == UiStyle::Mica || g_ui_style == UiStyle::Teenage || g_ui_style == UiStyle::Omarchy)
                                                        ? 5.0f : 12.0f));
                    if (style_is_editorial(g_ui_style)) {
                        if (hovered || is_sel) {
                            ldl->AddRectFilled(rp, rp1, u32(with_alpha(theme.accent, is_sel ? 0.08f : 0.05f)), row_rad);
                        }
                    } else if (g_ui_style == UiStyle::Mica || g_ui_style == UiStyle::Omarchy || g_ui_style == UiStyle::Teenage) {
                        if (hovered || is_sel) {
                            ldl->AddRectFilled(rp, rp1, u32(with_alpha(theme.surface_hover, 0.85f)), row_rad);
                        } else if (k + 1 < vis.size()) {
                            ldl->AddLine(ImVec2(rp.x + 10.0f, rp1.y + row_gap * 0.5f),
                                         ImVec2(rp1.x - 10.0f, rp1.y + row_gap * 0.5f),
                                         u32(with_alpha(theme.border, 0.35f)), 1.0f);
                        }
                    } else if (g_ui_style == UiStyle::Neon) {
                        if (hovered || is_sel) {
                            draw_chamfer_poly(ldl, rp, rp1, 5.0f,
                                              u32(with_alpha(theme.accent, 0.10f)),
                                              u32(with_alpha(theme.accent, 0.45f)), 1.0f);
                        }
                    } else if (g_ui_style == UiStyle::Brutal) {
                        if (hovered || is_sel) {
                            ldl->AddRectFilled(rp, rp1, u32(with_alpha(theme.surface_hover, 0.90f)), 0.0f);
                            ldl->AddRect(rp, rp1, IM_COL32(0, 0, 0, 255), 0.0f, 0, 1.8f);
                        } else if (k + 1 < vis.size()) {
                            ldl->AddLine(ImVec2(rp.x, rp1.y + row_gap * 0.5f),
                                         ImVec2(rp1.x, rp1.y + row_gap * 0.5f),
                                         IM_COL32(0, 0, 0, 90), 1.2f);
                        }
                    } else if (g_ui_style == UiStyle::Eink || g_ui_style == UiStyle::Gem ||
                               g_ui_style == UiStyle::Blueprint || g_ui_style == UiStyle::Scope) {
                        if (hovered || is_sel) {
                            ldl->AddRectFilled(rp, rp1, u32(with_alpha(theme.accent, 0.12f)), 0.0f);
                            ldl->AddRect(rp, rp1, u32(theme.border), 0.0f, 0, 1.0f);
                        } else if (k + 1 < vis.size()) {
                            ldl->AddLine(ImVec2(rp.x + 4.0f, rp1.y + row_gap * 0.5f),
                                         ImVec2(rp1.x - 4.0f, rp1.y + row_gap * 0.5f),
                                         u32(with_alpha(theme.border, 0.38f)), 1.0f);
                        }
                    } else {
                        ImVec4 card_c = hovered ? theme.surface_hover
                                                : (is_sel ? with_alpha(theme.surface_active, 0.72f)
                                                          : with_alpha(theme.surface, 0.55f));
                        ldl->AddRectFilled(rp, rp1, u32(card_c), row_rad);
                        if (hovered || is_sel) {
                            ldl->AddRect(rp, rp1,
                                         u32(is_sel ? with_alpha(theme.accent, 0.42f) : theme.border),
                                         row_rad, 0, 1.0f);
                        }
                    }
                }
            }

            /* Spring-gliding active focus card drawn smoothly at anim_focus_y */
            if (target_fy >= 0.0f) {
                const ImVec2 fp0(list_origin.x, anim_focus_y);
                const ImVec2 fp1(list_origin.x + inner_w, anim_focus_y + target_fh);
                draw_styled_focus_row(ldl, fp0, fp1, theme);
            }

            /* Foreground: indicators, text, subtitles, and keycap badges */
            for (size_t k = 0; k < vis.size(); ++k) {
                const int g = vis[k].global_idx;
                const AskOption &opt = cfg.options[(size_t)g];
                const bool is_sel = selected[(size_t)g];
                const bool is_foc = (g == focus_global);
                const float h = row_h[k];
                const ImVec2 rp(list_origin.x, row_y[k]);

                /* Style-aware Vector Radio / Checkbox indicator */
                const float ind_r = clampf(font_size * 0.31f, 8.0f, 12.0f);
                const ImVec2 ind_c(rp.x + 22.0f + ind_r, rp.y + h * 0.50f);
                draw_styled_radio_indicator(ldl, ind_c, ind_r, theme, is_sel, is_foc, cfg.multi);

                /* Right-aligned keycap badge (Y/N in confirm mode, or 1..9) */
                float right_limit = rp.x + inner_w - 14.0f;
                if (k < 9 && !search_open) {
                    char kbuf[4];
                    if (cfg.confirm_mode && k < 2) {
                        std::snprintf(kbuf, sizeof(kbuf), "%c", k == 0 ? 'Y' : 'N');
                    } else {
                        std::snprintf(kbuf, sizeof(kbuf), "%zu", k + 1);
                    }
                    const float kh = kc_sz * 1.42f;
                    const float kw = std::max(kh, font->CalcTextSizeA(kc_sz, FLT_MAX, 0.0f, kbuf).x + kc_sz * 0.84f);
                    draw_keycap(ldl, font, kc_sz,
                                ImVec2(right_limit - kw, rp.y + (h - kh) * 0.5f),
                                kbuf, theme, is_foc);
                    right_limit -= (kw + 12.0f);
                }

                /* Label + optional subtitle */
                const float tx = ind_c.x + ind_r + 14.0f;
                const float tmax_w = std::max(40.0f, right_limit - tx);
                const ImU32 lbl_col = u32((is_foc || is_sel) ? theme.text : with_alpha(theme.text, 0.88f));
                const ImU32 hit_col = u32(theme.accent2);

                if (opt.subtitle.empty()) {
                    draw_label_with_hits(ldl, font, lbl_sz,
                                         ImVec2(tx, rp.y + (h - lbl_sz) * 0.5f),
                                         tmax_w, lbl_col, hit_col,
                                         sanitize_display_text(opt.label), vis[k].hits);
                } else {
                    const float stack_h = lbl_sz + 3.0f + sub_sz;
                    const float ty = rp.y + (h - stack_h) * 0.5f;
                    draw_label_with_hits(ldl, font, lbl_sz, ImVec2(tx, ty),
                                         tmax_w, lbl_col, hit_col,
                                         sanitize_display_text(opt.label), vis[k].hits);
                    draw_text_ellipsis(ldl, font, sub_sz, ImVec2(tx, ty + lbl_sz + 3.0f),
                                       tmax_w, u32(theme.text_muted),
                                       sanitize_display_text(opt.subtitle));
                }
            }
        }
        float list_scroll_y = ImGui::GetScrollY();
        const float list_scroll_max = ImGui::GetScrollMaxY();
        if (scroll_target_active) {
            /* Cancel spring if user scrolled manually via mouse wheel */
            if (std::fabs(ImGui::GetIO().MouseWheel) > 0.01f) {
                scroll_target_active = false;
            } else {
                const float clamped_target = clampf(target_scroll_y, 0.0f, list_scroll_max);
                const float sp = 1.0f - std::exp(-18.0f * dt);
                float next_sy = list_scroll_y + (clamped_target - list_scroll_y) * sp;
                if (std::fabs(clamped_target - next_sy) < 0.6f) {
                    next_sy = clamped_target;
                    scroll_target_active = false;
                } else {
                    any_animating = true;
                }
                ImGui::SetScrollY(next_sy);
                list_scroll_y = next_sy;
            }
        }
        ImGui::EndChild();

        /* Sleek rounded glass scrollbar + top/bottom edge fade vignettes when scrollable */
        if (list_scroll_max > 1.0f) {
            const float sb_w = 4.0f;
            const float sb_x0 = list_p1.x - 8.0f;
            const float sb_y0 = list_p0.y + 12.0f;
            const float sb_y1 = list_p1.y - 12.0f;
            const float track_h = std::max(24.0f, sb_y1 - sb_y0);
            const float ratio = clampf(list_view_h / (list_view_h + list_scroll_max), 0.08f, 1.0f);
            const float thumb_h = clampf(track_h * ratio, 22.0f, track_h);
            const float frac = clampf(list_scroll_y / list_scroll_max, 0.0f, 1.0f);
            const float ty0 = sb_y0 + (track_h - thumb_h) * frac;

            dl->AddRectFilled(ImVec2(sb_x0, sb_y0), ImVec2(sb_x0 + sb_w, sb_y1),
                              u32(with_alpha(theme.border, 0.35f)), sb_w * 0.5f);
            dl->AddRectFilled(ImVec2(sb_x0, ty0), ImVec2(sb_x0 + sb_w, ty0 + thumb_h),
                              u32(with_alpha(theme.accent, 0.78f)), sb_w * 0.5f);

            const float fade_h = 16.0f;
            if (list_scroll_y > 1.0f) {
                dl->AddRectFilledMultiColor(
                    ImVec2(list_p0.x + 2.0f, list_p0.y + 2.0f),
                    ImVec2(list_p1.x - 12.0f, list_p0.y + 2.0f + fade_h),
                    u32(with_alpha(theme.well_bg, 0.85f)), u32(with_alpha(theme.well_bg, 0.85f)),
                    u32(with_alpha(theme.well_bg, 0.0f)),  u32(with_alpha(theme.well_bg, 0.0f)));
            }
            if (list_scroll_y < list_scroll_max - 1.0f) {
                dl->AddRectFilledMultiColor(
                    ImVec2(list_p0.x + 2.0f, list_p1.y - 2.0f - fade_h),
                    ImVec2(list_p1.x - 12.0f, list_p1.y - 2.0f),
                    u32(with_alpha(theme.well_bg, 0.0f)),  u32(with_alpha(theme.well_bg, 0.0f)),
                    u32(with_alpha(theme.well_bg, 0.85f)), u32(with_alpha(theme.well_bg, 0.85f)));
            }
        }

        /* --- Live Retina Image Preview Pane (Tier 3!) --- */
        if (show_preview) {
            const ImVec2 pv0(list_p1.x + split_gap, y);
            const ImVec2 pv1(ix1, y + body_h);
            draw_styled_well(dl, pv0, pv1, theme, false);

            const float ppad = 14.0f;
            const float fade = clampf((float)(now_ms - preview_changed_ms) / 145.0f, 0.0f, 1.0f);
            const AskOption *fopt = (focus_global >= 0 && focus_global < nopt)
                                        ? &cfg.options[(size_t)focus_global]
                                        : nullptr;
            const PreviewTex *ptex = fopt ? previews.get(fopt->image_path) : nullptr;

            const float cap_title_sz = font_size * 0.86f;
            const float cap_sub_sz = font_size * 0.72f;
            const float caption_h = cap_title_sz + cap_sub_sz + 20.0f;

            const ImVec2 img_box0(pv0.x + ppad, pv0.y + ppad);
            const ImVec2 img_box1(pv1.x - ppad, pv1.y - ppad - caption_h);
            const float bw = img_box1.x - img_box0.x;
            const float bh = img_box1.y - img_box0.y;

            /* Subtle recessed stage harmonized to active theme's hue */
            const ImVec4 stage_bg = theme.is_light
                                        ? theme.surface
                                        : lerp_col(theme.well_bg, rgb_hex(0x000000), 0.38f);
            dl->AddRectFilled(img_box0, img_box1, u32(stage_bg), 10.0f);

            if (ptex && ptex->tex && bw > 20.0f && bh > 20.0f) {
                const float inset = 10.0f;
                const float avail_w = std::max(16.0f, bw - inset * 2.0f);
                const float avail_h = std::max(16.0f, bh - inset * 2.0f);
                const float scale = std::min(avail_w / (float)ptex->w, avail_h / (float)ptex->h);
                const float dw = (float)ptex->w * scale;
                const float dh = (float)ptex->h * scale;
                const ImVec2 ip0(img_box0.x + (bw - dw) * 0.5f, img_box0.y + (bh - dh) * 0.5f);
                const ImVec2 ip1(ip0.x + dw, ip0.y + dh);
                /* Soft floating drop shadow behind arcade artwork */
                dl->AddRectFilled(ImVec2(ip0.x - 3.0f, ip0.y + 4.0f),
                                  ImVec2(ip1.x + 3.0f, ip1.y + 9.0f),
                                  IM_COL32(0, 0, 0, (int)(fade * (theme.is_light ? 42.0f : 115.0f))), 10.0f);
                const ImU32 tint = IM_COL32(255, 255, 255, (int)(fade * 255.0f));
                dl->AddImageRounded(ImTextureRef((ImTextureID)(intptr_t)ptex->tex),
                                    ip0, ip1, ImVec2(0, 0), ImVec2(1, 1), tint, 8.0f);
                dl->AddRect(ip0, ip1, u32(with_alpha(theme.accent, 0.42f * fade)), 8.0f, 0, 1.25f);
                /* Specular top rim highlight */
                dl->AddLine(ImVec2(ip0.x + 8.0f, ip0.y + 1.0f), ImVec2(ip1.x - 8.0f, ip0.y + 1.0f),
                            IM_COL32(255, 255, 255, (int)(fade * 52.0f)), 1.0f);
                /* Compact frosted resolution pill in bottom-right corner of stage */
                char res_buf[24];
                std::snprintf(res_buf, sizeof(res_buf), "%dx%d", ptex->w, ptex->h);
                const float rsz = font_size * 0.56f;
                const ImVec2 rts = font->CalcTextSizeA(rsz, FLT_MAX, 0.0f, res_buf);
                const float rpw = rts.x + rsz * 1.15f;
                const float rph = rsz * 1.48f;
                const ImVec2 rp0(img_box1.x - rpw - 8.0f, img_box1.y - rph - 8.0f);
                const ImVec2 rp1(rp0.x + rpw, rp0.y + rph);
                dl->AddRectFilled(rp0, rp1, u32(with_alpha(theme.card_bg, 0.84f * fade)), rph * 0.5f);
                dl->AddRect(rp0, rp1, u32(with_alpha(theme.border, 0.72f * fade)), rph * 0.5f, 0, 1.0f);
                dl->AddText(font, rsz,
                            ImVec2(rp0.x + (rpw - rts.x) * 0.5f, rp0.y + (rph - rts.y) * 0.5f),
                            u32(with_alpha(theme.text_muted, 0.92f * fade)), res_buf);
            } else if (bw > 20.0f && bh > 20.0f) {
                /* Context-aware vector preview card matched to tab/item category */
                const std::string &tname = cfg.tabs[(size_t)active_tab].name;
                VecIcon fb_icon = VecIcon::Sparkle;
                ImVec4 fb_col = theme.accent;
                const char *ph = "Ready to launch";
                if (tname == "Tools") {
                    fb_icon = (fopt && fopt->label.find("Download") != std::string::npos)
                                  ? VecIcon::Download
                                  : VecIcon::Terminal;
                    fb_col = theme.accent2;
                    ph = "Built-in sdlk tool";
                } else if (tname == "Demos") {
                    fb_icon = VecIcon::Sparkle;
                    fb_col = theme.accent2;
                    ph = "Interactive SDL3 demo";
                } else if (tname == "MAME") {
                    if (fopt && fopt->label.find("Download") != std::string::npos) {
                        fb_icon = VecIcon::Download;
                        fb_col = theme.accent2;
                        ph = "Free legal mamedev.org ROMs";
                    } else {
                        fb_icon = VecIcon::Gamepad;
                        fb_col = theme.accent;
                        ph = "Press F10 in-game to save snap";
                    }
                }
                const ImVec2 ic((img_box0.x + img_box1.x) * 0.5f,
                                (img_box0.y + img_box1.y) * 0.5f - font_size * 0.28f);
                const float ir = clampf(std::min(bw, bh) * 0.16f, 20.0f, 38.0f);
                dl->AddCircle(ic, ir * 1.95f, u32(with_alpha(fb_col, 0.12f * fade)), 40, 1.0f);
                dl->AddCircleFilled(ic, ir * 1.45f, u32(with_alpha(fb_col, 0.09f * fade)), 32);
                dl->AddCircle(ic, ir * 1.45f, u32(with_alpha(fb_col, 0.24f * fade)), 32, 1.0f);
                draw_vec_icon(dl, ic, ir, fb_icon, with_alpha(fb_col, 0.85f * fade), now_sec);
                const float ph_sz = font_size * 0.64f;
                const ImVec2 phs = font->CalcTextSizeA(ph_sz, FLT_MAX, 0.0f, ph);
                dl->AddText(font, ph_sz,
                            ImVec2(ic.x - phs.x * 0.5f, ic.y + ir * 2.15f),
                            u32(with_alpha(theme.text_muted, 0.78f * fade)), ph);
            }

            dl->AddRect(img_box0, img_box1, u32(with_alpha(theme.border, 0.75f)), 10.0f, 0, 1.0f);

            /* Caption below preview */
            if (fopt) {
                const float cy = img_box1.y + 10.0f;
                draw_text_ellipsis(dl, font, cap_title_sz, ImVec2(pv0.x + ppad, cy),
                                   (pv1.x - pv0.x) - ppad * 2.0f,
                                   u32(with_alpha(theme.text, fade)),
                                   sanitize_display_text(fopt->label));
                if (!fopt->subtitle.empty()) {
                    draw_text_ellipsis(dl, font, cap_sub_sz,
                                       ImVec2(pv0.x + ppad, cy + cap_title_sz + 4.0f),
                                       (pv1.x - pv0.x) - ppad * 2.0f,
                                       u32(with_alpha(theme.text_muted, fade)),
                                       sanitize_display_text(fopt->subtitle));
                }
            }
        }

        /* --- Footer: Tactile Keycap Legend (left) + Cancel & Luminous Confirm CTA (right) --- */
        const float fy = cmax.y - pad_y - footer_h;
        dl->AddLine(ImVec2(ix0, fy - 6.0f), ImVec2(ix1, fy - 6.0f),
                    u32(with_alpha(theme.border, 0.55f)), 1.0f);

        const float btn_h = footer_h * 0.84f;
        const float btn_y = fy + (footer_h - btn_h) * 0.5f;
        const float btn_sz = font_size * 0.82f;
        const bool can_ok = (nsel > 0);

        char ok_label[48];
        if (cfg.multi && nsel > 0) {
            std::snprintf(ok_label, sizeof(ok_label), "Confirm (%d)", nsel);
        } else {
            std::snprintf(ok_label, sizeof(ok_label), "Confirm");
        }
        const ImVec2 ok_tsz = font->CalcTextSizeA(btn_sz, FLT_MAX, 0.0f, ok_label);
        const float ok_w = std::max(116.0f, ok_tsz.x + btn_sz * 2.0f);
        const ImVec2 cancel_tsz = font->CalcTextSizeA(btn_sz, FLT_MAX, 0.0f, "Cancel");
        const float cancel_w = std::max(94.0f, cancel_tsz.x + btn_sz * 1.7f);

        /* Confirm primary pill button (luminous gradient) */
        const ImVec2 ok0(ix1 - ok_w, btn_y);
        const ImVec2 ok1(ix1, btn_y + btn_h);
        ImGui::SetCursorScreenPos(ok0);
        if (ImGui::InvisibleButton("##ok_btn", ImVec2(ok_w, btn_h)) && can_ok) {
            confirmed = true;
            done = true;
        }
        const bool ok_hov = can_ok && ImGui::IsItemHovered();
        const bool ok_act = can_ok && ImGui::IsItemActive();
        if (can_ok) {
            const ImVec4 c0 = ok_act ? theme.accent_active : (ok_hov ? theme.accent_hover : theme.accent);
            const ImVec4 c1 = ok_act ? theme.accent : lerp_col(theme.accent, theme.accent2, 0.65f);
            if (ok_hov) {
                dl->AddRectFilled(ImVec2(ok0.x - 2.0f, ok0.y - 2.0f),
                                  ImVec2(ok1.x + 2.0f, ok1.y + 2.0f),
                                  u32(with_alpha(theme.accent, 0.24f)), btn_h * 0.5f + 2.0f);
            }
            draw_liquid_bar(dl, ok0, ok1, 1.0f, c0, c1, theme, now_sec, false, false);
            dl->AddText(font, btn_sz,
                        ImVec2(ok0.x + (ok_w - ok_tsz.x) * 0.5f, ok0.y + (btn_h - ok_tsz.y) * 0.5f),
                        u32(theme.accent_text), ok_label);
        } else {
            dl->AddRectFilled(ok0, ok1, u32(with_alpha(theme.surface, 0.6f)), btn_h * 0.5f);
            dl->AddRect(ok0, ok1, u32(theme.border), btn_h * 0.5f, 0, 1.0f);
            dl->AddText(font, btn_sz,
                        ImVec2(ok0.x + (ok_w - ok_tsz.x) * 0.5f, ok0.y + (btn_h - ok_tsz.y) * 0.5f),
                        u32(with_alpha(theme.text_muted, 0.55f)), ok_label);
        }

        /* Cancel secondary button */
        const ImVec2 cn0(ok0.x - 10.0f - cancel_w, btn_y);
        const ImVec2 cn1(ok0.x - 10.0f, btn_y + btn_h);
        ImGui::SetCursorScreenPos(cn0);
        if (ImGui::InvisibleButton("##cancel_btn", ImVec2(cancel_w, btn_h))) {
            cancelled = true;
            done = true;
        }
        const bool cn_hov = ImGui::IsItemHovered();
        draw_styled_button(dl, cn0, cn1, theme, false, cn_hov, now_sec);
        dl->AddText(font, btn_sz,
                    ImVec2(cn0.x + (cancel_w - cancel_tsz.x) * 0.5f, cn0.y + (btn_h - cancel_tsz.y) * 0.5f),
                    u32(cn_hov ? theme.text : theme.text_muted), "Cancel");

        /* Left-side tactile keycap legend (only draw items that fit cleanly) */
        const float hint_sz = font_size * 0.66f;
        const float kh = hint_sz * 1.42f;
        const float ky = fy + (footer_h - kh) * 0.5f;
        const float ly = fy + (footer_h - hint_sz) * 0.5f;
        const float legend_limit = cn0.x - 16.0f;
        float lx = ix0;

        auto legend_item = [&](const char *key_txt, const char *desc_txt) {
            const float kw = std::max(kh, font->CalcTextSizeA(hint_sz, FLT_MAX, 0.0f, key_txt).x + hint_sz * 0.84f);
            const ImVec2 dsz = font->CalcTextSizeA(hint_sz, FLT_MAX, 0.0f, desc_txt);
            const float need = kw + 6.0f + dsz.x + 14.0f;
            if (lx + need > legend_limit) {
                return;
            }
            draw_keycap(dl, font, hint_sz, ImVec2(lx, ky), key_txt, theme);
            lx += kw + 6.0f;
            dl->AddText(font, hint_sz, ImVec2(lx, ly), u32(theme.text_muted), desc_txt);
            lx += dsz.x + 14.0f;
        };

        if (cfg.confirm_mode) {
            legend_item("Y", "Yes");
            legend_item("N", "No");
        } else {
            legend_item("Up/Dn", "Move");
            if (cfg.multi) {
                legend_item("Space", "Toggle");
                legend_item("^A", "All");
            }
            if (use_tabs) {
                legend_item("Tab", "Tabs");
            }
            if (!search_open && nopt > 4) {
                legend_item("/", "Filter");
            }
        }
        legend_item("Enter", "Confirm");
        legend_item("Esc", (search_open && (!cfg.start_filter || !search_query.empty())) ? "Clear" : "Cancel");
        legend_item("^T", "Theme");
        legend_item("^Y", "Style");

        const bool toast_visible = draw_theme_toast(dl, font, font_size, cmin, cmax,
                                                    theme, theme_idx, theme_toast_ms, now_ms,
                                                    theme_toast_saved);

        ImGui::End();

        ImGui::Render();
        int cur_w = 0, cur_h = 0;
        SDL_GetCurrentRenderOutputSize(renderer, &cur_w, &cur_h);
        if (!glass_cache.blit(renderer, theme, theme_idx, cur_w, cur_h, ideal_card_h)) {
            SDL_SetRenderDrawColorFloat(renderer, theme.bg_bot.x, theme.bg_bot.y, theme.bg_bot.z, 1.0f);
            SDL_RenderClear(renderer);
        }
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
        SDL_RenderPresent(renderer);

        if (done) break;
        if (settle_frames > 0) --settle_frames;
        const bool preview_fading = show_preview && (preview_changed_ms > 0) &&
                                    ((SDL_GetTicks() - preview_changed_ms) < 200);
        const bool ask_animating = any_animating || preview_fading || toast_visible ||
                                   ensure_focus_visible || (settle_frames > 0);
        if (ask_animating) {
            const Uint64 elapsed = SDL_GetTicks() - frame_start_ms;
            if (elapsed < 16) {
                if (wait_for_input_ms((int)(16 - elapsed), &pending_ev, nullptr, -1)) {
                    has_pending_ev = true;
                }
            }
        } else if (search_open) {
            /* Sleep cleanly until next 530ms caret toggle; wakes in <0.1ms on any keypress.
             * Cap poll slice at 80ms so bare-Esc disambiguation flushes promptly. */
            const Uint64 blink_bucket = SDL_GetTicks() / 530;
            while (!done) {
                const Uint64 cur_ms = SDL_GetTicks();
                if ((cur_ms / 530) != blink_bucket) {
                    break;
                }
                const int rem_ms = 530 - (int)(cur_ms % 530);
                bool tty_wake = false;
                if (wait_for_input_ms(std::min(80, std::max(15, rem_ms)), &pending_ev, &tty_wake, -1)) {
                    has_pending_ev = true;
                    break;
                }
                if (tty_wake) {
                    settle_frames = std::max(settle_frames, 8);
                    break;
                }
            }
        } else {
            while (!done) {
                bool tty_wake = false;
                if (wait_for_input_ms(120, &pending_ev, &tty_wake, -1)) {
                    has_pending_ev = true;
                    break;
                }
                if (tty_wake) {
                    /* SIGWINCH or F10/F12 arrived: run settle frames so KITTY_HandleWinch
                     * fires after resize_settle_ms and reflows the card to the new pane size. */
                    settle_frames = std::max(settle_frames, 8);
                    break;
                }
            }
        }
    }

    SDL_StopTextInput(window);

    if (cancelled || !confirmed) {
        return kExitCancel;
    }
    return exit_code_for_selection(cfg, selected);
}

/* -------------------------------------------------------------------------
 * Glassmorphic Confirm Modal (`sdlk confirm` / `sdlk gum confirm`)
 * Exit: 0 = affirmative, 1 = negative, 255 = Esc/cancel
 * ------------------------------------------------------------------------- */

static int run_confirm_mode(const AskConfig &cfg, const AskTheme &initial_theme,
                            SDL_Window *window, SDL_Renderer *renderer,
                            ImFont *font, float font_size)
{
    const float base_font_size = font_size;
    (void)window;
    AskTheme theme = initial_theme;
    int theme_idx = theme_index_for_name(cfg.theme);
    Uint64 theme_toast_ms = 0;
    bool theme_toast_saved = false;
    bool focus_yes = cfg.default_yes;
    float anim_pos = focus_yes ? 0.0f : 1.0f;
    Uint64 last_tick_ms = SDL_GetTicks();
    bool done = false;
    int result = kExitCancel;

    const std::string q = sanitize_display_text(cfg.question);
    const std::string sub = sanitize_display_text(cfg.subtitle);
    const std::string yes_lbl = sanitize_display_text(cfg.affirmative);
    const std::string no_lbl = sanitize_display_text(cfg.negative);

    while (!done) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            ImGui_ImplSDL3_ProcessEvent(&event);
            if (event.type == SDL_EVENT_QUIT) {
                result = kExitCancel;
                done = true;
            } else if (event.type == SDL_EVENT_KEY_DOWN) {
                const SDL_Keycode k = event.key.key;
                const SDL_Keymod mod = event.key.mod;
                if (k == SDLK_T && (mod & SDL_KMOD_CTRL)) {
                    theme_idx = (theme_idx + 1) % kNumThemes;
                    theme = resolve_theme(kThemeNames[theme_idx]);
                    apply_base_style(ImGui::GetStyle(), theme);
                    theme_toast_saved = false;
                    theme_toast_ms = SDL_GetTicks();
                } else if (k == SDLK_Y && (mod & SDL_KMOD_CTRL)) {
                    set_ui_style_index(g_ui_style_idx + 1);
                    theme_toast_saved = false;
                    theme_toast_ms = SDL_GetTicks();
                } else if (k == SDLK_S && (mod & SDL_KMOD_CTRL)) {
                    if (persist_theme_to_env(kThemeNames[theme_idx])) {
                        theme_toast_saved = true;
                        theme_toast_ms = SDL_GetTicks();
                    }
                } else if (k == SDLK_ESCAPE) {
                    result = kExitCancel;
                    done = true;
                } else if (k == SDLK_LEFT || k == SDLK_H) {
                    focus_yes = true;
                } else if (k == SDLK_RIGHT || k == SDLK_L) {
                    focus_yes = false;
                } else if (k == SDLK_TAB) {
                    focus_yes = !focus_yes;
                } else if (k == SDLK_Y) {
                    result = 0;
                    done = true;
                } else if (k == SDLK_N) {
                    result = 1;
                    done = true;
                } else if (k == SDLK_RETURN || k == SDLK_KP_ENTER || k == SDLK_SPACE) {
                    result = focus_yes ? 0 : 1;
                    done = true;
                }
            }
        }

        const Uint64 now_ms = SDL_GetTicks();
        const float dt = clampf((float)(now_ms - last_tick_ms) / 1000.0f, 0.001f, 0.1f);
        last_tick_ms = now_ms;
        const float now_sec = (float)now_ms * 0.001f;

        const float target_pos = focus_yes ? 0.0f : 1.0f;
        anim_pos += (target_pos - anim_pos) * (1.0f - std::exp(-22.0f * dt));

        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        font = font_for_style(g_ui_style, g_era_fonts.sans ? g_era_fonts.sans : font);

        const ImGuiViewport *vp = ImGui::GetMainViewport();
        font_size = responsive_font_size(cfg, base_font_size, (int)vp->WorkSize.x, (int)vp->WorkSize.y);
        ImGui::SetNextWindowPos(vp->WorkPos);
        ImGui::SetNextWindowSize(vp->WorkSize);
        ImGui::Begin("##confirm_canvas", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoBackground);

        ImDrawList *dl = ImGui::GetWindowDrawList();
        const float ideal_card_h = clampf(font_size * 11.8f + (sub.empty() ? 0.0f : font_size * 1.4f),
                                          font_size * 11.0f, font_size * 16.5f);
        ImVec2 cmin, cmax;
        draw_glass_frame(dl, vp->WorkPos, vp->WorkSize, theme, cmin, cmax, ideal_card_h);

        const float cw = cmax.x - cmin.x;
        const float ch = cmax.y - cmin.y;
        const float pad_x = clampf(cw * 0.05f, 22.0f, 44.0f);
        const float pad_y = clampf(ch * 0.06f, 18.0f, 34.0f);
        const float ix0 = cmin.x + pad_x;
        const float ix1 = cmax.x - pad_x;
        const float iw = ix1 - ix0;

        const float title_sz = font_size * 1.26f;
        const float sub_sz = font_size * 0.82f;
        const float btn_sz = font_size * 0.96f;
        const float btn_h = std::max(font_size * 2.0f, 54.0f);
        const float footer_h = std::max(font_size * 1.35f, 36.0f);

        const float stack_h = title_sz + (sub.empty() ? 0.0f : (sub_sz + 10.0f)) + 28.0f + btn_h;
        float y = cmin.y + std::max(pad_y, (ch - footer_h - pad_y - stack_h) * 0.45f);

        /* Sparkle badge + centered hero question */
        const ImVec2 qsz = font->CalcTextSizeA(title_sz, FLT_MAX, 0.0f, q.c_str());
        const float qx = ix0 + std::max(0.0f, (iw - qsz.x) * 0.5f);
        draw_text_ellipsis(dl, font, title_sz, ImVec2(qx, y), iw, u32(theme.text), q);
        y += title_sz + 8.0f;

        if (!sub.empty()) {
            const ImVec2 ssz = font->CalcTextSizeA(sub_sz, FLT_MAX, 0.0f, sub.c_str());
            const float sx = ix0 + std::max(0.0f, (iw - ssz.x) * 0.5f);
            draw_text_ellipsis(dl, font, sub_sz, ImVec2(sx, y), iw, u32(theme.text_muted), sub);
            y += sub_sz + 10.0f;
        }
        y += 22.0f;

        /* Side-by-side Yes / No segmented glass buttons with sliding glow */
        const float pair_w = std::min(iw, std::max(360.0f, font_size * 15.0f));
        const float gap = 16.0f;
        const float bw = (pair_w - gap) * 0.5f;
        const float px = ix0 + (iw - pair_w) * 0.5f;

        const ImVec2 y0(px, y);
        const ImVec2 y1(px + bw, y + btn_h);
        const ImVec2 n0(px + bw + gap, y);
        const ImVec2 n1(px + pair_w, y + btn_h);

        /* Sliding outer glow halo under focused button (Aqua only) */
        if (g_ui_style == UiStyle::Aqua) {
            const float halo_x = y0.x + anim_pos * (bw + gap);
            const ImVec4 halo_col = lerp_col(theme.accent, theme.err, anim_pos * 0.65f);
            dl->AddRectFilled(ImVec2(halo_x - 3.0f, y - 3.0f),
                              ImVec2(halo_x + bw + 3.0f, y + btn_h + 3.0f),
                              u32(with_alpha(halo_col, 0.25f)), btn_h * 0.5f + 3.0f);
        }

        /* Affirmative button */
        ImGui::SetCursorScreenPos(y0);
        if (ImGui::InvisibleButton("##confirm_yes", ImVec2(bw, btn_h))) {
            result = 0;
            done = true;
        }
        const bool y_hov = ImGui::IsItemHovered();
        if (y_hov) focus_yes = true;
        draw_styled_button(dl, y0, y1, theme, focus_yes, y_hov, now_sec);
        const ImVec2 ytsz = font->CalcTextSizeA(btn_sz, FLT_MAX, 0.0f, yes_lbl.c_str());
        dl->AddText(font, btn_sz,
                    ImVec2(y0.x + (bw - ytsz.x) * 0.5f, y0.y + (btn_h - ytsz.y) * 0.5f),
                    u32(focus_yes ? theme.accent_text : theme.text), yes_lbl.c_str());

        /* Negative button */
        ImGui::SetCursorScreenPos(n0);
        if (ImGui::InvisibleButton("##confirm_no", ImVec2(bw, btn_h))) {
            result = 1;
            done = true;
        }
        const bool n_hov = ImGui::IsItemHovered();
        if (n_hov) focus_yes = false;
        draw_styled_button(dl, n0, n1, theme, false, !focus_yes || n_hov, now_sec);
        if (!focus_yes && !style_is_beveled(g_ui_style)) {
            const float r = style_is_sharp(g_ui_style) ? 0.0f
                            : (style_is_editorial(g_ui_style) ? 4.0f
                               : ((g_ui_style == UiStyle::Mica || g_ui_style == UiStyle::Omarchy || g_ui_style == UiStyle::Teenage)
                                      ? 5.0f : (btn_h * 0.5f)));
            if (g_ui_style == UiStyle::Neon) {
                draw_chamfer_poly(dl, n0, n1, 8.0f, 0, u32(with_alpha(theme.err, 0.90f)), 1.8f);
            } else {
                dl->AddRect(n0, n1, u32(with_alpha(theme.err, 0.85f)), r, 0, 1.8f);
            }
        }
        const ImVec2 ntsz = font->CalcTextSizeA(btn_sz, FLT_MAX, 0.0f, no_lbl.c_str());
        dl->AddText(font, btn_sz,
                    ImVec2(n0.x + (bw - ntsz.x) * 0.5f, n0.y + (btn_h - ntsz.y) * 0.5f),
                    u32(!focus_yes ? theme.text : theme.text_muted), no_lbl.c_str());

        /* Footer keycap legend */
        const float fy = cmax.y - pad_y * 0.65f - footer_h;
        dl->AddLine(ImVec2(ix0, fy - 6.0f), ImVec2(ix1, fy - 6.0f),
                    u32(with_alpha(theme.border, 0.50f)), 1.0f);
        const float hint_sz = font_size * 0.66f;
        const float kh = hint_sz * 1.42f;
        const float ky = fy + (footer_h - kh) * 0.5f;
        const float ly = fy + (footer_h - hint_sz) * 0.5f;
        float lx = ix0;
        auto leg = [&](const char *ktxt, const char *dtxt) {
            const float kw = std::max(kh, font->CalcTextSizeA(hint_sz, FLT_MAX, 0.0f, ktxt).x + hint_sz * 0.84f);
            const ImVec2 dsz = font->CalcTextSizeA(hint_sz, FLT_MAX, 0.0f, dtxt);
            if (lx + kw + dsz.x + 20.0f > ix1) return;
            draw_keycap(dl, font, hint_sz, ImVec2(lx, ky), ktxt, theme);
            lx += kw + 6.0f;
            dl->AddText(font, hint_sz, ImVec2(lx, ly), u32(theme.text_muted), dtxt);
            lx += dsz.x + 14.0f;
        };
        leg("Left/Right", "Switch");
        leg("Y / N", "Quick pick");
        leg("Enter", "Confirm");
        leg("Esc", "Cancel");
        leg("^Y", "Style");
        draw_theme_toast(dl, font, font_size, cmin, cmax, theme, theme_idx, theme_toast_ms, now_ms, theme_toast_saved);

        ImGui::End();
        ImGui::Render();
        SDL_SetRenderDrawColorFloat(renderer, theme.bg_bot.x, theme.bg_bot.y, theme.bg_bot.z, 1.0f);
        SDL_RenderClear(renderer);
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
        SDL_RenderPresent(renderer);
    }
    return result;
}

/* -------------------------------------------------------------------------
 * Raycast-style Text Input Card (`sdlk input` / `sdlk gum input`)
 * ------------------------------------------------------------------------- */

static int run_input_mode(const AskConfig &cfg, const AskTheme &initial_theme,
                          SDL_Window *window, SDL_Renderer *renderer,
                          ImFont *font, float font_size)
{
    const float base_font_size = font_size;
    AskTheme theme = initial_theme;
    int theme_idx = theme_index_for_name(cfg.theme);
    Uint64 theme_toast_ms = 0;
    bool theme_toast_saved = false;
    std::string value = cfg.initial_value;
    if ((int)value.size() > cfg.char_limit) {
        value.resize((size_t)cfg.char_limit);
    }
    size_t cursor = value.size();

    SDL_StartTextInput(window);
    bool done = false;
    bool confirmed = false;
    bool cancelled = false;

    const std::string q = sanitize_display_text(cfg.question);
    const std::string sub = sanitize_display_text(cfg.subtitle);
    const std::string ph = cfg.placeholder.empty()
                               ? (cfg.password ? std::string("Enter secret...") : std::string("Type here..."))
                               : sanitize_display_text(cfg.placeholder);

    while (!done) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            ImGui_ImplSDL3_ProcessEvent(&event);
            if (event.type == SDL_EVENT_QUIT) {
                cancelled = true;
                done = true;
            } else if (event.type == SDL_EVENT_TEXT_INPUT) {
                const char *txt = event.text.text;
                if (txt) {
                    for (const char *p = txt; *p; ++p) {
                        const unsigned char ch = (unsigned char)*p;
                        if (ch >= 32 && ch < 127 && (int)value.size() < cfg.char_limit) {
                            value.insert(value.begin() + (std::ptrdiff_t)cursor, (char)ch);
                            ++cursor;
                        }
                    }
                }
            } else if (event.type == SDL_EVENT_KEY_DOWN) {
                const SDL_Keycode k = event.key.key;
                const SDL_Keymod mod = event.key.mod;
                const bool ctrl = (mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0;

                if (k == SDLK_T && (mod & SDL_KMOD_CTRL)) {
                    theme_idx = (theme_idx + 1) % kNumThemes;
                    theme = resolve_theme(kThemeNames[theme_idx]);
                    apply_base_style(ImGui::GetStyle(), theme);
                    theme_toast_saved = false;
                    theme_toast_ms = SDL_GetTicks();
                } else if (k == SDLK_Y && (mod & SDL_KMOD_CTRL)) {
                    set_ui_style_index(g_ui_style_idx + 1);
                    theme_toast_saved = false;
                    theme_toast_ms = SDL_GetTicks();
                } else if (k == SDLK_S && (mod & SDL_KMOD_CTRL)) {
                    if (persist_theme_to_env(kThemeNames[theme_idx])) {
                        theme_toast_saved = true;
                        theme_toast_ms = SDL_GetTicks();
                    }
                } else if (k == SDLK_ESCAPE) {
                    cancelled = true;
                    done = true;
                } else if (k == SDLK_RETURN || k == SDLK_KP_ENTER) {
                    confirmed = true;
                    done = true;
                } else if (k == SDLK_BACKSPACE) {
                    if (cursor > 0) {
                        value.erase(cursor - 1, 1);
                        --cursor;
                    }
                } else if (k == SDLK_DELETE) {
                    if (cursor < value.size()) {
                        value.erase(cursor, 1);
                    }
                } else if (k == SDLK_LEFT) {
                    if (cursor > 0) --cursor;
                } else if (k == SDLK_RIGHT) {
                    if (cursor < value.size()) ++cursor;
                } else if (k == SDLK_HOME || (ctrl && k == SDLK_A)) {
                    cursor = 0;
                } else if (k == SDLK_END || (ctrl && k == SDLK_E)) {
                    cursor = value.size();
                } else if (ctrl && k == SDLK_U) {
                    value.erase(0, cursor);
                    cursor = 0;
                } else if (ctrl && k == SDLK_W) {
                    while (cursor > 0 && value[cursor - 1] == ' ') {
                        value.erase(cursor - 1, 1);
                        --cursor;
                    }
                    while (cursor > 0 && value[cursor - 1] != ' ') {
                        value.erase(cursor - 1, 1);
                        --cursor;
                    }
                } else if (ctrl && k == SDLK_V) {
                    char *clip = SDL_GetClipboardText();
                    if (clip) {
                        for (const char *p = clip; *p; ++p) {
                            const unsigned char ch = (unsigned char)*p;
                            if (ch >= 32 && ch < 127 && (int)value.size() < cfg.char_limit) {
                                value.insert(value.begin() + (std::ptrdiff_t)cursor, (char)ch);
                                ++cursor;
                            }
                        }
                        SDL_free(clip);
                    }
                }
            }
        }

        const float now_sec = (float)SDL_GetTicks() * 0.001f;

        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        font = font_for_style(g_ui_style, g_era_fonts.sans ? g_era_fonts.sans : font);

        const ImGuiViewport *vp = ImGui::GetMainViewport();
        font_size = responsive_font_size(cfg, base_font_size, (int)vp->WorkSize.x, (int)vp->WorkSize.y);
        ImGui::SetNextWindowPos(vp->WorkPos);
        ImGui::SetNextWindowSize(vp->WorkSize);
        ImGui::Begin("##input_canvas", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoBackground);

        ImDrawList *dl = ImGui::GetWindowDrawList();
        const float ideal_card_h = clampf(font_size * 12.6f + (sub.empty() ? 0.0f : font_size * 1.4f),
                                          font_size * 11.8f, font_size * 17.5f);
        ImVec2 cmin, cmax;
        draw_glass_frame(dl, vp->WorkPos, vp->WorkSize, theme, cmin, cmax, ideal_card_h);

        const float cw = cmax.x - cmin.x;
        const float ch = cmax.y - cmin.y;
        const float pad_x = clampf(cw * 0.045f, 20.0f, 38.0f);
        const float pad_y = clampf(ch * 0.055f, 18.0f, 30.0f);
        const float ix0 = cmin.x + pad_x;
        const float ix1 = cmax.x - pad_x;
        const float iw = ix1 - ix0;

        const float title_sz = font_size * 1.22f;
        const float sub_sz = font_size * 0.80f;
        const float inp_sz = font_size * 1.00f;
        const float inp_h = std::max(font_size * 2.15f, 56.0f);
        const float footer_h = std::max(font_size * 1.60f, 44.0f);

        const float stack_h = title_sz + (sub.empty() ? 0.0f : (sub_sz + 8.0f)) + 22.0f + inp_h;
        float y = cmin.y + std::max(pad_y, (ch - footer_h - pad_y - stack_h) * 0.42f);

        /* Style-aware header + character count pill */
        const float hmark_w = draw_styled_header_mark(dl, ix0, y, title_sz, theme);

        const float badge_sz = font_size * 0.66f;
        char cbuf[32];
        if (cfg.password) {
            std::snprintf(cbuf, sizeof(cbuf), "Masked · %zu", value.size());
        } else {
            std::snprintf(cbuf, sizeof(cbuf), "%zu / %d", value.size(), cfg.char_limit);
        }
        const ImVec2 csz = font->CalcTextSizeA(badge_sz, FLT_MAX, 0.0f, cbuf);
        const float bw = csz.x + badge_sz * 1.16f;
        draw_pill_badge(dl, font, badge_sz,
                        ImVec2(ix1 - bw, y + (title_sz - badge_sz * 1.48f) * 0.5f),
                        cbuf, theme.surface, theme.border, theme.text_muted);

        draw_text_ellipsis(dl, font, title_sz, ImVec2(ix0 + hmark_w, y),
                           std::max(80.0f, iw - bw - hmark_w - 14.0f), u32(theme.text), q);
        y += title_sz + 6.0f;

        if (!sub.empty()) {
            draw_text_ellipsis(dl, font, sub_sz, ImVec2(ix0 + hmark_w, y),
                               iw - hmark_w, u32(theme.text_muted), sub);
            y += sub_sz + 8.0f;
        }
        y += 18.0f;

        /* Style-aware input well */
        const ImVec2 ip0(ix0, y);
        const ImVec2 ip1(ix1, y + inp_h);
        draw_styled_well(dl, ip0, ip1, theme, true);

        const float tx = ip0.x + 18.0f;
        const float ty = ip0.y + (inp_h - inp_sz) * 0.5f;
        const float text_max_w = (ip1.x - ip0.x) - 36.0f;

        dl->PushClipRect(ImVec2(ip0.x + 12.0f, ip0.y + 4.0f),
                         ImVec2(ip1.x - 12.0f, ip1.y - 4.0f), true);

        float caret_x = tx;
        if (value.empty()) {
            dl->AddText(font, inp_sz, ImVec2(tx, ty),
                        u32(with_alpha(theme.text_muted, 0.72f)), ph.c_str());
        } else if (cfg.password) {
            /* Crisp glowing vector password dots */
            const float dot_r = clampf(inp_sz * 0.18f, 4.0f, 6.5f);
            const float dot_step = dot_r * 3.4f;
            const float total_w = (float)value.size() * dot_step;
            const float scroll_x = (total_w > text_max_w) ? (total_w - text_max_w) : 0.0f;
            const float cy = ip0.y + inp_h * 0.5f;
            for (size_t i = 0; i < value.size(); ++i) {
                const float dx = tx + (float)i * dot_step + dot_r - scroll_x;
                dl->AddCircleFilled(ImVec2(dx, cy), dot_r, u32(theme.text), 16);
            }
            caret_x = tx + (float)cursor * dot_step - scroll_x;
        } else {
            const ImVec2 before_sz = font->CalcTextSizeA(inp_sz, FLT_MAX, 0.0f,
                                                         value.c_str(), value.c_str() + cursor);
            const float scroll_x = (before_sz.x > text_max_w - 10.0f)
                                       ? (before_sz.x - (text_max_w - 10.0f))
                                       : 0.0f;
            dl->AddText(font, inp_sz, ImVec2(tx - scroll_x, ty), u32(theme.text), value.c_str());
            caret_x = tx + before_sz.x - scroll_x;
        }

        const float blink = 0.45f + 0.55f * std::sin(now_sec * 6.5f);
        dl->AddLine(ImVec2(caret_x + 1.0f, ip0.y + inp_h * 0.22f),
                    ImVec2(caret_x + 1.0f, ip0.y + inp_h * 0.78f),
                    u32(with_alpha(theme.accent2, blink)), 2.2f);
        dl->PopClipRect();

        /* Footer: Keycaps (left) + Cancel & Submit CTA (right) */
        const float fy = cmax.y - pad_y * 0.7f - footer_h;
        dl->AddLine(ImVec2(ix0, fy - 6.0f), ImVec2(ix1, fy - 6.0f),
                    u32(with_alpha(theme.border, 0.55f)), 1.0f);

        const float btn_h = footer_h * 0.84f;
        const float btn_y = fy + (footer_h - btn_h) * 0.5f;
        const float btn_sz = font_size * 0.82f;
        const ImVec2 ok_tsz = font->CalcTextSizeA(btn_sz, FLT_MAX, 0.0f, "Submit");
        const float ok_w = std::max(114.0f, ok_tsz.x + btn_sz * 2.0f);
        const ImVec2 cn_tsz = font->CalcTextSizeA(btn_sz, FLT_MAX, 0.0f, "Cancel");
        const float cn_w = std::max(94.0f, cn_tsz.x + btn_sz * 1.7f);

        const ImVec2 ok0(ix1 - ok_w, btn_y);
        const ImVec2 ok1(ix1, btn_y + btn_h);
        ImGui::SetCursorScreenPos(ok0);
        if (ImGui::InvisibleButton("##input_ok", ImVec2(ok_w, btn_h))) {
            confirmed = true;
            done = true;
        }
        draw_liquid_bar(dl, ok0, ok1, 1.0f, theme.accent, theme.accent2, theme, now_sec, false, false);
        dl->AddText(font, btn_sz,
                    ImVec2(ok0.x + (ok_w - ok_tsz.x) * 0.5f, ok0.y + (btn_h - ok_tsz.y) * 0.5f),
                    u32(theme.accent_text), "Submit");

        const ImVec2 cn0(ok0.x - 10.0f - cn_w, btn_y);
        const ImVec2 cn1(ok0.x - 10.0f, btn_y + btn_h);
        ImGui::SetCursorScreenPos(cn0);
        if (ImGui::InvisibleButton("##input_cancel", ImVec2(cn_w, btn_h))) {
            cancelled = true;
            done = true;
        }
        const bool cn_hov = ImGui::IsItemHovered();
        draw_styled_button(dl, cn0, cn1, theme, false, cn_hov, now_sec);
        dl->AddText(font, btn_sz,
                    ImVec2(cn0.x + (cn_w - cn_tsz.x) * 0.5f, cn0.y + (btn_h - cn_tsz.y) * 0.5f),
                    u32(cn_hov ? theme.text : theme.text_muted), "Cancel");

        const float hint_sz = font_size * 0.66f;
        const float kh = hint_sz * 1.42f;
        const float ky = fy + (footer_h - kh) * 0.5f;
        const float ly = fy + (footer_h - hint_sz) * 0.5f;
        float lx = ix0;
        auto leg = [&](const char *ktxt, const char *dtxt) {
            const float kw = std::max(kh, font->CalcTextSizeA(hint_sz, FLT_MAX, 0.0f, ktxt).x + hint_sz * 0.84f);
            const ImVec2 dsz = font->CalcTextSizeA(hint_sz, FLT_MAX, 0.0f, dtxt);
            if (lx + kw + dsz.x + 20.0f > cn0.x - 12.0f) return;
            draw_keycap(dl, font, hint_sz, ImVec2(lx, ky), ktxt, theme);
            lx += kw + 6.0f;
            dl->AddText(font, hint_sz, ImVec2(lx, ly), u32(theme.text_muted), dtxt);
            lx += dsz.x + 14.0f;
        };
        leg("Enter", "Submit");
        leg("Ctrl+V", "Paste");
        leg("Esc", "Cancel");
        leg("^Y", "Style");
        draw_theme_toast(dl, font, font_size, cmin, cmax, theme, theme_idx, theme_toast_ms, SDL_GetTicks(), theme_toast_saved);

        ImGui::End();
        ImGui::Render();
        SDL_SetRenderDrawColorFloat(renderer, theme.bg_bot.x, theme.bg_bot.y, theme.bg_bot.z, 1.0f);
        SDL_RenderClear(renderer);
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
        SDL_RenderPresent(renderer);
    }

    SDL_StopTextInput(window);
    if (cancelled || !confirmed) {
        return kExitCancel;
    }
    return write_text_result(cfg, value);
}

/* -------------------------------------------------------------------------
 * Tactile Liquid-Gradient Slider Card (`sdlk slider`)
 * ------------------------------------------------------------------------- */

static std::string format_slider_val(double v, double step)
{
    char buf[48];
    const double frac = std::fabs(step - std::round(step));
    if (frac < 1e-6) {
        std::snprintf(buf, sizeof(buf), "%.0f", std::round(v));
    } else if (step >= 0.099) {
        std::snprintf(buf, sizeof(buf), "%.1f", v);
    } else {
        std::snprintf(buf, sizeof(buf), "%.2f", v);
    }
    return buf;
}

static int run_slider_mode(const AskConfig &cfg, const AskTheme &initial_theme,
                           SDL_Window *window, SDL_Renderer *renderer,
                           ImFont *font, float font_size)
{
    const float base_font_size = font_size;
    (void)window;
    AskTheme theme = initial_theme;
    int theme_idx = theme_index_for_name(cfg.theme);
    Uint64 theme_toast_ms = 0;
    bool theme_toast_saved = false;
    const double vmin = cfg.slider_min;
    const double vmax = cfg.slider_max;
    const double vstep = cfg.slider_step;
    double val = cfg.slider_val;
    float disp_frac = (float)((val - vmin) / (vmax - vmin));
    Uint64 last_tick_ms = SDL_GetTicks();
    bool dragging = false;
    bool done = false;
    bool confirmed = false;
    bool cancelled = false;

    auto snap_val = [&](double raw) -> double {
        if (raw < vmin) raw = vmin;
        if (raw > vmax) raw = vmax;
        const double steps = std::round((raw - vmin) / vstep);
        double snapped = vmin + steps * vstep;
        if (snapped < vmin) snapped = vmin;
        if (snapped > vmax) snapped = vmax;
        return snapped;
    };
    val = snap_val(val);

    const std::string q = sanitize_display_text(cfg.question);
    const std::string sub = sanitize_display_text(cfg.subtitle);
    const std::string unit = sanitize_display_text(cfg.unit);

    while (!done) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            ImGui_ImplSDL3_ProcessEvent(&event);
            if (event.type == SDL_EVENT_QUIT) {
                cancelled = true;
                done = true;
            } else if (event.type == SDL_EVENT_KEY_DOWN) {
                const SDL_Keycode k = event.key.key;
                const SDL_Keymod mod = event.key.mod;
                const bool shift = (mod & SDL_KMOD_SHIFT) != 0;
                const double delta = vstep * (shift ? 10.0 : 1.0);
                if (k == SDLK_T && (mod & SDL_KMOD_CTRL)) {
                    theme_idx = (theme_idx + 1) % kNumThemes;
                    theme = resolve_theme(kThemeNames[theme_idx]);
                    apply_base_style(ImGui::GetStyle(), theme);
                    theme_toast_saved = false;
                    theme_toast_ms = SDL_GetTicks();
                } else if (k == SDLK_Y && (mod & SDL_KMOD_CTRL)) {
                    set_ui_style_index(g_ui_style_idx + 1);
                    theme_toast_saved = false;
                    theme_toast_ms = SDL_GetTicks();
                } else if (k == SDLK_S && (mod & SDL_KMOD_CTRL)) {
                    if (persist_theme_to_env(kThemeNames[theme_idx])) {
                        theme_toast_saved = true;
                        theme_toast_ms = SDL_GetTicks();
                    }
                } else if (k == SDLK_ESCAPE) {
                    cancelled = true;
                    done = true;
                } else if (k == SDLK_RETURN || k == SDLK_KP_ENTER) {
                    confirmed = true;
                    done = true;
                } else if (k == SDLK_LEFT || k == SDLK_H || k == SDLK_DOWN) {
                    val = snap_val(val - delta);
                } else if (k == SDLK_RIGHT || k == SDLK_L || k == SDLK_UP) {
                    val = snap_val(val + delta);
                } else if (k == SDLK_HOME) {
                    val = vmin;
                } else if (k == SDLK_END) {
                    val = vmax;
                }
            }
        }

        const Uint64 now_ms = SDL_GetTicks();
        const float dt = clampf((float)(now_ms - last_tick_ms) / 1000.0f, 0.001f, 0.1f);
        last_tick_ms = now_ms;
        const float now_sec = (float)now_ms * 0.001f;

        const float target_frac = clampf((float)((val - vmin) / (vmax - vmin)), 0.0f, 1.0f);
        disp_frac += (target_frac - disp_frac) * (1.0f - std::exp(-22.0f * dt));

        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        font = font_for_style(g_ui_style, g_era_fonts.sans ? g_era_fonts.sans : font);

        const ImGuiViewport *vp = ImGui::GetMainViewport();
        font_size = responsive_font_size(cfg, base_font_size, (int)vp->WorkSize.x, (int)vp->WorkSize.y);
        ImGui::SetNextWindowPos(vp->WorkPos);
        ImGui::SetNextWindowSize(vp->WorkSize);
        ImGui::Begin("##slider_canvas", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoBackground);

        ImDrawList *dl = ImGui::GetWindowDrawList();
        const float ideal_card_h = clampf(font_size * 14.0f + (sub.empty() ? 0.0f : font_size * 1.4f),
                                          font_size * 13.0f, font_size * 19.0f);
        ImVec2 cmin, cmax;
        draw_glass_frame(dl, vp->WorkPos, vp->WorkSize, theme, cmin, cmax, ideal_card_h);

        const float cw = cmax.x - cmin.x;
        const float ch = cmax.y - cmin.y;
        const float pad_x = clampf(cw * 0.045f, 20.0f, 38.0f);
        const float pad_y = clampf(ch * 0.055f, 18.0f, 30.0f);
        const float ix0 = cmin.x + pad_x;
        const float ix1 = cmax.x - pad_x;
        const float iw = ix1 - ix0;

        const float title_sz = font_size * 1.20f;
        const float sub_sz = font_size * 0.78f;
        const float val_sz = font_size * 1.85f;
        const float track_h = clampf(font_size * 0.62f, 14.0f, 22.0f);
        const float tick_sz = font_size * 0.70f;
        const float footer_h = std::max(font_size * 1.60f, 44.0f);

        const float stack_h = title_sz + (sub.empty() ? 0.0f : (sub_sz + 8.0f)) + 34.0f + track_h + 16.0f + tick_sz;
        float y = cmin.y + std::max(pad_y, (ch - footer_h - pad_y - stack_h) * 0.42f);

        /* Hero title (left) + large tabular readout (right) */
        const std::string vtxt = format_slider_val(val, vstep) + unit;
        const ImVec2 vsz = font->CalcTextSizeA(val_sz, FLT_MAX, 0.0f, vtxt.c_str());
        dl->AddText(font, val_sz, ImVec2(ix1 - vsz.x, y - (val_sz - title_sz) * 0.30f),
                    u32(theme.heading), vtxt.c_str());

        const float hmark_w = draw_styled_header_mark(dl, ix0, y, title_sz, theme);
        draw_text_ellipsis(dl, font, title_sz, ImVec2(ix0 + hmark_w, y),
                           std::max(80.0f, iw - vsz.x - hmark_w - 16.0f), u32(theme.text), q);
        y += title_sz + 6.0f;

        if (!sub.empty()) {
            draw_text_ellipsis(dl, font, sub_sz, ImVec2(ix0 + hmark_w, y),
                               std::max(80.0f, iw - vsz.x - hmark_w - 16.0f), u32(theme.text_muted), sub);
            y += sub_sz + 8.0f;
        }
        y += 28.0f;

        /* Interactive track hit area */
        const float hit_pad = 16.0f;
        const ImVec2 tr0(ix0, y);
        const ImVec2 tr1(ix1, y + track_h);
        ImGui::SetCursorScreenPos(ImVec2(tr0.x, tr0.y - hit_pad));
        ImGui::InvisibleButton("##slider_track", ImVec2(iw, track_h + hit_pad * 2.0f));
        if (ImGui::IsItemActive() || (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left))) {
            dragging = true;
        }
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            dragging = false;
        }
        if (dragging) {
            const float mx = ImGui::GetIO().MousePos.x;
            const float f = clampf((mx - tr0.x) / std::max(1.0f, iw), 0.0f, 1.0f);
            val = snap_val(vmin + (double)f * (vmax - vmin));
        }

        draw_liquid_bar(dl, tr0, tr1, disp_frac, theme.accent, theme.accent2, theme, now_sec, false, true);

        /* Style-aware thumb */
        const float thumb_r = track_h * 0.85f;
        const float thumb_x = tr0.x + disp_frac * iw;
        const float thumb_y = (tr0.y + tr1.y) * 0.5f;
        if (style_is_beveled(g_ui_style) || g_ui_style == UiStyle::Brutal ||
            g_ui_style == UiStyle::Eink || g_ui_style == UiStyle::Gem) {
            const ImVec2 tp0(thumb_x - thumb_r * 0.72f, thumb_y - thumb_r);
            const ImVec2 tp1(thumb_x + thumb_r * 0.72f, thumb_y + thumb_r);
            dl->AddRectFilled(tp0, tp1, u32(theme.surface), 0.0f);
            if (style_is_beveled(g_ui_style)) {
                draw_bevel_3d(dl, tp0, tp1, true, theme.is_light, 2.0f);
            }
            dl->AddRect(tp0, tp1, u32(theme.is_light ? rgb_hex(0x000000) : rgb_hex(0xDCE4F0)), 0.0f, 0,
                        g_ui_style == UiStyle::Brutal ? 2.2f : 1.2f);
        } else if (g_ui_style == UiStyle::Neon || g_ui_style == UiStyle::Blueprint || g_ui_style == UiStyle::Scope) {
            ImVec2 d[4] = {
                ImVec2(thumb_x, thumb_y - thumb_r * 1.15f), ImVec2(thumb_x + thumb_r * 1.15f, thumb_y),
                ImVec2(thumb_x, thumb_y + thumb_r * 1.15f), ImVec2(thumb_x - thumb_r * 1.15f, thumb_y)
            };
            dl->AddConvexPolyFilled(d, 4, u32(theme.is_light ? rgb_hex(0xFFFFFF) : rgb_hex(0x060C1A)));
            dl->AddPolyline(d, 4, u32(with_alpha(theme.accent2, 0.30f)), ImDrawFlags_Closed, 5.0f);
            dl->AddPolyline(d, 4, u32(theme.accent2), ImDrawFlags_Closed, 2.0f);
        } else if (g_ui_style == UiStyle::Mica || g_ui_style == UiStyle::Omarchy || g_ui_style == UiStyle::Teenage) {
            /* Double-ring circular hardware / Fluent slider thumb */
            dl->AddCircleFilled(ImVec2(thumb_x, thumb_y), thumb_r, u32(theme.surface), 32);
            dl->AddCircle(ImVec2(thumb_x, thumb_y), thumb_r, u32(theme.border), 32, 1.5f);
            dl->AddCircleFilled(ImVec2(thumb_x, thumb_y), thumb_r * (dragging ? 0.62f : 0.52f),
                                u32(g_ui_style == UiStyle::Teenage ? rgb_hex(0xFF5500) : theme.accent), 24);
        } else {
            if (g_ui_style == UiStyle::Aqua) {
                dl->AddCircleFilled(ImVec2(thumb_x, thumb_y), thumb_r * 1.55f,
                                    u32(with_alpha(theme.accent2, dragging ? 0.34f : 0.20f)), 32);
            }
            dl->AddCircleFilled(ImVec2(thumb_x, thumb_y), thumb_r,
                                u32(theme.is_light ? rgb_hex(0xFFFFFF) : rgb_hex(0xF5F8FF)), 32);
            dl->AddCircle(ImVec2(thumb_x, thumb_y), thumb_r, u32(theme.accent), 32, 2.2f);
        }

        /* Min / Mid / Max tick labels */
        const float ty = tr1.y + 14.0f;
        const std::string min_s = format_slider_val(vmin, vstep) + unit;
        const std::string mid_s = format_slider_val((vmin + vmax) * 0.5, vstep) + unit;
        const std::string max_s = format_slider_val(vmax, vstep) + unit;
        const ImVec2 midsz = font->CalcTextSizeA(tick_sz, FLT_MAX, 0.0f, mid_s.c_str());
        const ImVec2 maxsz = font->CalcTextSizeA(tick_sz, FLT_MAX, 0.0f, max_s.c_str());
        dl->AddText(font, tick_sz, ImVec2(ix0, ty), u32(theme.text_muted), min_s.c_str());
        dl->AddText(font, tick_sz, ImVec2(ix0 + (iw - midsz.x) * 0.5f, ty),
                    u32(with_alpha(theme.text_muted, 0.72f)), mid_s.c_str());
        dl->AddText(font, tick_sz, ImVec2(ix1 - maxsz.x, ty), u32(theme.text_muted), max_s.c_str());

        /* Footer */
        const float fy = cmax.y - pad_y * 0.7f - footer_h;
        dl->AddLine(ImVec2(ix0, fy - 6.0f), ImVec2(ix1, fy - 6.0f),
                    u32(with_alpha(theme.border, 0.55f)), 1.0f);

        const float btn_h = footer_h * 0.84f;
        const float btn_y = fy + (footer_h - btn_h) * 0.5f;
        const float btn_sz = font_size * 0.82f;
        const ImVec2 ok_tsz = font->CalcTextSizeA(btn_sz, FLT_MAX, 0.0f, "Confirm");
        const float ok_w = std::max(114.0f, ok_tsz.x + btn_sz * 2.0f);
        const ImVec2 cn_tsz = font->CalcTextSizeA(btn_sz, FLT_MAX, 0.0f, "Cancel");
        const float cn_w = std::max(94.0f, cn_tsz.x + btn_sz * 1.7f);

        const ImVec2 ok0(ix1 - ok_w, btn_y);
        const ImVec2 ok1(ix1, btn_y + btn_h);
        ImGui::SetCursorScreenPos(ok0);
        if (ImGui::InvisibleButton("##slider_ok", ImVec2(ok_w, btn_h))) {
            confirmed = true;
            done = true;
        }
        draw_liquid_bar(dl, ok0, ok1, 1.0f, theme.accent, theme.accent2, theme, now_sec, false, false);
        dl->AddText(font, btn_sz,
                    ImVec2(ok0.x + (ok_w - ok_tsz.x) * 0.5f, ok0.y + (btn_h - ok_tsz.y) * 0.5f),
                    u32(theme.accent_text), "Confirm");

        const ImVec2 cn0(ok0.x - 10.0f - cn_w, btn_y);
        const ImVec2 cn1(ok0.x - 10.0f, btn_y + btn_h);
        ImGui::SetCursorScreenPos(cn0);
        if (ImGui::InvisibleButton("##slider_cancel", ImVec2(cn_w, btn_h))) {
            cancelled = true;
            done = true;
        }
        const bool cn_hov = ImGui::IsItemHovered();
        draw_styled_button(dl, cn0, cn1, theme, false, cn_hov, now_sec);
        dl->AddText(font, btn_sz,
                    ImVec2(cn0.x + (cn_w - cn_tsz.x) * 0.5f, cn0.y + (btn_h - cn_tsz.y) * 0.5f),
                    u32(cn_hov ? theme.text : theme.text_muted), "Cancel");

        const float hint_sz = font_size * 0.66f;
        const float kh = hint_sz * 1.42f;
        const float ky = fy + (footer_h - kh) * 0.5f;
        const float ly = fy + (footer_h - hint_sz) * 0.5f;
        float lx = ix0;
        auto leg = [&](const char *ktxt, const char *dtxt) {
            const float kw = std::max(kh, font->CalcTextSizeA(hint_sz, FLT_MAX, 0.0f, ktxt).x + hint_sz * 0.84f);
            const ImVec2 dsz = font->CalcTextSizeA(hint_sz, FLT_MAX, 0.0f, dtxt);
            if (lx + kw + dsz.x + 20.0f > cn0.x - 12.0f) return;
            draw_keycap(dl, font, hint_sz, ImVec2(lx, ky), ktxt, theme);
            lx += kw + 6.0f;
            dl->AddText(font, hint_sz, ImVec2(lx, ly), u32(theme.text_muted), dtxt);
            lx += dsz.x + 14.0f;
        };
        leg("Left/Right", "Adjust");
        leg("Shift", "10x");
        leg("Enter", "Confirm");
        leg("Esc", "Cancel");
        leg("^Y", "Style");
        draw_theme_toast(dl, font, font_size, cmin, cmax, theme, theme_idx, theme_toast_ms, now_ms, theme_toast_saved);

        ImGui::End();
        ImGui::Render();
        SDL_SetRenderDrawColorFloat(renderer, theme.bg_bot.x, theme.bg_bot.y, theme.bg_bot.z, 1.0f);
        SDL_RenderClear(renderer);
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
        SDL_RenderPresent(renderer);
    }

    if (cancelled || !confirmed) {
        return kExitCancel;
    }
    return write_text_result(cfg, format_slider_val(val, vstep));
}

#include "sdl_kitty_gum_widgets.hpp"
#include "sdl_kitty_showcase_chart.hpp"

} /* namespace */

/* Fast native Kitty graphics (a=q) + keyboard (CSI ? u) probe on /dev/tty.
 * Runs before SDL_Init so scripts/sdlk avoids Python startup latency (~40ms). */
static int run_probe_caps()
{
    int fd = open("/dev/tty", O_RDWR | O_NOCTTY);
    if (fd < 0) {
        std::printf("gfx=0 kb=0\n");
        return 1;
    }
    struct termios oldt{};
    if (tcgetattr(fd, &oldt) != 0) {
        close(fd);
        std::printf("gfx=0 kb=0\n");
        return 1;
    }
    struct termios raw = oldt;
    cfmakeraw(&raw);
    if (tcsetattr(fd, TCSANOW, &raw) != 0) {
        close(fd);
        std::printf("gfx=0 kb=0\n");
        return 1;
    }

    static const char kQuery[] = "\033_Ga=q,t=d,f=24,s=1,v=1,i=31;AAAA\033\\\033[?u\033[c";
    (void)write(fd, kQuery, sizeof(kQuery) - 1);

    std::string buf;
    buf.reserve(256);
    for (int slice = 0; slice < 12; ++slice) {
        struct pollfd pfd{};
        pfd.fd = fd;
        pfd.events = POLLIN;
        const int pr = poll(&pfd, 1, 30);
        if (pr <= 0) {
            if (!buf.empty()) break;
            continue;
        }
        char chunk[512];
        const ssize_t n = read(fd, chunk, sizeof(chunk));
        if (n <= 0) break;
        buf.append(chunk, (size_t)n);
        /* Stop early as soon as DA1 (\033[?...c) arrives (skipping CSI ? ... u) */
        bool saw_da1 = false;
        size_t da = 0;
        while ((da = buf.find("\033[?", da)) != std::string::npos) {
            size_t p = da + 3;
            while (p < buf.size() && ((buf[p] >= '0' && buf[p] <= '9') || buf[p] == ';')) ++p;
            if (p < buf.size() && buf[p] == 'c') { saw_da1 = true; break; }
            da += 3;
        }
        if (saw_da1) break;
        if (buf.size() > 1024) break;
    }

    tcsetattr(fd, TCSADRAIN, &oldt);
    close(fd);

    const bool gfx_ok = (buf.find("_Gi=31;OK") != std::string::npos ||
                         buf.find("Gi=31;OK") != std::string::npos);
    bool kb_ok = false;
    size_t pos = 0;
    while ((pos = buf.find("\033[?", pos)) != std::string::npos) {
        size_t p = pos + 3;
        while (p < buf.size() && ((buf[p] >= '0' && buf[p] <= '9') || buf[p] == ';')) ++p;
        if (p < buf.size() && buf[p] == 'u') {
            kb_ok = true;
            break;
        }
        pos += 3;
    }
    std::printf("gfx=%d kb=%d\n", gfx_ok ? 1 : 0, kb_ok ? 1 : 0);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc >= 2 && std::strcmp(argv[1], "--probe-caps") == 0) {
        return run_probe_caps();
    }
    AskConfig cfg;
    if (!parse_args(argc, argv, &cfg)) {
        usage(argv[0]);
        return 2;
    }

    const bool headless_export = !cfg.export_png.empty();
    if (headless_export) {
        SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
        SDL_SetHintWithPriority(SDL_HINT_RENDER_DRIVER, "software", SDL_HINT_OVERRIDE);
        if (!SDL_Init(SDL_INIT_VIDEO)) {
            SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "offscreen", SDL_HINT_OVERRIDE);
            if (!SDL_Init(SDL_INIT_VIDEO)) {
                std::fprintf(stderr, "SDL_Init (headless): %s\n", SDL_GetError());
                return 2;
            }
        }
    } else {
        SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "kitty");
        if (!SDL_Init(SDL_INIT_VIDEO)) {
            std::fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
            return 2;
        }
    }

    SDL_Window *window = SDL_CreateWindow(
        "sdl-kitty-ask",
        headless_export ? cfg.export_w : 0,
        headless_export ? cfg.export_h : 0,
        headless_export ? 0 : SDL_WINDOW_RESIZABLE);
    if (!window) {
        std::fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError());
        SDL_Quit();
        return 2;
    }

    SDL_Renderer *renderer = SDL_CreateRenderer(window, headless_export ? "software" : nullptr);
    if (!renderer) {
        std::fprintf(stderr, "SDL_CreateRenderer: %s\n", SDL_GetError());
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 2;
    }
    if (!headless_export) {
        SDL_SetRenderVSync(renderer, 1);
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = nullptr;

    ImGui::StyleColorsDark();
    std::string theme_name = cfg.theme;
    if (theme_name.empty()) {
        const char *env_theme = std::getenv("SDL_KITTY_ASK_THEME");
        if (env_theme && env_theme[0]) {
            theme_name = env_theme;
        }
    }
    cfg.theme = theme_name;
    std::string style_name = cfg.ui_style;
    if (style_name.empty()) {
        const char *env_style = std::getenv("SDL_KITTY_ASK_STYLE");
        if (env_style && env_style[0]) {
            style_name = env_style;
        }
    }
    cfg.ui_style = style_name;
    set_ui_style_index(resolve_style_index(style_name));
    if (theme_name.empty() && g_ui_style == UiStyle::Omarchy) {
        theme_name = "omarchy";
        cfg.theme = theme_name;
    }
    const AskTheme theme = resolve_theme(theme_name);
    ImGuiStyle &style = ImGui::GetStyle();
    apply_base_style(style, theme);

    int fb_w = 0, fb_h = 0;
    SDL_GetWindowSizeInPixels(window, &fb_w, &fb_h);

    /* Balanced Retina typography sizing (crisp Raycast/Linear density) */
    float font_size = cfg.font_size;
    if (font_size <= 0.0f) {
        const char *env_sz = std::getenv("SDL_KITTY_ASK_FONT_SIZE");
        if (env_sz && env_sz[0]) {
            font_size = (float)std::atof(env_sz);
        }
    }
    if (font_size <= 0.0f) {
        int vp_rows = 0;
        const char *vp_env = std::getenv("SDL_KITTY_VIEWPORT");
        if (vp_env && vp_env[0]) {
            int c = 0, r = 0, w = 0, h = 0;
            if (std::sscanf(vp_env, "%d,%d,%d,%d", &c, &r, &w, &h) == 4 && h > 0) {
                vp_rows = h;
            }
        }
        if (vp_rows > 0 && fb_h > 0) {
            const float px_per_row = (float)fb_h / (float)vp_rows;
            font_size = px_per_row * 1.15f;
            const float max_fit = (float)fb_h / 13.5f;
            if (font_size > max_fit) font_size = max_fit;
            if (font_size > 34.0f) font_size = 34.0f;
            if (font_size < 22.0f) font_size = 22.0f;
        } else if (fb_h >= 1600) {
            font_size = clampf((float)fb_h / 38.0f, 42.0f, 56.0f);
        } else if (fb_h >= 1200) {
            font_size = 38.0f;
        } else if (fb_h >= 820) {
            font_size = 32.0f;
        } else if (fb_h >= 600) {
            font_size = 28.0f;
        } else {
            font_size = 24.0f;
        }
    }
    font_size = clampf(font_size, 14.0f, 64.0f);

    ImFontConfig fcfg;
    fcfg.OversampleH = 2;
    fcfg.OversampleV = 2;
    fcfg.PixelSnapH = true;
    ImFont *font = nullptr;
    bool used_custom_font = false;
    const char *custom_font = std::getenv("SDL_KITTY_ASK_FONT");
    if (custom_font && custom_font[0]) {
        font = io.Fonts->AddFontFromFileTTF(custom_font, font_size, &fcfg);
        if (font) used_custom_font = true;
    }
    if (!font) {
        font = io.Fonts->AddFontFromMemoryCompressedTTF(
            GeistRegular_compressed_data, (int)GeistRegular_compressed_size,
            font_size, &fcfg);
    }
    if (!font) {
        font = io.Fonts->AddFontDefaultVector(&fcfg);
    }
    init_era_fonts(io, font, font_size, used_custom_font);
    style.FontSizeBase = font_size;

    ImGui_ImplSDL3_InitForSDLRenderer(window, renderer);
    ImGui_ImplSDLRenderer3_Init(renderer);

    int rc = kExitCancel;
    switch (cfg.mode) {
    case CardMode::Progress:
        rc = run_progress_mode(cfg, theme, window, renderer, font, font_size);
        break;
    case CardMode::Confirm:
        rc = run_confirm_mode(cfg, theme, window, renderer, font, font_size);
        break;
    case CardMode::Input:
        rc = run_input_mode(cfg, theme, window, renderer, font, font_size);
        break;
    case CardMode::Slider:
        rc = run_slider_mode(cfg, theme, window, renderer, font, font_size);
        break;
    case CardMode::File:
        rc = run_file_mode(cfg, theme, window, renderer, font, font_size);
        break;
    case CardMode::Table:
        rc = run_table_mode(cfg, theme, window, renderer, font, font_size);
        break;
    case CardMode::Write:
        rc = run_write_mode(cfg, theme, window, renderer, font, font_size);
        break;
    case CardMode::Pager:
        rc = run_pager_mode(cfg, theme, window, renderer, font, font_size);
        break;
    case CardMode::Render:
        rc = run_render_mode(cfg, theme, window, renderer, font, font_size);
        break;
    case CardMode::Styles:
        rc = run_styles_mode(cfg, theme, window, renderer, font, font_size);
        break;
    case CardMode::Chart:
        rc = run_chart_mode(cfg, theme, window, renderer, font, font_size);
        break;
    case CardMode::Ask:
    default:
        rc = run_ask_mode(cfg, theme, window, renderer, font, font_size);
        break;
    }

    if (headless_export && rc == 0) {
        SDL_Surface *snap = SDL_RenderReadPixels(renderer, nullptr);
        if (!snap || !SDL_SavePNG(snap, cfg.export_png.c_str())) {
            std::fprintf(stderr, "export-png failed (%s): %s\n", cfg.export_png.c_str(), SDL_GetError());
            rc = 1;
        }
        if (snap) SDL_DestroySurface(snap);
    }

    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    /* Drain any late terminal probe replies (XTVERSION/DA1/XTWINOPS/APC) while
     * the TTY is still in raw no-echo mode so nothing leaks to the shell prompt. */
    if (!headless_export) {
        drain_late_tty_replies(cfg.static_print ? 50 : 25, cfg.static_print ? 180 : 80);
    }
    SDL_Quit();
    return rc;
}
