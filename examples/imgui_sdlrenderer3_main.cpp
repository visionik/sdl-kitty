// Dear ImGui: standalone example application for SDL3 + SDL_Renderer
// Enhanced for sdl-kitty with embedded Geist typography, 5 color themes
// (tokyo, catppuccin, nord, amber, light), 6 UI styles (mica, aqua, platinum,
// cube, minimal, neon), CLI flags (--theme, --style), and live Ctrl+T / Ctrl+Y
// theme & style cycling.

#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_sdlrenderer3.h"
#include "geist_regular_compressed.h"
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#ifndef _WIN32
#include <unistd.h>
#endif

namespace {

static inline ImVec4 rgb_hex(unsigned int hex, float alpha = 1.0f)
{
    return ImVec4(
        ((hex >> 16) & 0xFF) / 255.0f,
        ((hex >> 8)  & 0xFF) / 255.0f,
        (hex         & 0xFF) / 255.0f,
        alpha);
}

struct DemoTheme {
    bool is_light = false;
    ImVec4 bg_clear, card_bg, card_border, surface, surface_hover, surface_active;
    ImVec4 well_bg, border, text, text_muted, heading;
    ImVec4 accent, accent2, accent_hover, accent_active, accent_text;
};

static const int kNumThemes = 6;
static const char *const kThemeNames[kNumThemes]  = { "tokyo", "catppuccin", "nord", "amber", "light", "omarchy" };
static const char *const kThemeLabels[kNumThemes] = { "Tokyo Night", "Catppuccin Mocha", "Nord", "Amber", "Light", "Omarchy" };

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

static int resolve_theme_index(const std::string &name)
{
    if (name == "catppuccin" || name == "mocha") return 1;
    if (name == "nord") return 2;
    if (name == "amber") return 3;
    if (name == "light") return 4;
    if (name == "omarchy" || name == "hypr" || name == "hyprland") return 5;
    return 0; // tokyo
}

static int resolve_style_index(const std::string &name)
{
    if (name == "aqua" || name == "glass" || name == "frosted") return 1;
    if (name == "platinum" || name == "classic" || name == "retro") return 2;
    if (name == "cube" || name == "workstation") return 3;
    if (name == "minimal" || name == "swiss" || name == "clean") return 4;
    if (name == "neon" || name == "cyber" || name == "hud") return 5;
    if (name == "beos" || name == "haiku" || name == "r5") return 6;
    if (name == "teenage" || name == "braun" || name == "op1" || name == "rams") return 7;
    if (name == "brutal" || name == "neobrutal" || name == "pop") return 8;
    if (name == "lcars" || name == "trek" || name == "starfleet") return 9;
    if (name == "sgi" || name == "irix" || name == "4dwm" || name == "indigo") return 10;
    if (name == "eink" || name == "playdate" || name == "1bit" || name == "dither") return 11;
    if (name == "motif" || name == "cde" || name == "solaris") return 12;
    if (name == "blueprint" || name == "cad" || name == "drafting") return 13;
    if (name == "scope" || name == "crt" || name == "tektronix" || name == "phosphor") return 14;
    if (name == "amiga" || name == "workbench" || name == "wb") return 15;
    if (name == "win95" || name == "chicago" || name == "95") return 16;
    if (name == "tufte" || name == "editorial" || name == "academic" || name == "print") return 17;
    if (name == "gem" || name == "atari" || name == "atarist" || name == "tos") return 18;
    if (name == "omarchy" || name == "hypr" || name == "hyprland" || name == "dhh" || name == "arch") return 19;
    return 0; // mica
}

static DemoTheme build_theme(int idx)
{
    DemoTheme t;
    if (idx == 1) { // catppuccin
        t.bg_clear       = rgb_hex(0x11111B);
        t.card_bg        = rgb_hex(0x1E1E2E, 0.96f);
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
    } else if (idx == 2) { // nord
        t.bg_clear       = rgb_hex(0x1E232E);
        t.card_bg        = rgb_hex(0x2E3440, 0.96f);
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
    } else if (idx == 3) { // amber
        t.bg_clear       = rgb_hex(0x110E0B);
        t.card_bg        = rgb_hex(0x201A15, 0.96f);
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
    } else if (idx == 4) { // light
        t.is_light       = true;
        t.bg_clear       = rgb_hex(0xE8EEF7);
        t.card_bg        = rgb_hex(0xFFFFFF, 0.97f);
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
    } else if (idx == 5) { // omarchy — Tokyo Night obsidian-plum + crimson-rose #F7768E & purple #BB9AF7
        t.bg_clear       = rgb_hex(0x160E24);
        t.card_bg        = rgb_hex(0x1A1B26, 0.98f);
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
    } else { // tokyo (default)
        t.bg_clear       = rgb_hex(0x0C0F1B);
        t.card_bg        = rgb_hex(0x171C2F, 0.96f);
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
    }
    return t;
}

static void apply_sdl_kitty_theme(int theme_idx, int style_idx, float scale, ImVec4 &clear_color)
{
    const DemoTheme t = build_theme(theme_idx);
    ImGuiStyle s;
    if (t.is_light) ImGui::StyleColorsLight(&s);
    else            ImGui::StyleColorsDark(&s);

    ImVec4 *c = s.Colors;
    c[ImGuiCol_Text]                 = t.text;
    c[ImGuiCol_TextDisabled]         = t.text_muted;
    c[ImGuiCol_WindowBg]             = t.card_bg;
    c[ImGuiCol_ChildBg]              = t.well_bg;
    c[ImGuiCol_PopupBg]              = t.card_bg;
    c[ImGuiCol_Border]               = t.card_border;
    c[ImGuiCol_BorderShadow]         = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_FrameBg]              = t.well_bg;
    c[ImGuiCol_FrameBgHovered]       = t.surface_hover;
    c[ImGuiCol_FrameBgActive]        = t.surface_active;
    c[ImGuiCol_TitleBg]              = t.surface;
    c[ImGuiCol_TitleBgActive]        = t.surface_active;
    c[ImGuiCol_TitleBgCollapsed]     = t.well_bg;
    c[ImGuiCol_MenuBarBg]            = t.well_bg;
    c[ImGuiCol_ScrollbarBg]          = t.well_bg;
    c[ImGuiCol_ScrollbarGrab]        = t.surface_hover;
    c[ImGuiCol_ScrollbarGrabHovered] = t.accent;
    c[ImGuiCol_ScrollbarGrabActive]  = t.accent_active;
    c[ImGuiCol_CheckMark]            = t.accent2;
    c[ImGuiCol_SliderGrab]           = t.accent;
    c[ImGuiCol_SliderGrabActive]     = t.accent_hover;
    c[ImGuiCol_Button]               = t.surface;
    c[ImGuiCol_ButtonHovered]        = t.surface_hover;
    c[ImGuiCol_ButtonActive]         = t.accent_active;
    c[ImGuiCol_Header]               = ImVec4(t.accent.x, t.accent.y, t.accent.z, 0.24f);
    c[ImGuiCol_HeaderHovered]        = ImVec4(t.accent.x, t.accent.y, t.accent.z, 0.38f);
    c[ImGuiCol_HeaderActive]         = ImVec4(t.accent.x, t.accent.y, t.accent.z, 0.52f);
    c[ImGuiCol_Separator]            = t.border;
    c[ImGuiCol_SeparatorHovered]     = t.accent;
    c[ImGuiCol_SeparatorActive]      = t.accent_hover;
    c[ImGuiCol_ResizeGrip]           = ImVec4(t.accent.x, t.accent.y, t.accent.z, 0.25f);
    c[ImGuiCol_ResizeGripHovered]    = t.accent;
    c[ImGuiCol_ResizeGripActive]     = t.accent_hover;
    c[ImGuiCol_Tab]                  = t.surface;
    c[ImGuiCol_TabHovered]           = t.surface_hover;
    c[ImGuiCol_TabSelected]          = ImVec4(t.accent.x, t.accent.y, t.accent.z, 0.35f);
    c[ImGuiCol_PlotLines]            = t.accent2;
    c[ImGuiCol_PlotLinesHovered]     = t.accent_hover;
    c[ImGuiCol_PlotHistogram]        = t.accent;
    c[ImGuiCol_PlotHistogramHovered] = t.accent_hover;
    c[ImGuiCol_TableHeaderBg]        = t.surface;
    c[ImGuiCol_TableBorderStrong]    = t.card_border;
    c[ImGuiCol_TableBorderLight]     = t.border;
    c[ImGuiCol_TableRowBgAlt]        = ImVec4(t.surface.x, t.surface.y, t.surface.z, 0.35f);
    c[ImGuiCol_TextSelectedBg]       = ImVec4(t.accent.x, t.accent.y, t.accent.z, 0.35f);

    s.WindowPadding    = ImVec2(12.0f, 10.0f);
    s.FramePadding     = ImVec2(9.0f, 5.0f);
    s.ItemSpacing      = ImVec2(9.0f, 6.0f);
    s.ScrollbarSize    = 12.0f;

    switch (style_idx) {
    case 1: // aqua — translucent liquid glass + pill rounding
        s.WindowRounding = 12.0f;
        s.ChildRounding  = 8.0f;
        s.FrameRounding  = 8.0f;
        s.PopupRounding  = 10.0f;
        s.GrabRounding   = 8.0f;
        s.TabRounding    = 8.0f;
        s.WindowBorderSize = 1.25f;
        s.FrameBorderSize  = 1.0f;
        c[ImGuiCol_WindowBg].w = 0.90f;
        c[ImGuiCol_TitleBgActive] = ImVec4(t.accent.x * 0.32f + t.card_bg.x * 0.68f,
                                           t.accent.y * 0.32f + t.card_bg.y * 0.68f,
                                           t.accent.z * 0.32f + t.card_bg.z * 0.68f, 0.95f);
        break;
    case 2: // platinum — crisp 90s retro 0px bevels + light silver feel
        s.WindowRounding = 0.0f;
        s.ChildRounding  = 0.0f;
        s.FrameRounding  = 0.0f;
        s.PopupRounding  = 0.0f;
        s.GrabRounding   = 0.0f;
        s.TabRounding    = 0.0f;
        s.WindowBorderSize = 2.0f;
        s.FrameBorderSize  = 1.5f;
        break;
    case 3: // cube — jet-black titlebar workstation, sharp 0px edges
        s.WindowRounding = 0.0f;
        s.ChildRounding  = 0.0f;
        s.FrameRounding  = 0.0f;
        s.PopupRounding  = 0.0f;
        s.GrabRounding   = 0.0f;
        s.TabRounding    = 0.0f;
        s.WindowBorderSize = 1.5f;
        s.FrameBorderSize  = 1.0f;
        c[ImGuiCol_TitleBg]       = rgb_hex(0x090A0D);
        c[ImGuiCol_TitleBgActive] = rgb_hex(0x050608);
        break;
    case 4: // minimal — Swiss editorial, low chrome
        s.WindowRounding = 3.0f;
        s.ChildRounding  = 2.0f;
        s.FrameRounding  = 3.0f;
        s.PopupRounding  = 3.0f;
        s.GrabRounding   = 3.0f;
        s.TabRounding    = 2.0f;
        s.WindowBorderSize = 1.0f;
        s.FrameBorderSize  = 0.0f;
        break;
    case 5: // neon — crisp HUD borders + glowing accent trim
        s.WindowRounding = 0.0f;
        s.ChildRounding  = 0.0f;
        s.FrameRounding  = 0.0f;
        s.PopupRounding  = 0.0f;
        s.GrabRounding   = 0.0f;
        s.TabRounding    = 0.0f;
        s.WindowBorderSize = 1.75f;
        s.FrameBorderSize  = 1.25f;
        c[ImGuiCol_Border]        = t.accent2;
        c[ImGuiCol_TitleBgActive] = ImVec4(t.accent2.x * 0.28f, t.accent2.y * 0.28f, t.accent2.z * 0.28f, 0.96f);
        break;
    case 6: // beos — golden yellow folder-tab titlebar + crisp 0px bevels
        s.WindowRounding = 0.0f; s.ChildRounding = 0.0f; s.FrameRounding = 0.0f;
        s.PopupRounding  = 0.0f; s.GrabRounding  = 0.0f; s.TabRounding   = 0.0f;
        s.WindowBorderSize = 1.5f; s.FrameBorderSize = 1.25f;
        c[ImGuiCol_TitleBg]       = rgb_hex(0xD9AE20);
        c[ImGuiCol_TitleBgActive] = rgb_hex(0xFFCC00);
        c[ImGuiCol_Border]        = rgb_hex(0x202226);
        clear_color = t.is_light ? rgb_hex(0x336699) : rgb_hex(0x132234);
        break;
    case 7: // teenage — Dieter Rams / OP-1 anodized chassis + orange hardware accents
        s.WindowRounding = 6.0f; s.ChildRounding = 4.0f; s.FrameRounding = 4.0f;
        s.PopupRounding  = 6.0f; s.GrabRounding  = 4.0f; s.TabRounding   = 4.0f;
        s.WindowBorderSize = 1.25f; s.FrameBorderSize = 1.0f;
        c[ImGuiCol_CheckMark]       = rgb_hex(0xFF5500);
        c[ImGuiCol_SliderGrab]      = rgb_hex(0xFF5500);
        c[ImGuiCol_SliderGrabActive]= rgb_hex(0xFF7733);
        c[ImGuiCol_TabSelected]     = ImVec4(1.0f, 0.33f, 0.0f, 0.45f);
        clear_color = t.is_light ? rgb_hex(0xD3D1CB) : rgb_hex(0x111215);
        break;
    case 8: // brutal — Neo-Brutalist pop: thick 2.5px ink borders + bold accent header
        s.WindowRounding = 0.0f; s.ChildRounding = 0.0f; s.FrameRounding = 0.0f;
        s.PopupRounding  = 0.0f; s.GrabRounding  = 0.0f; s.TabRounding   = 0.0f;
        s.WindowBorderSize = 2.5f; s.FrameBorderSize = 2.0f;
        c[ImGuiCol_Border]        = rgb_hex(0x000000);
        c[ImGuiCol_TitleBgActive] = t.accent;
        clear_color = t.is_light ? rgb_hex(0xF3EFE0) : rgb_hex(0x262C3F);
        break;
    case 9: // lcars — Star Trek LCARS: pill frames + warm amber/lavender rails
        s.WindowRounding = 16.0f; s.ChildRounding = 10.0f; s.FrameRounding = 12.0f;
        s.PopupRounding  = 12.0f; s.GrabRounding  = 12.0f; s.TabRounding   = 10.0f;
        s.WindowBorderSize = 2.0f; s.FrameBorderSize = 1.0f;
        c[ImGuiCol_TitleBg]       = rgb_hex(0xCC99CC);
        c[ImGuiCol_TitleBgActive] = rgb_hex(0xFF9900);
        c[ImGuiCol_Border]        = rgb_hex(0xFF9900);
        c[ImGuiCol_CheckMark]     = rgb_hex(0xFF9900);
        c[ImGuiCol_SliderGrab]    = rgb_hex(0xFF9900);
        clear_color = t.is_light ? rgb_hex(0xF5F2EA) : rgb_hex(0x000000);
        break;
    case 10: // sgi — IRIX 4Dwm Indigo Magic workstation
        s.WindowRounding = 0.0f; s.ChildRounding = 0.0f; s.FrameRounding = 0.0f;
        s.PopupRounding  = 0.0f; s.GrabRounding  = 0.0f; s.TabRounding   = 0.0f;
        s.WindowBorderSize = 2.5f; s.FrameBorderSize = 1.5f;
        c[ImGuiCol_TitleBgActive] = t.is_light ? rgb_hex(0x6D8BA0) : rgb_hex(0x2F4B60);
        clear_color = t.is_light ? rgb_hex(0x4E727D) : rgb_hex(0x10222A);
        break;
    case 11: // eink — 1-bit crisp ink System 1 / Playdate
        s.WindowRounding = 0.0f; s.ChildRounding = 0.0f; s.FrameRounding = 0.0f;
        s.PopupRounding  = 0.0f; s.GrabRounding  = 0.0f; s.TabRounding   = 0.0f;
        s.WindowBorderSize = 2.0f; s.FrameBorderSize = 1.75f;
        c[ImGuiCol_Border]        = t.is_light ? rgb_hex(0x0E0E0E) : rgb_hex(0xECF0F6);
        clear_color = t.is_light ? rgb_hex(0xF3F0E6) : rgb_hex(0x0D0F14);
        break;
    case 12: // motif — Solaris CDE / OSF Motif chunky 3D borders
        s.WindowRounding = 0.0f; s.ChildRounding = 0.0f; s.FrameRounding = 0.0f;
        s.PopupRounding  = 0.0f; s.GrabRounding  = 0.0f; s.TabRounding   = 0.0f;
        s.WindowBorderSize = 2.5f; s.FrameBorderSize = 1.75f;
        c[ImGuiCol_TitleBgActive] = t.is_light ? rgb_hex(0x8899AA) : rgb_hex(0x364454);
        clear_color = t.is_light ? rgb_hex(0x557582) : rgb_hex(0x17212B);
        break;
    case 13: // blueprint — architectural CAD drafting sheet
        s.WindowRounding = 0.0f; s.ChildRounding = 0.0f; s.FrameRounding = 0.0f;
        s.PopupRounding  = 0.0f; s.GrabRounding  = 0.0f; s.TabRounding   = 0.0f;
        s.WindowBorderSize = 1.5f; s.FrameBorderSize = 1.0f;
        c[ImGuiCol_WindowBg]      = t.is_light ? rgb_hex(0xFAF7EE, 0.96f) : rgb_hex(0x0C2D57, 0.96f);
        c[ImGuiCol_Border]        = t.is_light ? rgb_hex(0x1D4E89) : rgb_hex(0x90CDF4);
        clear_color = t.is_light ? rgb_hex(0xF4F0E4) : rgb_hex(0x092446);
        break;
    case 14: // scope — Tektronix phosphor CRT oscilloscope
        s.WindowRounding = 10.0f; s.ChildRounding = 4.0f; s.FrameRounding = 0.0f;
        s.PopupRounding  = 6.0f;  s.GrabRounding  = 0.0f; s.TabRounding   = 0.0f;
        s.WindowBorderSize = 1.75f; s.FrameBorderSize = 1.25f;
        c[ImGuiCol_WindowBg]      = t.is_light ? rgb_hex(0xF2F7F2, 0.96f) : rgb_hex(0x06140D, 0.96f);
        c[ImGuiCol_Border]        = t.is_light ? rgb_hex(0x15803D) : rgb_hex(0x4ADE80);
        c[ImGuiCol_CheckMark]     = t.is_light ? rgb_hex(0x15803D) : rgb_hex(0x4ADE80);
        c[ImGuiCol_PlotLines]     = t.is_light ? rgb_hex(0x15803D) : rgb_hex(0x4ADE80);
        clear_color = t.is_light ? rgb_hex(0xECF3EC) : rgb_hex(0x040B07);
        break;
    case 15: // amiga — Amiga Workbench 2/3 embossed bevels + Amiga blue titlebar
        s.WindowRounding = 0.0f; s.ChildRounding = 0.0f; s.FrameRounding = 0.0f;
        s.PopupRounding  = 0.0f; s.GrabRounding  = 0.0f; s.TabRounding   = 0.0f;
        s.WindowBorderSize = 2.0f; s.FrameBorderSize = 1.5f;
        c[ImGuiCol_TitleBgActive] = t.is_light ? rgb_hex(0x5280C2) : t.accent;
        clear_color = t.is_light ? rgb_hex(0x959CA8) : rgb_hex(0x161B24);
        break;
    case 16: // win95 — Windows 95 Chicago teal desk + classic navy titlebar
        s.WindowRounding = 0.0f; s.ChildRounding = 0.0f; s.FrameRounding = 0.0f;
        s.PopupRounding  = 0.0f; s.GrabRounding  = 0.0f; s.TabRounding   = 0.0f;
        s.WindowBorderSize = 2.0f; s.FrameBorderSize = 1.5f;
        c[ImGuiCol_TitleBgActive] = t.is_light ? rgb_hex(0x000080) : t.accent;
        clear_color = t.is_light ? rgb_hex(0x008080) : rgb_hex(0x082B2E);
        break;
    case 17: // tufte — archival cotton book print, minimal borders
        s.WindowRounding = 2.0f; s.ChildRounding = 2.0f; s.FrameRounding = 2.0f;
        s.PopupRounding  = 2.0f; s.GrabRounding  = 2.0f; s.TabRounding   = 2.0f;
        s.WindowBorderSize = 1.0f; s.FrameBorderSize = 0.0f;
        c[ImGuiCol_WindowBg]      = t.is_light ? rgb_hex(0xFAF7F0, 0.98f) : rgb_hex(0x141311, 0.98f);
        clear_color = t.is_light ? rgb_hex(0xFAF7F0) : rgb_hex(0x141311);
        break;
    case 18: // gem — Atari ST GEM / TOS AES sage-green desk + 1px razor black border
        s.WindowRounding = 0.0f; s.ChildRounding = 0.0f; s.FrameRounding = 0.0f;
        s.PopupRounding  = 0.0f; s.GrabRounding  = 0.0f; s.TabRounding   = 0.0f;
        s.WindowBorderSize = 1.5f; s.FrameBorderSize = 1.25f;
        c[ImGuiCol_Border]        = t.is_light ? rgb_hex(0x000000) : rgb_hex(0xC8EAD4);
        clear_color = t.is_light ? rgb_hex(0x63A375) : rgb_hex(0x13261E);
        break;
    case 19: // omarchy — Arch + Hyprland + Waybar + Walker: razor-sharp 0px + crimson-rose/purple border
        s.WindowRounding = 0.0f; s.ChildRounding = 0.0f; s.FrameRounding = 0.0f;
        s.PopupRounding  = 0.0f; s.GrabRounding  = 0.0f; s.TabRounding   = 0.0f;
        s.WindowBorderSize = 2.0f; s.FrameBorderSize = 1.0f;
        c[ImGuiCol_WindowBg]      = t.is_light ? rgb_hex(0xF7F4FA, 0.98f) : rgb_hex(0x1A1B26, 0.98f);
        c[ImGuiCol_Border]        = t.is_light ? rgb_hex(0xD20F39) : rgb_hex(0xF7768E);
        c[ImGuiCol_TitleBgActive] = t.is_light ? rgb_hex(0xDFD7EA) : rgb_hex(0x14121E);
        c[ImGuiCol_CheckMark]     = t.is_light ? rgb_hex(0x8839EF) : rgb_hex(0xBB9AF7);
        c[ImGuiCol_SliderGrab]    = t.is_light ? rgb_hex(0xD20F39) : rgb_hex(0xF7768E);
        clear_color = t.is_light ? rgb_hex(0xE8DFE9) : rgb_hex(0x160E24);
        break;
    default: // mica — modern flat elevation
        s.WindowRounding = 8.0f;
        s.ChildRounding  = 6.0f;
        s.FrameRounding  = 5.0f;
        s.PopupRounding  = 8.0f;
        s.GrabRounding   = 5.0f;
        s.TabRounding    = 5.0f;
        s.WindowBorderSize = 1.0f;
        s.FrameBorderSize  = 1.0f;
        break;
    }

    s.ScaleAllSizes(scale);
    s.FontScaleDpi = scale;
    s.FontSizeBase = 17.0f;
    ImGui::GetStyle() = s;
    if (style_idx < 6) {
        clear_color = t.bg_clear;
    }
}

struct DemoEraFonts {
    ImFont *sans      = nullptr;
    ImFont *serif     = nullptr;
    ImFont *mono      = nullptr;
    ImFont *retro     = nullptr;
    ImFont *condensed = nullptr;
    ImFont *bold      = nullptr;
    const char *sans_name      = "Geist Sans";
    const char *serif_name     = "Geist Sans";
    const char *mono_name      = "Geist Sans";
    const char *retro_name     = "Geist Sans";
    const char *condensed_name = "Geist Sans";
    const char *bold_name      = "Geist Sans";
};

static ImFont *try_load_demo_font(ImGuiIO &io, float px, const char *const *paths,
                                  const char *const *names, const char *&out_name)
{
#ifndef _WIN32
    ImFontConfig cfg;
    cfg.OversampleH = 2;
    cfg.OversampleV = 2;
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
#else
    (void)io; (void)px; (void)paths; (void)names; (void)out_name;
#endif
    return nullptr;
}

static void init_demo_era_fonts(ImGuiIO &io, ImFont *base_font, float base_px, DemoEraFonts &ef)
{
    ef.sans = base_font;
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

    ef.serif     = try_load_demo_font(io, base_px * 1.02f, kSerifPaths, kSerifNames, ef.serif_name);
    ef.mono      = try_load_demo_font(io, base_px * 0.94f, kMonoPaths,  kMonoNames,  ef.mono_name);
    ef.retro     = try_load_demo_font(io, base_px * 0.94f, kRetroPaths, kRetroNames, ef.retro_name);
    ef.condensed = try_load_demo_font(io, base_px * 1.12f, kCondPaths,  kCondNames,  ef.condensed_name);
    ef.bold      = try_load_demo_font(io, base_px * 1.00f, kBoldPaths,  kBoldNames,  ef.bold_name);
}

static ImFont *font_for_demo_style(int style_idx, const DemoEraFonts &ef, const char **out_label)
{
    switch (style_idx) {
    case 11: /* eink */
    case 17: /* tufte */
        if (ef.serif) { if (out_label) *out_label = ef.serif_name; return ef.serif; }
        break;
    case 9: /* lcars */
        if (ef.condensed) { if (out_label) *out_label = ef.condensed_name; return ef.condensed; }
        break;
    case 8: /* brutal */
        if (ef.bold) { if (out_label) *out_label = ef.bold_name; return ef.bold; }
        break;
    case 5:  /* neon */
    case 15: /* amiga */
    case 18: /* gem */
        if (ef.retro) { if (out_label) *out_label = ef.retro_name; return ef.retro; }
        if (ef.mono)  { if (out_label) *out_label = ef.mono_name;  return ef.mono; }
        break;
    case 7:  /* teenage */
    case 13: /* blueprint */
    case 14: /* scope */
    case 19: /* omarchy */
        if (ef.mono) { if (out_label) *out_label = ef.mono_name; return ef.mono; }
        break;
    default:
        break;
    }
    if (out_label) *out_label = ef.sans_name;
    return ef.sans;
}

static std::string detect_host_terminal_label()
{
    const char *tp = std::getenv("TERM_PROGRAM");
    if (tp && tp[0]) {
        if (std::strcmp(tp, "rex") == 0) return "Rex";
        if (std::strcmp(tp, "ghostty") == 0) return "Ghostty";
        if (std::strcmp(tp, "kitty") == 0) return "Kitty";
        if (std::strcmp(tp, "iTerm.app") == 0) return "iTerm2";
        return std::string(tp);
    }
    const char *term = std::getenv("TERM");
    if (term && std::strstr(term, "kitty")) return "Kitty";
    if (term && std::strstr(term, "ghostty")) return "Ghostty";
    return "Terminal";
}

} // namespace

int main(int argc, char **argv)
{
    std::string theme_arg = std::getenv("SDL_KITTY_ASK_THEME") ? std::getenv("SDL_KITTY_ASK_THEME") : "";
    std::string style_arg = std::getenv("SDL_KITTY_ASK_STYLE") ? std::getenv("SDL_KITTY_ASK_STYLE") : "aqua";
    for (int i = 1; i < argc; ++i) {
        if ((std::strcmp(argv[i], "--theme") == 0) && i + 1 < argc) {
            theme_arg = argv[++i];
        } else if (std::strncmp(argv[i], "--theme=", 8) == 0) {
            theme_arg = argv[i] + 8;
        } else if ((std::strcmp(argv[i], "--style") == 0 || std::strcmp(argv[i], "--ui-style") == 0) && i + 1 < argc) {
            style_arg = argv[++i];
        } else if (std::strncmp(argv[i], "--style=", 8) == 0) {
            style_arg = argv[i] + 8;
        }
    }

    int theme_idx = resolve_theme_index(theme_arg);
    int style_idx = resolve_style_index(style_arg);

    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD))
    {
        printf("Error: SDL_Init(): %s\n", SDL_GetError());
        return 1;
    }

    float main_scale = SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay());
    SDL_WindowFlags window_flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    SDL_Window* window = SDL_CreateWindow("Dear ImGui SDL3+SDL_Renderer example", (int)(1280 * main_scale), (int)(800 * main_scale), window_flags);
    if (window == nullptr)
    {
        printf("Error: SDL_CreateWindow(): %s\n", SDL_GetError());
        return 1;
    }
    SDL_Renderer* renderer = SDL_CreateRenderer(window, nullptr);
    SDL_SetRenderVSync(renderer, 1);
    if (renderer == nullptr)
    {
        SDL_Log("Error: SDL_CreateRenderer(): %s\n", SDL_GetError());
        return 1;
    }
    SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    SDL_ShowWindow(window);

    // On Kitty/terminal backends SDL_GetDisplayContentScale returns 1.0 even on
    // 2x Retina terminal panes; derive crisp HiDPI UI scale from actual output size.
    int out_w = 0, out_h = 0;
    SDL_GetRenderOutputSize(renderer, &out_w, &out_h);
    if (main_scale <= 1.05f && (out_w >= 1400 || out_h >= 1400)) {
        float sx = (float)out_w / 1120.0f;
        float sy = (float)out_h / 1120.0f;
        main_scale = (sx > sy) ? sx : sy;
        if (main_scale < 1.25f) main_scale = 1.25f;
        if (main_scale > 2.0f)  main_scale = 2.0f;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
    io.IniFilename = nullptr;
    io.MouseDrawCursor = true;

    const float base_font_px = 17.0f * main_scale;
    ImVec4 clear_color = ImVec4(0.05f, 0.06f, 0.11f, 1.00f);

    ImFontConfig fcfg;
    fcfg.OversampleH = 2;
    fcfg.OversampleV = 2;
    fcfg.PixelSnapH = true;
    ImFont *base_font = io.Fonts->AddFontFromMemoryCompressedTTF(
        GeistRegular_compressed_data, (int)GeistRegular_compressed_size,
        base_font_px, &fcfg);
    if (!base_font)
    {
        base_font = io.Fonts->AddFontDefaultVector(&fcfg);
    }
    DemoEraFonts era_fonts;
    init_demo_era_fonts(io, base_font, base_font_px, era_fonts);
    const char *active_font_label = era_fonts.sans_name;

    auto sync_theme_style_font = [&]() {
        apply_sdl_kitty_theme(theme_idx, style_idx, main_scale, clear_color);
        ImFont *f = font_for_demo_style(style_idx, era_fonts, &active_font_label);
        if (f) {
            io.FontDefault = f;
        }
        ImGui::GetStyle().FontScaleDpi = 1.0f;
        ImGui::GetStyle().FontSizeBase = base_font_px;
    };
    sync_theme_style_font();

    const std::string host_term = detect_host_terminal_label();

    ImGui_ImplSDL3_InitForSDLRenderer(window, renderer);
    ImGui_ImplSDLRenderer3_Init(renderer);

    bool show_demo_window = true;
    bool show_another_window = false;
    bool auto_cycle_styles = false;
    Uint64 last_cycle_ms = SDL_GetTicks();
    bool done = false;

    while (!done)
    {
        const Uint64 now_ms = SDL_GetTicks();
        if (auto_cycle_styles && (now_ms - last_cycle_ms) >= 1600) {
            last_cycle_ms = now_ms;
            style_idx = (style_idx + 1) % kNumStyles;
            sync_theme_style_font();
        }

        SDL_Event event;
        while (SDL_PollEvent(&event))
        {
            ImGui_ImplSDL3_ProcessEvent(&event);
            if (event.type == SDL_EVENT_QUIT)
                done = true;
            if (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && event.window.windowID == SDL_GetWindowID(window))
                done = true;
            if (event.type == SDL_EVENT_KEY_DOWN)
            {
                const bool ctrl = (event.key.mod & SDL_KMOD_CTRL) != 0;
                if ((!io.WantTextInput || ctrl) && event.key.scancode == SDL_SCANCODE_T) {
                    theme_idx = (theme_idx + 1) % kNumThemes;
                    sync_theme_style_font();
                } else if ((!io.WantTextInput || ctrl) && event.key.scancode == SDL_SCANCODE_Y) {
                    auto_cycle_styles = false;
                    style_idx = (style_idx + 1) % kNumStyles;
                    sync_theme_style_font();
                } else if (!io.WantTextInput && event.key.scancode == SDL_SCANCODE_A) {
                    auto_cycle_styles = !auto_cycle_styles;
                    last_cycle_ms = now_ms;
                } else if (!io.WantTextInput && (event.key.scancode == SDL_SCANCODE_ESCAPE || event.key.scancode == SDL_SCANCODE_Q)) {
                    done = true;
                }
            }
        }

        if (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED)
        {
            SDL_Delay(10);
            continue;
        }

        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();

        if (show_demo_window)
        {
            ImGui::SetNextWindowPos(ImVec2(485.0f * main_scale, 28.0f * main_scale), ImGuiCond_FirstUseEver);
            ImGui::SetNextWindowSize(ImVec2(620.0f * main_scale, 610.0f * main_scale), ImGuiCond_FirstUseEver);
            ImGui::ShowDemoWindow(&show_demo_window);
        }

        {
            static float f = 0.42f;
            static int counter = 0;

            ImGui::SetNextWindowPos(ImVec2(28.0f * main_scale, 28.0f * main_scale), ImGuiCond_FirstUseEver);
            ImGui::SetNextWindowSize(ImVec2(435.0f * main_scale, 390.0f * main_scale), ImGuiCond_FirstUseEver);
            ImGui::Begin("sdl-kitty + Dear ImGui");

            ImGui::Text("SDL3 + Dear ImGui in %s (%s)", host_term.c_str(), active_font_label);
            ImGui::Separator();

            if (ImGui::Combo("Theme [T]", &theme_idx, kThemeLabels, kNumThemes)) {
                sync_theme_style_font();
            }
            if (ImGui::Combo("Style [Y]", &style_idx, kStyleLabels, kNumStyles)) {
                auto_cycle_styles = false;
                sync_theme_style_font();
            }
            if (ImGui::Checkbox("Auto-Cycle Styles [A]", &auto_cycle_styles)) {
                last_cycle_ms = now_ms;
            }

            ImGui::Checkbox("Demo Window", &show_demo_window);
            ImGui::Checkbox("Another Window", &show_another_window);

            ImGui::SliderFloat("float", &f, 0.0f, 1.0f);
            ImGui::ColorEdit3("clear color", (float*)&clear_color);

            if (ImGui::Button("Button"))
                counter++;
            ImGui::SameLine();
            ImGui::Text("counter = %d", counter);

            ImGui::Text("Average %.3f ms/frame (%.1f FPS)", 1000.0f / io.Framerate, io.Framerate);
            ImGui::End();
        }

        if (show_another_window)
        {
            ImGui::Begin("Another Window", &show_another_window);
            ImGui::Text("Hello from another window!");
            if (ImGui::Button("Close Me"))
                show_another_window = false;
            ImGui::End();
        }

        ImGui::Render();
        SDL_SetRenderScale(renderer, io.DisplayFramebufferScale.x, io.DisplayFramebufferScale.y);
        SDL_SetRenderDrawColorFloat(renderer, clear_color.x, clear_color.y, clear_color.z, clear_color.w);
        SDL_RenderClear(renderer);
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
        SDL_RenderPresent(renderer);
    }

    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();

    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();

    return 0;
}
