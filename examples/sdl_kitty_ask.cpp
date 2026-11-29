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
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <errno.h>
#include <fcntl.h>
#include <map>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace {

static const int kMinOptions = 2;
static const int kMaxExitSingleOptions = 16;
static const int kMaxExitMultiOptions = 7;
static const int kMaxFileOptions = 512;
static const int kExitCancel = 255;
static const int kSparkSamples = 64;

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
    Slider
};

struct AskConfig {
    CardMode mode = CardMode::Ask;
    bool multi = false;
    bool progress = false;
    bool indeterminate = false;
    bool wait_on_done = false;
    bool force_preview = false;
    bool print_labels = false;
    bool start_filter = false;
    bool password = false;
    bool default_yes = true;
    int select_limit = 0; /* 0 = unlimited in --multi */
    int char_limit = 256;
    int auto_close_ms = 0;
    float font_size = 0.0f; /* 0 = auto from framebuffer */
    double slider_min = 0.0;
    double slider_max = 100.0;
    double slider_step = 1.0;
    double slider_val = 50.0;
    bool slider_val_set = false;
    std::string theme;
    std::string out_path;
    std::string feed_path;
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
    Sparkle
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
    case VecIcon::None:
        break;
    }
}

/* Layered glassmorphic canvas + elevated card chrome */
static void draw_glass_frame(ImDrawList *dl, ImVec2 wp, ImVec2 ws,
                             const AskTheme &theme, ImVec2 &card_min, ImVec2 &card_max)
{
    /* Full-canvas vertical gradient */
    dl->AddRectFilledMultiColor(wp, ImVec2(wp.x + ws.x, wp.y + ws.y),
                                u32(theme.bg_top), u32(theme.bg_top),
                                u32(theme.bg_bot), u32(theme.bg_bot));

    /* Subtle ambient radial accent glow in top-left & lower-right */
    const float glow_r = std::max(ws.x, ws.y) * 0.42f;
    const ImVec2 g1(wp.x + ws.x * 0.16f, wp.y + ws.y * 0.08f);
    const ImVec2 g2(wp.x + ws.x * 0.88f, wp.y + ws.y * 0.92f);
    const float base_a = theme.is_light ? 0.045f : 0.032f;
    for (int i = 4; i >= 1; --i) {
        const float frac = (float)i / 4.0f;
        const float a = base_a * (1.25f - frac);
        dl->AddCircleFilled(g1, glow_r * frac, u32(with_alpha(theme.accent, a)), 48);
        dl->AddCircleFilled(g2, glow_r * 0.75f * frac, u32(with_alpha(theme.accent2, a * 0.8f)), 48);
    }

    const float margin = clampf(std::min(ws.x, ws.y) * 0.022f, 8.0f, 18.0f);
    const float radius = 14.0f;
    card_min = ImVec2(wp.x + margin, wp.y + margin);
    card_max = ImVec2(wp.x + ws.x - margin, wp.y + ws.y - margin);

    /* Soft multi-layer elevation shadow */
    if (!theme.is_light) {
        for (int s = 3; s >= 1; --s) {
            const float pad = (float)s * 3.0f;
            dl->AddRectFilled(ImVec2(card_min.x - pad * 0.5f, card_min.y + pad * 0.6f),
                              ImVec2(card_max.x + pad * 0.5f, card_max.y + pad * 1.1f),
                              IM_COL32(0, 0, 0, 22), radius + pad * 0.4f);
        }
    } else {
        for (int s = 3; s >= 1; --s) {
            const float pad = (float)s * 2.5f;
            dl->AddRectFilled(ImVec2(card_min.x - pad * 0.4f, card_min.y + pad * 0.6f),
                              ImVec2(card_max.x + pad * 0.4f, card_max.y + pad * 1.0f),
                              IM_COL32(15, 23, 42, 11), radius + pad * 0.3f);
        }
    }

    /* Main card fill */
    dl->AddRectFilled(card_min, card_max, u32(theme.card_bg), radius);

    /* Top specular glass sheen hairline */
    const ImVec2 sheen_p0(card_min.x + radius, card_min.y + 1.0f);
    const ImVec2 sheen_p1(card_max.x - radius, card_min.y + 2.2f);
    const ImU32 sheen_hi = theme.is_light ? IM_COL32(255, 255, 255, 220) : IM_COL32(255, 255, 255, 38);
    const ImU32 sheen_lo = theme.is_light ? IM_COL32(255, 255, 255, 0) : IM_COL32(255, 255, 255, 0);
    dl->AddRectFilledMultiColor(sheen_p0, sheen_p1, sheen_hi, sheen_hi, sheen_lo, sheen_lo);

    /* Crisp card hairline border */
    dl->AddRect(card_min, card_max, u32(theme.card_border), radius, 0, 1.2f);
}

/* Tactile macOS/Raycast keycap pill */
static float draw_keycap(ImDrawList *dl, ImFont *font, float font_sz,
                         ImVec2 pos, const char *label, const AskTheme &theme,
                         bool highlighted = false)
{
    const ImVec2 tsz = font->CalcTextSizeA(font_sz, FLT_MAX, 0.0f, label);
    const float pad_x = std::max(font_sz * 0.42f, 6.0f);
    const float h = font_sz * 1.42f;
    const float w = std::max(h, tsz.x + pad_x * 2.0f);
    const float r = clampf(h * 0.28f, 4.0f, 7.0f);

    const ImVec2 p0 = pos;
    const ImVec2 p1(pos.x + w, pos.y + h);

    /* Subtle bottom bevel */
    dl->AddRectFilled(ImVec2(p0.x, p0.y + 1.5f), ImVec2(p1.x, p1.y + 1.5f),
                      theme.is_light ? IM_COL32(15, 23, 42, 24) : IM_COL32(0, 0, 0, 75), r);

    const ImVec4 bg = highlighted ? with_alpha(theme.accent, 0.24f) : theme.keycap_bg;
    const ImVec4 bd = highlighted ? with_alpha(theme.accent, 0.75f) : theme.keycap_border;
    const ImVec4 fg = highlighted ? theme.accent : theme.text_muted;

    dl->AddRectFilled(p0, p1, u32(bg), r);
    dl->AddRect(p0, p1, u32(bd), r, 0, 1.0f);
    dl->AddText(font, font_sz,
                ImVec2(p0.x + (w - tsz.x) * 0.5f, p0.y + (h - tsz.y) * 0.5f),
                u32(fg), label);
    return w;
}

/* Pill badge (e.g. "SINGLE", "3 SELECTED", "00:14", "ETA 00:08") */
static float draw_pill_badge(ImDrawList *dl, ImFont *font, float font_sz,
                             ImVec2 pos, const char *text, ImVec4 bg, ImVec4 border, ImVec4 fg)
{
    const ImVec2 tsz = font->CalcTextSizeA(font_sz, FLT_MAX, 0.0f, text);
    const float pad_x = font_sz * 0.58f;
    const float h = font_sz * 1.48f;
    const float w = tsz.x + pad_x * 2.0f;
    const float r = h * 0.5f;
    const ImVec2 p1(pos.x + w, pos.y + h);
    dl->AddRectFilled(pos, p1, u32(bg), r);
    if (border.w > 0.01f) {
        dl->AddRect(pos, p1, u32(border), r, 0, 1.0f);
    }
    dl->AddText(font, font_sz,
                ImVec2(pos.x + pad_x, pos.y + (h - tsz.y) * 0.5f),
                u32(fg), text);
    return w;
}

/* Razor-sharp anti-aliased liquid-gradient pill bar (zero stair-stepped caps) */
static void draw_liquid_bar(ImDrawList *dl, ImVec2 p0, ImVec2 p1, float frac,
                            ImVec4 col_l, ImVec4 col_r, const AskTheme &theme,
                            float now_sec, bool active, bool draw_track = true)
{
    frac = clampf(frac, 0.0f, 1.0f);
    const float w = p1.x - p0.x;
    const float h = p1.y - p0.y;
    if (w <= 2.0f || h <= 2.0f) {
        return;
    }
    const float r = h * 0.5f;
    const float cy = (p0.y + p1.y) * 0.5f;

    /* Recessed track */
    if (draw_track) {
        dl->AddRectFilled(p0, p1, u32(theme.well_bg), r);
        dl->AddRect(p0, p1, u32(with_alpha(theme.border, 0.85f)), r, 0, 1.0f);
    }

    if (frac <= 0.002f) {
        return;
    }

    const float fill_w = std::max(h, w * frac);
    const float fill_x1 = std::min(p1.x, p0.x + fill_w);
    const float actual_w = fill_x1 - p0.x;
    const float fr = std::min(r, actual_w * 0.5f);
    const float end_u = clampf(actual_w / std::max(1.0f, w), 0.0f, 1.0f);
    const ImVec4 c_end = lerp_col(col_l, col_r, end_u);

    if (actual_w <= h + 1.0f) {
        /* Compact pill (circle or short rounded rect): pure anti-aliased AddRectFilled */
        dl->AddRectFilled(p0, ImVec2(fill_x1, p1.y), u32(col_l), fr);
    } else {
        /* Anti-aliased left & right circular end-caps + seamless horizontal gradient body */
        const float mid_x0 = p0.x + fr;
        const float mid_x1 = fill_x1 - fr;

        dl->AddCircleFilled(ImVec2(mid_x0, cy), fr, u32(col_l), 36);
        dl->AddCircleFilled(ImVec2(mid_x1, cy), fr, u32(c_end), 36);
        dl->AddRectFilledMultiColor(ImVec2(mid_x0, p0.y), ImVec2(mid_x1, p1.y),
                                    u32(col_l), u32(c_end), u32(c_end), u32(col_l));

        /* Subtle top gloss sheen on progress tracks (omitted on short pill buttons to keep caps seamless) */
        if (draw_track) {
            dl->AddRectFilledMultiColor(ImVec2(mid_x0, p0.y + 1.0f),
                                        ImVec2(mid_x1, cy),
                                        IM_COL32(255, 255, 255, 42), IM_COL32(255, 255, 255, 42),
                                        IM_COL32(255, 255, 255, 0),  IM_COL32(255, 255, 255, 0));
        }

        /* Animated gloss shimmer wave clipped inside pill body */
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

    /* Soft glowing specular tip at leading edge while active */
    if (active && frac > 0.01f && frac < 0.995f) {
        const ImVec2 tip(fill_x1 - fr * 0.55f, cy);
        dl->AddCircleFilled(tip, r * 1.45f, u32(with_alpha(c_end, 0.22f)), 24);
        dl->AddCircleFilled(tip, r * 0.72f, IM_COL32(255, 255, 255, 130), 20);
    }
}

/* Smooth area-filled throughput / velocity sparkline (inspired by SDL_kittyhud.c) */
static void draw_sparkline_panel(ImDrawList *dl, ImFont *font, float base_sz,
                                 ImVec2 p0, ImVec2 p1,
                                 const float *ring, int head, int count,
                                 const char *label, const char *metric_str,
                                 const AskTheme &theme)
{
    const float rad = 10.0f;
    dl->AddRectFilled(p0, p1, u32(theme.well_bg), rad);
    dl->AddRect(p0, p1, u32(theme.border), rad, 0, 1.0f);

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
                 "  %s [--multi|-m] [--limit N] [--filter] [--print] [--out FILE]\n"
                 "     [--subtitle TEXT] [--placeholder TEXT] [--preview] [--font-size PX] [--theme NAME]\n"
                 "     \"Question\" [--tab \"Name\"] \"Opt[|Sub[|img.png]]\" ...\n"
                 "  %s --confirm [--affirmative YES] [--negative NO] [--default-no] [--subtitle TEXT] \"Question\"\n"
                 "  %s --input [--placeholder TEXT] [--value TEXT] [--password] [--char-limit N] [--out FILE] \"Prompt\"\n"
                 "  %s --slider [--min N] [--max N] [--step N] [--value N] [--unit TEXT] [--out FILE] \"Prompt\"\n"
                 "  %s --progress --feed FILE [--indeterminate] [--wait] [--auto-close MS] [--subtitle TEXT] \"Title\"\n"
                 "  Themes: tokyo (default), catppuccin, nord, amber, light.\n"
                 "  Env: SDL_KITTY_ASK_THEME, SDL_KITTY_ASK_FONT_SIZE (px), SDL_KITTY_ASK_FONT (/path/to/font.ttf).\n"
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
        } else if (std::strcmp(a, "--progress") == 0) {
            cfg->progress = true;
            cfg->mode = CardMode::Progress;
        } else if (std::strcmp(a, "--indeterminate") == 0) {
            cfg->indeterminate = true;
        } else if (std::strcmp(a, "--confirm") == 0) {
            cfg->mode = CardMode::Confirm;
        } else if (std::strcmp(a, "--input") == 0) {
            cfg->mode = CardMode::Input;
        } else if (std::strcmp(a, "--slider") == 0) {
            cfg->mode = CardMode::Slider;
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
        } else if (std::strcmp(a, "--limit") == 0) {
            if (i + 1 >= argc) { std::fprintf(stderr, "--limit requires a number\n"); return false; }
            cfg->select_limit = std::max(0, std::atoi(argv[++i]));
            if (cfg->select_limit != 1) cfg->multi = true;
        } else if (std::strcmp(a, "--char-limit") == 0) {
            if (i + 1 >= argc) { std::fprintf(stderr, "--char-limit requires a number\n"); return false; }
            cfg->char_limit = clampf((float)std::atoi(argv[++i]), 1.0f, 4096.0f);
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
            if (i + 1 >= argc) { std::fprintf(stderr, "--selected requires text\n"); return false; }
            cfg->preselected.push_back(argv[++i]);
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
        if (cfg->question.empty()) cfg->question = "Are you sure?";
        return true;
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

static int run_progress_mode(const AskConfig &cfg, const AskTheme &theme,
                             SDL_Window *window, SDL_Renderer *renderer,
                             ImFont *font, float font_size)
{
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
    float pct = 0.0f;
    float display_pct = 0.0f;
    bool sub_active = false;
    float sub_pct = 0.0f;
    float display_sub_pct = 0.0f;
    std::string sub_label;
    std::vector<ParsedLog> logs;
    bool scroll_bottom = false;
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
            if (logs.size() > 500) {
                logs.erase(logs.begin());
            }
            scroll_bottom = true;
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
            pct = 1.0f;
            sub_active = false;
            status = (s.size() > 5) ? sanitize_display_text(s.substr(5)) : "Done";
            if (!finished) {
                finished = true;
                finished_at_ms = now_ms;
            }
        } else if (s == "error" || s.rfind("error ", 0) == 0) {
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
    (void)window;

    while (running) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            ImGui_ImplSDL3_ProcessEvent(&event);
            if (event.type == SDL_EVENT_QUIT) {
                cancelled = !finished;
                running = false;
            } else if (event.type == SDL_EVENT_KEY_DOWN) {
                if (event.key.key == SDLK_ESCAPE) {
                    cancelled = !finished;
                    running = false;
                } else if (finished &&
                           (event.key.key == SDLK_RETURN ||
                            event.key.key == SDLK_KP_ENTER ||
                            event.key.key == SDLK_SPACE)) {
                    running = false;
                }
            }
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

        /* Smooth exponential bar interpolation */
        const float alpha = 1.0f - std::exp(-13.0f * dt);
        display_pct += (pct - display_pct) * alpha;
        if (std::fabs(pct - display_pct) < 0.001f) display_pct = pct;
        display_sub_pct += (sub_pct - display_sub_pct) * (1.0f - std::exp(-16.0f * dt));
        if (std::fabs(sub_pct - display_sub_pct) < 0.001f) display_sub_pct = sub_pct;

        /* Sample automatic progress velocity every ~160ms when running without explicit rate */
        if (!explicit_rate && !finished && (now_ms - last_sample_ms) >= 160) {
            const float dsec = (float)(now_ms - last_sample_ms) * 0.001f;
            /* Combine main bar progress + sub-bar delta so downloads visibly pulse */
            const float cur_eff = pct + (sub_active ? sub_pct * 0.08f : 0.0f);
            float vel = (cur_eff - last_sample_pct) * 100.0f / std::max(0.05f, dsec);
            if (vel < 0.0f) vel = ewma_rate * 0.6f;
            push_spark(vel);
            last_sample_pct = cur_eff;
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

        const ImGuiViewport *vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(vp->WorkPos);
        ImGui::SetNextWindowSize(vp->WorkSize);
        ImGui::Begin("##progress_canvas", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoBackground);

        ImDrawList *dl = ImGui::GetWindowDrawList();
        ImVec2 cmin, cmax;
        draw_glass_frame(dl, vp->WorkPos, vp->WorkSize, theme, cmin, cmax);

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

        if (!finished && pct > 0.02f && pct < 0.995f && elapsed_s > 0.6) {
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
        dl->AddRectFilled(m0, m1, u32(theme.surface), 11.0f);
        dl->AddRect(m0, m1, u32(theme.border), 11.0f, 0, 1.0f);

        float by = block_top + box_pad_y;
        const float bx0 = m0.x + box_pad_x;
        const float bx1 = m1.x - box_pad_x;

        /* Primary bar header row: Status on left, crisp tabular % (or "LIVE") on right */
        char pct_buf[24];
        if (cfg.indeterminate && !finished) {
            std::snprintf(pct_buf, sizeof(pct_buf), "RUNNING");
        } else {
            std::snprintf(pct_buf, sizeof(pct_buf), "%d%%", (int)std::lroundf(display_pct * 100.0f));
        }
        const float right_sz = (cfg.indeterminate && !finished) ? (font_size * 0.72f) : pct_sz;
        const ImVec2 pct_tsz = font->CalcTextSizeA(right_sz, FLT_MAX, 0.0f, pct_buf);
        const ImVec4 pct_col = had_error ? theme.err : (finished ? theme.ok : theme.heading);
        dl->AddText(font, right_sz,
                    ImVec2(bx1 - pct_tsz.x, by + (pct_sz - right_sz) * 0.55f),
                    u32(pct_col), pct_buf);

        const float st_max_w = std::max(40.0f, (bx1 - pct_tsz.x - 14.0f) - bx0);
        draw_text_ellipsis(dl, font, status_sz,
                           ImVec2(bx0, by + (pct_sz - status_sz) * 0.65f),
                           st_max_w, u32(theme.text), status);
        by += pct_sz + 10.0f;

        /* Liquid-gradient primary bar (or animated sliding comet bar for indeterminate spin) */
        const ImVec4 c_l = had_error ? theme.err : (finished ? theme.ok : theme.accent);
        const ImVec4 c_r = had_error ? lerp_col(theme.err, theme.warn, 0.35f)
                                     : (finished ? theme.accent2 : theme.accent2);
        if (cfg.indeterminate && !finished) {
            const float bw = bx1 - bx0;
            const float r = bar_h * 0.5f;
            dl->AddRectFilled(ImVec2(bx0, by), ImVec2(bx1, by + bar_h), u32(theme.well_bg), r);
            dl->AddRect(ImVec2(bx0, by), ImVec2(bx1, by + bar_h),
                        u32(with_alpha(theme.border, 0.85f)), r, 0, 1.0f);
            const float comet_w = clampf(bw * 0.28f, bar_h * 2.5f, bw * 0.45f);
            const float phase = 0.5f - 0.5f * std::cos(now_sec * 2.6f);
            const float cx0 = bx0 + phase * (bw - comet_w);
            draw_liquid_bar(dl, ImVec2(cx0, by), ImVec2(cx0 + comet_w, by + bar_h),
                            1.0f, theme.accent, theme.accent2, theme, now_sec, false, false);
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
            if (explicit_rate) {
                std::snprintf(m_buf, sizeof(m_buf), "%.1f %s", ewma_rate, rate_unit.c_str());
            } else {
                std::snprintf(m_buf, sizeof(m_buf), "%.1f %%/s", ewma_rate);
            }
            draw_sparkline_panel(dl, font, font_size,
                                 ImVec2(m1.x + gap_x, block_top),
                                 ImVec2(ix1, block_top + main_block_h),
                                 spark_ring, spark_head, spark_count,
                                 explicit_rate ? "THROUGHPUT" : "VELOCITY",
                                 m_buf, theme);
        }

        y = block_top + main_block_h + 14.0f;

        /* --- Footer metrics & layout reserve --- */
        const float footer_h = std::max(font_size * 1.45f, 38.0f);
        const float log_bottom = cmax.y - pad_y - footer_h - 10.0f;

        /* --- Activity Log Card --- */
        if (log_bottom > y + 48.0f) {
            const ImVec2 l0(ix0, y);
            const ImVec2 l1(ix1, log_bottom);
            dl->AddRectFilled(l0, l1, u32(theme.well_bg), 11.0f);
            dl->AddRect(l0, l1, u32(theme.border), 11.0f, 0, 1.0f);

            const float hdr_sz = font_size * 0.66f;
            const float hdr_h = hdr_sz + 14.0f;
            dl->AddText(font, hdr_sz, ImVec2(l0.x + 14.0f, l0.y + 8.0f),
                        u32(theme.text_muted), "ACTIVITY");
            char cnt_buf[32];
            std::snprintf(cnt_buf, sizeof(cnt_buf), "%zu events", logs.size());
            const ImVec2 csz = font->CalcTextSizeA(hdr_sz, FLT_MAX, 0.0f, cnt_buf);
            dl->AddText(font, hdr_sz, ImVec2(l1.x - 14.0f - csz.x, l0.y + 8.0f),
                        u32(with_alpha(theme.text_muted, 0.75f)), cnt_buf);
            dl->AddLine(ImVec2(l0.x + 1.0f, l0.y + hdr_h),
                        ImVec2(l1.x - 1.0f, l0.y + hdr_h),
                        u32(with_alpha(theme.border, 0.65f)), 1.0f);

            ImGui::SetCursorScreenPos(ImVec2(l0.x + 8.0f, l0.y + hdr_h + 4.0f));
            ImGui::BeginChild("##progress_logs",
                              ImVec2((l1.x - l0.x) - 16.0f, (l1.y - l0.y) - hdr_h - 10.0f),
                              0, ImGuiWindowFlags_NoBackground);
            ImDrawList *cdl = ImGui::GetWindowDrawList();
            const float log_sz = font_size * 0.78f;
            const float row_h = log_sz * 1.48f;
            const float row_w = ImGui::GetContentRegionAvail().x;

            for (size_t i = 0; i < logs.size(); ++i) {
                const ParsedLog &pl = logs[i];
                const float fade = clampf((float)(now_ms - pl.added_ms) / 160.0f, 0.0f, 1.0f);
                const ImVec2 rp = ImGui::GetCursorScreenPos();
                const float ir = log_sz * 0.34f;
                const ImVec2 ic(rp.x + ir + 8.0f, rp.y + row_h * 0.50f);
                draw_vec_icon(cdl, ic, ir, pl.icon, with_alpha(pl.col, fade), now_sec);

                const float tx = ic.x + ir + 10.0f;
                const ImVec4 txt_col = (pl.icon == VecIcon::Cross)
                                           ? with_alpha(theme.err, fade)
                                           : with_alpha(theme.text, fade * 0.92f);
                draw_text_ellipsis(cdl, font, log_sz,
                                   ImVec2(tx, rp.y + (row_h - log_sz) * 0.5f),
                                   std::max(40.0f, row_w - (tx - rp.x) - 8.0f),
                                   u32(txt_col), pl.text);
                ImGui::Dummy(ImVec2(row_w, row_h));
            }
            if (scroll_bottom) {
                ImGui::SetScrollHereY(1.0f);
                scroll_bottom = false;
            }
            ImGui::EndChild();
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
            dl->AddText(font, hint_sz, ImVec2(kx, lbl_y), u32(theme.text_muted), "Cancel");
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

        ImGui::End();

        ImGui::Render();
        SDL_SetRenderDrawColorFloat(renderer, theme.bg_bot.x, theme.bg_bot.y, theme.bg_bot.z, 1.0f);
        SDL_RenderClear(renderer);
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
        SDL_RenderPresent(renderer);
    }

    if (feed_fd >= 0) {
        close(feed_fd);
    }
    return cancelled ? kExitCancel : (had_error ? 1 : 0);
}

/* -------------------------------------------------------------------------
 * Interactive Raycast-style Picker mode (`sdlk ask`)
 * ------------------------------------------------------------------------- */

static int run_ask_mode(const AskConfig &cfg, const AskTheme &theme,
                        SDL_Window *window, SDL_Renderer *renderer,
                        ImFont *font, float font_size)
{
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
    /* Apply --selected pre-selections if provided */
    bool any_pre = false;
    for (const std::string &want : cfg.preselected) {
        for (int i = 0; i < nopt; ++i) {
            if (cfg.options[(size_t)i].label == want || cfg.options[(size_t)i].raw == want) {
                selected[(size_t)i] = true;
                if (!any_pre) {
                    focus_global = i;
                    any_pre = true;
                }
                if (!cfg.multi) break;
            }
        }
    }
    if (!cfg.multi && !any_pre && nopt > 0) {
        selected[(size_t)focus_global] = true;
    }

    bool search_open = cfg.start_filter;
    bool swallow_next_slash = false;
    std::string search_query;
    bool ensure_focus_visible = false;

    auto toggle_multi = [&](int g) {
        if (selected[(size_t)g]) {
            selected[(size_t)g] = false;
            return;
        }
        if (cfg.select_limit > 0) {
            int cur = 0;
            for (int i = 0; i < nopt; ++i) {
                if (selected[(size_t)i]) ++cur;
            }
            if (cur >= cfg.select_limit) {
                return;
            }
        }
        selected[(size_t)g] = true;
    };

    /* Smooth spring-eased animation state */
    float anim_tab_x = -1.0f;
    float anim_tab_w = 0.0f;
    float anim_focus_y = -1.0f;
    int prev_preview_idx = -1;
    Uint64 preview_changed_ms = SDL_GetTicks();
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

    while (!done) {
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
        while (SDL_PollEvent(&event)) {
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

                if (key == SDLK_ESCAPE) {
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
                    int nsel = 0;
                    for (int i = 0; i < nopt; ++i) {
                        if (selected[(size_t)i]) ++nsel;
                    }
                    if (nsel == 0 && cfg.multi && focus_vis_pos >= 0 && focus_vis_pos < (int)vis.size()) {
                        toggle_multi(vis[(size_t)focus_vis_pos].global_idx);
                        nsel = 1;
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
                } else if (key == SDLK_HOME || key == SDLK_PAGEUP) {
                    if (!vis.empty()) {
                        focus_vis_pos = 0;
                        set_single_focus(vis[0].global_idx);
                        ensure_focus_visible = true;
                    }
                } else if (key == SDLK_END || key == SDLK_PAGEDOWN) {
                    if (!vis.empty()) {
                        focus_vis_pos = (int)vis.size() - 1;
                        set_single_focus(vis.back().global_idx);
                        ensure_focus_visible = true;
                    }
                } else if (key == SDLK_TAB) {
                    if (use_tabs) {
                        switch_tab(active_tab + ((mod & SDL_KMOD_SHIFT) ? -1 : 1));
                        vis = build_visible(active_tab);
                    } else if (cfg.multi && focus_vis_pos >= 0 && focus_vis_pos < (int)vis.size()) {
                        toggle_multi(vis[(size_t)focus_vis_pos].global_idx);
                    }
                } else if (!search_open && use_tabs &&
                           (key == SDLK_LEFT || key == SDLK_LEFTBRACKET)) {
                    switch_tab(active_tab - 1);
                    vis = build_visible(active_tab);
                } else if (!search_open && use_tabs &&
                           (key == SDLK_RIGHT || key == SDLK_RIGHTBRACKET)) {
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
                } else if (!search_open && cfg.multi && key == SDLK_SPACE) {
                    if (focus_vis_pos >= 0 && focus_vis_pos < (int)vis.size()) {
                        toggle_multi(vis[(size_t)focus_vis_pos].global_idx);
                    }
                } else if (!search_open && key >= SDLK_1 && key <= SDLK_9) {
                    const int k = (int)(key - SDLK_1);
                    if (k < (int)vis.size()) {
                        const int g = vis[(size_t)k].global_idx;
                        focus_vis_pos = k;
                        if (cfg.multi) {
                            focus_global = g;
                            toggle_multi(g);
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

        const ImGuiViewport *vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(vp->WorkPos);
        ImGui::SetNextWindowSize(vp->WorkSize);
        ImGui::Begin("##ask_canvas", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoBackground);

        ImDrawList *dl = ImGui::GetWindowDrawList();
        ImVec2 cmin, cmax;
        draw_glass_frame(dl, vp->WorkPos, vp->WorkSize, theme, cmin, cmax);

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

        /* Right-aligned mode pill (or selected count in multi mode) */
        char mode_buf[40];
        if (cfg.multi) {
            if (nsel > 0) {
                std::snprintf(mode_buf, sizeof(mode_buf), "%d selected", nsel);
            } else {
                std::snprintf(mode_buf, sizeof(mode_buf), "Multi-select");
            }
        } else {
            std::snprintf(mode_buf, sizeof(mode_buf), "%zu items", cfg.tabs[(size_t)active_tab].indices.size());
        }
        const ImVec2 msz = font->CalcTextSizeA(badge_sz, FLT_MAX, 0.0f, mode_buf);
        const float mode_w = msz.x + badge_sz * 1.16f;
        float right_x = ix1 - mode_w;
        draw_pill_badge(dl, font, badge_sz,
                        ImVec2(right_x, y + (title_sz - badge_sz * 1.48f) * 0.5f),
                        mode_buf,
                        (cfg.multi && nsel > 0) ? with_alpha(theme.accent, 0.20f) : theme.surface,
                        (cfg.multi && nsel > 0) ? with_alpha(theme.accent, 0.55f) : theme.border,
                        (cfg.multi && nsel > 0) ? theme.accent : theme.text_muted);

        /* Subtle clickable search trigger pill on header right when search closed */
        if (!search_open && iw > 500.0f) {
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

        /* Vertical accent pill beside title */
        dl->AddRectFilled(ImVec2(ix0, y + title_sz * 0.14f),
                          ImVec2(ix0 + 4.5f, y + title_sz * 0.90f),
                          u32(theme.accent), 2.5f);
        const std::string clean_q = sanitize_display_text(cfg.question);
        draw_text_ellipsis(dl, font, title_sz, ImVec2(ix0 + 13.0f, y),
                           std::max(80.0f, right_x - (ix0 + 13.0f) - 12.0f),
                           u32(theme.text), clean_q);
        y += title_sz + 4.0f;

        if (!cfg.subtitle.empty()) {
            const float sub_sz = font_size * 0.78f;
            draw_text_ellipsis(dl, font, sub_sz, ImVec2(ix0 + 13.0f, y),
                               iw - 13.0f, u32(theme.text_muted),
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
                    for (int g : cfg.tabs[(size_t)active_tab].indices) selected[(size_t)g] = true;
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
            dl->AddRectFilled(sp0, sp1, u32(theme.well_bg), sh * 0.5f);
            dl->AddRect(sp0, sp1, u32(theme.accent), sh * 0.5f, 0, 1.5f);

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
            /* Blinking smooth caret */
            const ImVec2 qsz = font->CalcTextSizeA(s_sz, FLT_MAX, 0.0f, search_query.c_str());
            const float blink = 0.5f + 0.5f * std::sin(now_sec * 6.5f);
            dl->AddLine(ImVec2(qx + qsz.x + 2.0f, sp0.y + sh * 0.24f),
                        ImVec2(qx + qsz.x + 2.0f, sp0.y + sh * 0.76f),
                        u32(with_alpha(theme.accent, 0.35f + 0.65f * blink)), 2.0f);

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
        dl->AddRectFilled(list_p0, list_p1, u32(theme.well_bg), 12.0f);
        dl->AddRect(list_p0, list_p1, u32(theme.border), 12.0f, 0, 1.0f);

        ImGui::SetCursorScreenPos(ImVec2(list_p0.x + 8.0f, list_p0.y + 8.0f));
        ImGui::BeginChild("##ask_options", ImVec2(list_w - 16.0f, body_h - 16.0f),
                          0, ImGuiWindowFlags_NoBackground);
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
                    }
                }
            }

            for (size_t k = 0; k < vis.size(); ++k) {
                const int g = vis[k].global_idx;
                const AskOption &opt = cfg.options[(size_t)g];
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
                        toggle_multi(g);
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
                    ImGui::SetScrollHereY(0.45f);
                    ensure_focus_visible = false;
                }

                /* Card surface */
                if (!is_foc) {
                    ImVec4 card_c = hovered ? theme.surface_hover
                                            : (is_sel ? with_alpha(theme.surface_active, 0.72f)
                                                      : with_alpha(theme.surface, 0.55f));
                    ldl->AddRectFilled(rp, rp1, u32(card_c), 10.0f);
                    if (hovered || is_sel) {
                        ldl->AddRect(rp, rp1,
                                     u32(is_sel ? with_alpha(theme.accent, 0.42f) : theme.border),
                                     10.0f, 0, 1.0f);
                    }
                }
            }

            /* Spring-gliding active focus card drawn smoothly at anim_focus_y */
            if (target_fy >= 0.0f) {
                const ImVec2 fp0(list_origin.x, anim_focus_y);
                const ImVec2 fp1(list_origin.x + inner_w, anim_focus_y + target_fh);
                ldl->AddRectFilled(fp0, fp1, u32(theme.surface_active), 10.0f);
                /* Subtle luminous gradient wash across focused card */
                ldl->AddRectFilledMultiColor(
                    ImVec2(fp0.x + 4.0f, fp0.y + 1.0f),
                    ImVec2(fp1.x - 4.0f, fp1.y - 1.0f),
                    u32(with_alpha(theme.accent, theme.is_light ? 0.12f : 0.14f)),
                    u32(with_alpha(theme.accent2, 0.02f)),
                    u32(with_alpha(theme.accent2, 0.02f)),
                    u32(with_alpha(theme.accent, 0.04f)));
                ldl->AddRect(fp0, fp1, u32(with_alpha(theme.accent, 0.70f)), 10.0f, 0, 1.3f);
                /* Left vertical accent bar */
                ldl->AddRectFilled(ImVec2(fp0.x + 3.0f, fp0.y + target_fh * 0.20f),
                                   ImVec2(fp0.x + 7.0f, fp0.y + target_fh * 0.80f),
                                   u32(theme.accent), 2.5f);
            }

            /* Foreground: indicators, text, subtitles, and keycap badges */
            for (size_t k = 0; k < vis.size(); ++k) {
                const int g = vis[k].global_idx;
                const AskOption &opt = cfg.options[(size_t)g];
                const bool is_sel = selected[(size_t)g];
                const bool is_foc = (g == focus_global);
                const float h = row_h[k];
                const ImVec2 rp(list_origin.x, row_y[k]);

                /* Vector Radio / Checkbox indicator */
                const float ind_r = clampf(font_size * 0.31f, 8.0f, 12.0f);
                const ImVec2 ind_c(rp.x + 22.0f + ind_r, rp.y + h * 0.50f);

                if (cfg.multi) {
                    const ImVec2 b0(ind_c.x - ind_r, ind_c.y - ind_r);
                    const ImVec2 b1(ind_c.x + ind_r, ind_c.y + ind_r);
                    if (is_sel) {
                        ldl->AddRectFilled(b0, b1, u32(theme.accent), 5.0f);
                        ImVec2 ck[3] = {
                            ImVec2(ind_c.x - ind_r * 0.48f, ind_c.y + ind_r * 0.04f),
                            ImVec2(ind_c.x - ind_r * 0.10f, ind_c.y + ind_r * 0.42f),
                            ImVec2(ind_c.x + ind_r * 0.52f, ind_c.y - ind_r * 0.36f)
                        };
                        ldl->AddPolyline(ck, 3, u32(theme.accent_text), ImDrawFlags_None, 2.3f);
                    } else {
                        ldl->AddRectFilled(b0, b1, u32(theme.well_bg), 5.0f);
                        ldl->AddRect(b0, b1, u32(is_foc ? theme.accent : theme.border), 5.0f, 0, 1.5f);
                    }
                } else {
                    if (is_sel) {
                        ldl->AddCircleFilled(ind_c, ind_r * 1.18f, u32(with_alpha(theme.accent, 0.22f)), 24);
                        ldl->AddCircle(ind_c, ind_r, u32(theme.accent), 24, 2.0f);
                        ldl->AddCircleFilled(ind_c, ind_r * 0.52f, u32(theme.accent), 20);
                    } else {
                        ldl->AddCircle(ind_c, ind_r, u32(theme.border), 24, 1.6f);
                    }
                }

                /* Right-aligned keycap badge (1..9) */
                float right_limit = rp.x + inner_w - 14.0f;
                if (k < 9 && !search_open) {
                    char kbuf[4];
                    std::snprintf(kbuf, sizeof(kbuf), "%zu", k + 1);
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
        ImGui::EndChild();

        /* --- Live Retina Image Preview Pane (Tier 3!) --- */
        if (show_preview) {
            const ImVec2 pv0(list_p1.x + split_gap, y);
            const ImVec2 pv1(ix1, y + body_h);
            dl->AddRectFilled(pv0, pv1, u32(theme.well_bg), 12.0f);
            dl->AddRect(pv0, pv1, u32(theme.border), 12.0f, 0, 1.0f);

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

            /* Subtle recessed stage for artwork */
            dl->AddRectFilled(img_box0, img_box1,
                              u32(theme.is_light ? theme.surface : rgb_hex(0x0B0E18)), 10.0f);

            if (ptex && ptex->tex && bw > 20.0f && bh > 20.0f) {
                const float scale = std::min(bw / (float)ptex->w, bh / (float)ptex->h);
                const float dw = (float)ptex->w * scale;
                const float dh = (float)ptex->h * scale;
                const ImVec2 ip0(img_box0.x + (bw - dw) * 0.5f, img_box0.y + (bh - dh) * 0.5f);
                const ImVec2 ip1(ip0.x + dw, ip0.y + dh);
                const ImU32 tint = IM_COL32(255, 255, 255, (int)(fade * 255.0f));
                dl->AddImageRounded(ImTextureRef((ImTextureID)(intptr_t)ptex->tex),
                                    ip0, ip1, ImVec2(0, 0), ImVec2(1, 1), tint, 8.0f);
                dl->AddRect(ip0, ip1, u32(with_alpha(theme.accent, 0.30f * fade)), 8.0f, 0, 1.0f);
            } else if (bw > 20.0f && bh > 20.0f) {
                /* Minimalist vector fallback card when this item has no preview PNG */
                const ImVec2 ic((img_box0.x + img_box1.x) * 0.5f,
                                (img_box0.y + img_box1.y) * 0.5f - font_size * 0.25f);
                const float ir = clampf(std::min(bw, bh) * 0.16f, 20.0f, 38.0f);
                dl->AddCircleFilled(ic, ir * 1.45f, u32(with_alpha(theme.accent, 0.08f * fade)), 32);
                draw_vec_icon(dl, ic, ir, VecIcon::Gamepad,
                              with_alpha(theme.accent, 0.72f * fade), now_sec);
                const char *ph = "No preview artwork";
                const float ph_sz = font_size * 0.66f;
                const ImVec2 phs = font->CalcTextSizeA(ph_sz, FLT_MAX, 0.0f, ph);
                dl->AddText(font, ph_sz,
                            ImVec2(ic.x - phs.x * 0.5f, ic.y + ir * 1.65f),
                            u32(with_alpha(theme.text_muted, 0.70f * fade)), ph);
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

        /* Cancel secondary pill button */
        const ImVec2 cn0(ok0.x - 10.0f - cancel_w, btn_y);
        const ImVec2 cn1(ok0.x - 10.0f, btn_y + btn_h);
        ImGui::SetCursorScreenPos(cn0);
        if (ImGui::InvisibleButton("##cancel_btn", ImVec2(cancel_w, btn_h))) {
            cancelled = true;
            done = true;
        }
        const bool cn_hov = ImGui::IsItemHovered();
        dl->AddRectFilled(cn0, cn1, u32(cn_hov ? theme.surface_hover : theme.surface), btn_h * 0.5f);
        dl->AddRect(cn0, cn1, u32(cn_hov ? theme.accent : theme.border), btn_h * 0.5f, 0, 1.0f);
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

        legend_item("Up/Dn", "Move");
        if (cfg.multi) {
            legend_item("Space", "Toggle");
        }
        if (use_tabs) {
            legend_item("Tab", "Tabs");
        }
        legend_item("/", "Filter");
        legend_item("Enter", "Confirm");
        legend_item("Esc", search_open ? "Clear" : "Cancel");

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
    return exit_code_for_selection(cfg, selected);
}

/* -------------------------------------------------------------------------
 * Glassmorphic Confirm Modal (`sdlk confirm` / `sdlk gum confirm`)
 * Exit: 0 = affirmative, 1 = negative, 255 = Esc/cancel
 * ------------------------------------------------------------------------- */

static int run_confirm_mode(const AskConfig &cfg, const AskTheme &theme,
                            SDL_Window *window, SDL_Renderer *renderer,
                            ImFont *font, float font_size)
{
    (void)window;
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
                if (k == SDLK_ESCAPE) {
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

        const ImGuiViewport *vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(vp->WorkPos);
        ImGui::SetNextWindowSize(vp->WorkSize);
        ImGui::Begin("##confirm_canvas", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoBackground);

        ImDrawList *dl = ImGui::GetWindowDrawList();
        ImVec2 cmin, cmax;
        draw_glass_frame(dl, vp->WorkPos, vp->WorkSize, theme, cmin, cmax);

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

        /* Sliding outer glow halo under focused button */
        const float halo_x = y0.x + anim_pos * (bw + gap);
        const ImVec4 halo_col = lerp_col(theme.accent, theme.err, anim_pos * 0.65f);
        dl->AddRectFilled(ImVec2(halo_x - 3.0f, y - 3.0f),
                          ImVec2(halo_x + bw + 3.0f, y + btn_h + 3.0f),
                          u32(with_alpha(halo_col, 0.25f)), btn_h * 0.5f + 3.0f);

        /* Affirmative button */
        ImGui::SetCursorScreenPos(y0);
        if (ImGui::InvisibleButton("##confirm_yes", ImVec2(bw, btn_h))) {
            result = 0;
            done = true;
        }
        const bool y_hov = ImGui::IsItemHovered();
        if (y_hov) focus_yes = true;
        if (focus_yes) {
            draw_liquid_bar(dl, y0, y1, 1.0f, theme.accent, theme.accent2, theme, now_sec, false, false);
        } else {
            dl->AddRectFilled(y0, y1, u32(y_hov ? theme.surface_hover : theme.surface), btn_h * 0.5f);
            dl->AddRect(y0, y1, u32(theme.border), btn_h * 0.5f, 0, 1.2f);
        }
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
        dl->AddRectFilled(n0, n1,
                          u32(!focus_yes ? theme.surface_active : (n_hov ? theme.surface_hover : theme.surface)),
                          btn_h * 0.5f);
        dl->AddRect(n0, n1,
                    u32(!focus_yes ? with_alpha(theme.err, 0.85f) : theme.border),
                    btn_h * 0.5f, 0, !focus_yes ? 1.8f : 1.2f);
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

static int run_input_mode(const AskConfig &cfg, const AskTheme &theme,
                          SDL_Window *window, SDL_Renderer *renderer,
                          ImFont *font, float font_size)
{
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

                if (k == SDLK_ESCAPE) {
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

        const ImGuiViewport *vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(vp->WorkPos);
        ImGui::SetNextWindowSize(vp->WorkSize);
        ImGui::Begin("##input_canvas", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoBackground);

        ImDrawList *dl = ImGui::GetWindowDrawList();
        ImVec2 cmin, cmax;
        draw_glass_frame(dl, vp->WorkPos, vp->WorkSize, theme, cmin, cmax);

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

        /* Header with accent pill + character count pill */
        dl->AddRectFilled(ImVec2(ix0, y + title_sz * 0.14f),
                          ImVec2(ix0 + 4.5f, y + title_sz * 0.90f),
                          u32(theme.accent), 2.5f);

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

        draw_text_ellipsis(dl, font, title_sz, ImVec2(ix0 + 13.0f, y),
                           std::max(80.0f, iw - bw - 24.0f), u32(theme.text), q);
        y += title_sz + 6.0f;

        if (!sub.empty()) {
            draw_text_ellipsis(dl, font, sub_sz, ImVec2(ix0 + 13.0f, y),
                               iw - 13.0f, u32(theme.text_muted), sub);
            y += sub_sz + 8.0f;
        }
        y += 18.0f;

        /* Luminous glass input well */
        const ImVec2 ip0(ix0, y);
        const ImVec2 ip1(ix1, y + inp_h);
        const float ir = 12.0f;
        dl->AddRectFilled(ImVec2(ip0.x - 2.0f, ip0.y - 2.0f),
                          ImVec2(ip1.x + 2.0f, ip1.y + 2.0f),
                          u32(with_alpha(theme.accent, 0.16f)), ir + 2.0f);
        dl->AddRectFilled(ip0, ip1, u32(theme.well_bg), ir);
        dl->AddRect(ip0, ip1, u32(theme.accent), ir, 0, 1.6f);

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
        dl->AddRectFilled(cn0, cn1, u32(cn_hov ? theme.surface_hover : theme.surface), btn_h * 0.5f);
        dl->AddRect(cn0, cn1, u32(cn_hov ? theme.accent : theme.border), btn_h * 0.5f, 0, 1.0f);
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

static int run_slider_mode(const AskConfig &cfg, const AskTheme &theme,
                           SDL_Window *window, SDL_Renderer *renderer,
                           ImFont *font, float font_size)
{
    (void)window;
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
                const bool shift = (event.key.mod & SDL_KMOD_SHIFT) != 0;
                const double delta = vstep * (shift ? 10.0 : 1.0);
                if (k == SDLK_ESCAPE) {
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

        const ImGuiViewport *vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(vp->WorkPos);
        ImGui::SetNextWindowSize(vp->WorkSize);
        ImGui::Begin("##slider_canvas", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoBackground);

        ImDrawList *dl = ImGui::GetWindowDrawList();
        ImVec2 cmin, cmax;
        draw_glass_frame(dl, vp->WorkPos, vp->WorkSize, theme, cmin, cmax);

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

        dl->AddRectFilled(ImVec2(ix0, y + title_sz * 0.14f),
                          ImVec2(ix0 + 4.5f, y + title_sz * 0.90f),
                          u32(theme.accent), 2.5f);
        draw_text_ellipsis(dl, font, title_sz, ImVec2(ix0 + 13.0f, y),
                           std::max(80.0f, iw - vsz.x - 28.0f), u32(theme.text), q);
        y += title_sz + 6.0f;

        if (!sub.empty()) {
            draw_text_ellipsis(dl, font, sub_sz, ImVec2(ix0 + 13.0f, y),
                               std::max(80.0f, iw - vsz.x - 28.0f), u32(theme.text_muted), sub);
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

        /* Glowing tactile circular thumb */
        const float thumb_r = track_h * 0.85f;
        const float thumb_x = tr0.x + disp_frac * iw;
        const float thumb_y = (tr0.y + tr1.y) * 0.5f;
        dl->AddCircleFilled(ImVec2(thumb_x, thumb_y), thumb_r * 1.55f,
                            u32(with_alpha(theme.accent2, dragging ? 0.34f : 0.20f)), 32);
        dl->AddCircleFilled(ImVec2(thumb_x, thumb_y), thumb_r,
                            u32(theme.is_light ? rgb_hex(0xFFFFFF) : rgb_hex(0xF5F8FF)), 32);
        dl->AddCircle(ImVec2(thumb_x, thumb_y), thumb_r, u32(theme.accent), 32, 2.4f);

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
        dl->AddRectFilled(cn0, cn1, u32(cn_hov ? theme.surface_hover : theme.surface), btn_h * 0.5f);
        dl->AddRect(cn0, cn1, u32(cn_hov ? theme.accent : theme.border), btn_h * 0.5f, 0, 1.0f);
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

} /* namespace */

int main(int argc, char **argv)
{
    AskConfig cfg;
    if (!parse_args(argc, argv, &cfg)) {
        usage(argv[0]);
        return 2;
    }

    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "kitty");
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 2;
    }

    SDL_Window *window = SDL_CreateWindow("sdl-kitty-ask", 0, 0, 0);
    if (!window) {
        std::fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError());
        SDL_Quit();
        return 2;
    }

    SDL_Renderer *renderer = SDL_CreateRenderer(window, nullptr);
    if (!renderer) {
        std::fprintf(stderr, "SDL_CreateRenderer: %s\n", SDL_GetError());
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 2;
    }
    SDL_SetRenderVSync(renderer, 1);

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
    fcfg.OversampleH = 3;
    fcfg.OversampleV = 2;
    fcfg.PixelSnapH = true;
    ImFont *font = nullptr;
    const char *custom_font = std::getenv("SDL_KITTY_ASK_FONT");
    if (custom_font && custom_font[0]) {
        font = io.Fonts->AddFontFromFileTTF(custom_font, font_size, &fcfg);
    }
    if (!font) {
        font = io.Fonts->AddFontFromMemoryCompressedTTF(
            GeistRegular_compressed_data, (int)GeistRegular_compressed_size,
            font_size, &fcfg);
    }
    if (!font) {
        font = io.Fonts->AddFontDefaultVector(&fcfg);
    }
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
    case CardMode::Ask:
    default:
        rc = run_ask_mode(cfg, theme, window, renderer, font, font_size);
        break;
    }

    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return rc;
}
