/*
 * sdl_kitty_showcase_chart.hpp — Interactive OS Time Machine (`sdlk styles`)
 * and Pipable Retina Charts (`sdlk chart`) across all 20 UI styles & 6 themes.
 * Included inside the anonymous namespace of examples/sdl_kitty_ask.cpp.
 */

/* ============================================================================
 * 1. Interactive OS Time Machine (`sdlk styles` / `--styles`)
 * ============================================================================ */

struct StyleEraInfo {
    int style_idx;
    const char *year;
    const char *era_title;
    const char *tagline;
    const char *best_theme;
};

static const StyleEraInfo kTimeMachineEras[kNumStyles] = {
    { 14, "1968", "Scope CRT",       "Tektronix P31 phosphor graticule · trace glow",          "tokyo"   },
    { 13, "1970", "Blueprint CAD",   "Prussian architectural grid · crosshairs · title block", "tokyo"   },
    {  5, "1982", "Neon Grid HUD",   "Perspective floor · 45-deg chamfered HUD · bloom",       "tokyo"   },
    { 17, "1983", "Tufte Print",     "Archival cotton paper · double rules · marginalia",      "light"   },
    { 11, "1984", "E-Ink System 1",  "Pure 1-bit monochrome · stipple dither · 2px ink",       "light"   },
    { 18, "1985", "Atari ST GEM",    "TOS AES sage stipple · 1px chrome · right scrollbar",    "light"   },
    {  9, "1987", "Star Trek LCARS", "Sweeping curved elbow spine · segmented pill rails",     "tokyo"   },
    { 12, "1988", "Motif CDE",       "Solaris chunky 4-sided frame · 3D diamond radios",       "light"   },
    {  3, "1989", "NeXTSTEP Cube",   "Solid jet-black titlebar · sharp 0px chiseled bevels",   "light"   },
    { 15, "1990", "Amiga WB 2/3",    "Bold 2px embossed bevels · overlapping depth gadget",    "light"   },
    { 10, "1993", "SGI IRIX 4Dwm",   "Indigo Magic sculpted 6px frame · corner L-seams",       "light"   },
    { 16, "1995", "Windows 95",      "Chicago teal desk · gradient bar · dotted focus",        "light"   },
    {  2, "1997", "Mac OS Platinum", "6-line pinstripe chrome · double-ringed default CTA",    "light"   },
    {  6, "1998", "BeOS R5 / Haiku", "Partial-width golden folder-tab · crisp flat bevels",    "light"   },
    {  7, "2011", "Teenage OP-1",    "Anodized Braun chassis · speaker dot grille · LED",      "light"   },
    {  4, "2020", "Minimal Swiss",   "Zero card chrome · hairline rules · pure typography",    "light"   },
    {  8, "2021", "Brutal Pop",      "Thick 3px solid black ink · hard 7px offset shadows",    "light"   },
    {  0, "2022", "Fluent Mica",     "Soft tinted elevation · caption strip · accent pill",    "tokyo"   },
    { 19, "2025", "Omarchy Hypr",    "0px sharp Waybar · crimson #F7768E -> purple #BB9AF7",   "omarchy" },
    {  1, "2026", "Liquid Aqua",     "Frosted translucent glass · aurora bokeh · 3-dot bar",   "tokyo"   },
};

static int run_styles_mode(const AskConfig &cfg, const AskTheme &initial_theme,
                           SDL_Window *window, SDL_Renderer *renderer,
                           ImFont *base_font, float font_size)
{
    (void)window;
    const int orig_style_idx = g_ui_style_idx;
    int cur_era = 0;
    for (int i = 0; i < kNumStyles; ++i) {
        if (kTimeMachineEras[i].style_idx == g_ui_style_idx) {
            cur_era = i;
            break;
        }
    }

    bool user_locked_theme = false;
    int theme_idx = theme_index_for_name(kTimeMachineEras[cur_era].best_theme);
    AskTheme prev_theme = resolve_theme(kThemeNames[theme_idx]);
    AskTheme ui_theme = resolve_theme("tokyo");

    bool auto_tour = false;
    Uint64 last_tour_ms = SDL_GetTicks();
    int preview_sel_row = 0;
    float anim_era_y = -1.0f;
    float anim_prev_y = -1.0f;
    bool ensure_visible = true;
    bool done = false;
    bool accepted = false;
    Uint64 toast_ms = 0;
    bool toast_saved = false;
    Uint64 last_ticks = SDL_GetTicks();

    auto sync_era_style = [&]() {
        set_ui_style_index(kTimeMachineEras[cur_era].style_idx);
        if (!user_locked_theme) {
            theme_idx = theme_index_for_name(kTimeMachineEras[cur_era].best_theme);
            prev_theme = resolve_theme(kThemeNames[theme_idx]);
        }
    };
    sync_era_style();

    while (!done) {
        const Uint64 now_ms = SDL_GetTicks();
        float dt = (float)(now_ms - last_ticks) / 1000.0f;
        last_ticks = now_ms;
        dt = clampf(dt, 0.001f, 0.05f);
        const float now_sec = (float)now_ms / 1000.0f;

        if (auto_tour && (now_ms - last_tour_ms) >= 1350) {
            last_tour_ms = now_ms;
            cur_era = (cur_era + 1) % kNumStyles;
            sync_era_style();
            ensure_visible = true;
        }

        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            ImGui_ImplSDL3_ProcessEvent(&event);
            if (event.type == SDL_EVENT_QUIT) {
                done = true;
            } else if (event.type == SDL_EVENT_KEY_DOWN) {
                const SDL_Keycode k = event.key.key;
                const SDL_Keymod mod = event.key.mod;
                if (k == SDLK_ESCAPE || k == SDLK_Q) {
                    done = true;
                } else if (k == SDLK_RETURN || k == SDLK_KP_ENTER) {
                    accepted = true;
                    done = true;
                } else if (k == SDLK_UP || k == SDLK_K) {
                    auto_tour = false;
                    cur_era = (cur_era - 1 + kNumStyles) % kNumStyles;
                    sync_era_style();
                    ensure_visible = true;
                } else if (k == SDLK_DOWN || k == SDLK_J || (k == SDLK_Y && (mod & SDL_KMOD_CTRL))) {
                    auto_tour = false;
                    cur_era = (cur_era + 1) % kNumStyles;
                    sync_era_style();
                    ensure_visible = true;
                } else if (k == SDLK_HOME) {
                    auto_tour = false;
                    cur_era = 0;
                    sync_era_style();
                    ensure_visible = true;
                } else if (k == SDLK_END) {
                    auto_tour = false;
                    cur_era = kNumStyles - 1;
                    sync_era_style();
                    ensure_visible = true;
                } else if (k == SDLK_LEFT || k == SDLK_H) {
                    user_locked_theme = true;
                    theme_idx = (theme_idx - 1 + kNumThemes) % kNumThemes;
                    prev_theme = resolve_theme(kThemeNames[theme_idx]);
                    toast_saved = false;
                    toast_ms = now_ms;
                } else if (k == SDLK_RIGHT || k == SDLK_L || k == SDLK_T) {
                    user_locked_theme = true;
                    theme_idx = (theme_idx + 1) % kNumThemes;
                    prev_theme = resolve_theme(kThemeNames[theme_idx]);
                    toast_saved = false;
                    toast_ms = now_ms;
                } else if (k == SDLK_A || k == SDLK_SPACE) {
                    auto_tour = !auto_tour;
                    last_tour_ms = now_ms;
                } else if (k == SDLK_S && (mod & SDL_KMOD_CTRL)) {
                    if (persist_theme_to_env(kThemeNames[theme_idx])) {
                        toast_saved = true;
                        toast_ms = now_ms;
                    }
                } else if (k >= SDLK_1 && k <= SDLK_3) {
                    preview_sel_row = (int)(k - SDLK_1);
                }
            }
        }

        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();

        const ImGuiViewport *vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(vp->WorkPos);
        ImGui::SetNextWindowSize(vp->WorkSize);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::Begin("##sdlk_styles_tm", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoBackground);
        ImGui::PopStyleVar(2);

        ImDrawList *dl = ImGui::GetWindowDrawList();
        const ImVec2 wp = vp->WorkPos;
        const ImVec2 ws = vp->WorkSize;
        const float dpi = clampf(font_size / 30.0f, 0.85f, 2.0f);
        const float min_side = std::min(240.0f * dpi, ws.x * 0.34f);
        const float side_w = clampf(ws.x * 0.30f, min_side, 380.0f * dpi);

        /* --- Left Sidebar: Chronological OS Timeline (1968 -> 2026) --- */
        const ImVec2 sb0 = wp;
        const ImVec2 sb1(wp.x + side_w, wp.y + ws.y);
        dl->AddRectFilled(sb0, sb1, u32(rgb_hex(0x0D101B)));
        dl->AddLine(ImVec2(sb1.x, sb0.y), ImVec2(sb1.x, sb1.y), u32(rgb_hex(0x28304C)), 1.2f * dpi);

        const float pad = 16.0f * dpi;
        const float hdr_sz = clampf(font_size * 0.78f, 16.0f * dpi, 26.0f * dpi);
        const float sub_sz = clampf(font_size * 0.54f, 12.0f * dpi, 17.0f * dpi);
        const float row_sz = clampf(font_size * 0.62f, 13.0f * dpi, 19.0f * dpi);
        const float yr_sz  = clampf(font_size * 0.50f, 11.0f * dpi, 15.0f * dpi);
        ImFont *sb_font = g_era_fonts.sans ? g_era_fonts.sans : base_font;
        ImFont *mono_f  = g_era_fonts.mono ? g_era_fonts.mono : sb_font;

        dl->AddText(sb_font, hdr_sz, ImVec2(sb0.x + pad, sb0.y + 14.0f * dpi), u32(rgb_hex(0xECF1FF)), "OS Time Machine");
        char sub_hdr[96];
        std::snprintf(sub_hdr, sizeof(sub_hdr), "20 eras · 1968–2026%s", auto_tour ? " · AUTO-TOUR" : "");
        dl->AddText(sb_font, sub_sz, ImVec2(sb0.x + pad, sb0.y + 16.0f * dpi + hdr_sz + 3.0f * dpi),
                    u32(auto_tour ? rgb_hex(0xF7768E) : rgb_hex(0x8D9BBF)), sub_hdr);

        const float list_y0 = sb0.y + 16.0f * dpi + hdr_sz + sub_sz + 14.0f * dpi;
        const float foot_h  = 66.0f * dpi;
        const float list_h  = std::max(80.0f, (sb1.y - foot_h) - list_y0);

        dl->AddLine(ImVec2(sb0.x + pad, list_y0 - 6.0f * dpi), ImVec2(sb1.x - pad, list_y0 - 6.0f * dpi),
                    u32(rgb_hex(0x232A42)), 1.0f * dpi);

        ImGui::SetCursorScreenPos(ImVec2(sb0.x + 8.0f * dpi, list_y0));
        ImGui::BeginChild("##tm_eras", ImVec2(side_w - 16.0f * dpi, list_h), 0,
                          ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar);
        ImDrawList *ldl = ImGui::GetWindowDrawList();
        const ImVec2 lorig = ImGui::GetCursorScreenPos();
        const float lw = side_w - 16.0f * dpi;
        const float rh = std::max(34.0f * dpi, row_sz * 1.95f);
        const float rgap = 3.0f * dpi;
        const float rstep = rh + rgap;
        ImGui::Dummy(ImVec2(lw, (float)kNumStyles * rstep));

        if (ensure_visible) {
            const float sy = ImGui::GetScrollY();
            const float ly = (float)cur_era * rstep;
            if (ly < sy + 12.0f) ImGui::SetScrollY(std::max(0.0f, ly - list_h * 0.25f));
            else if (ly + rh > sy + list_h - 12.0f) ImGui::SetScrollY(std::max(0.0f, ly + rh - list_h * 0.72f));
            ensure_visible = false;
        }

        const float target_y = lorig.y + (float)cur_era * rstep;
        if (anim_era_y < 0.0f) anim_era_y = target_y;
        else anim_era_y += (target_y - anim_era_y) * (1.0f - std::exp(-24.0f * dt));

        /* Smooth gliding timeline selection pill */
        ldl->AddRectFilled(ImVec2(lorig.x + 2.0f, anim_era_y),
                           ImVec2(lorig.x + lw - 2.0f, anim_era_y + rh),
                           u32(rgb_hex(0x242D4B)), 6.0f);
        ldl->AddRectFilled(ImVec2(lorig.x + 2.0f, anim_era_y + 5.0f),
                           ImVec2(lorig.x + 5.5f, anim_era_y + rh - 5.0f),
                           u32(rgb_hex(0x7AA2F7)), 2.0f);

        for (int i = 0; i < kNumStyles; ++i) {
            const StyleEraInfo &e = kTimeMachineEras[i];
            const ImVec2 rp(lorig.x + 2.0f, lorig.y + (float)i * rstep);
            const ImVec2 rp1(lorig.x + lw - 2.0f, rp.y + rh);
            ImGui::SetCursorScreenPos(rp);
            char bid[32];
            std::snprintf(bid, sizeof(bid), "##era_%d", i);
            if (ImGui::InvisibleButton(bid, ImVec2(lw - 4.0f, rh))) {
                auto_tour = false;
                cur_era = i;
                sync_era_style();
            }
            if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                accepted = true;
                done = true;
            }
            const bool is_cur = (i == cur_era);
            const bool hov = ImGui::IsItemHovered();
            if (!is_cur && hov) {
                ldl->AddRectFilled(rp, rp1, u32(with_alpha(rgb_hex(0x1E253D), 0.75f)), 6.0f);
            }
            /* Year chip */
            const float yw = mono_f->CalcTextSizeA(yr_sz, FLT_MAX, 0.0f, e.year).x + 12.0f;
            const float yh = yr_sz * 1.45f;
            const ImVec2 yp0(rp.x + 10.0f, rp.y + (rh - yh) * 0.5f);
            const ImVec2 yp1(yp0.x + yw, yp0.y + yh);
            ldl->AddRectFilled(yp0, yp1, u32(is_cur ? rgb_hex(0x7AA2F7) : rgb_hex(0x181E32)), 4.0f);
            ldl->AddText(mono_f, yr_sz, ImVec2(yp0.x + 6.0f, yp0.y + (yh - yr_sz) * 0.5f),
                         u32(is_cur ? rgb_hex(0x0B0E18) : rgb_hex(0x8D9BBF)), e.year);
            /* Era name */
            draw_text_ellipsis(ldl, sb_font, row_sz,
                               ImVec2(yp1.x + 10.0f, rp.y + (rh - row_sz) * 0.5f),
                               (rp1.x - yp1.x) - 18.0f,
                               u32(is_cur ? rgb_hex(0xFFFFFF) : rgb_hex(0xC6D0EA)), e.era_title);
        }
        ImGui::EndChild();

        /* Sidebar Footer: active theme + era font + controls */
        const float fy = sb1.y - foot_h;
        dl->AddLine(ImVec2(sb0.x + pad, fy), ImVec2(sb1.x - pad, fy), u32(rgb_hex(0x232A42)), 1.0f * dpi);
        char meta1[96], meta2[96];
        std::snprintf(meta1, sizeof(meta1), "Theme [T]: %s   Font: %s",
                      kThemeLabels[theme_idx], font_label_for_style(g_ui_style));
        std::snprintf(meta2, sizeof(meta2), "Up/Dn Era · A Tour · Enter Save · Esc");
        draw_text_ellipsis(dl, sb_font, sub_sz * 0.92f, ImVec2(sb0.x + pad, fy + 10.0f * dpi),
                           side_w - pad * 2.0f, u32(rgb_hex(0x7DCFFF)), meta1);
        draw_text_ellipsis(dl, sb_font, sub_sz * 0.88f, ImVec2(sb0.x + pad, fy + 34.0f * dpi),
                           side_w - pad * 2.0f, u32(rgb_hex(0x8D9BBF)), meta2);

        /* --- Right Pane: FULL-FIDELITY LIVE INTERACTIVE ERA PREVIEW --- */
        const ImVec2 pv_pos(wp.x + side_w, wp.y);
        const ImVec2 pv_sz(ws.x - side_w, ws.y);
        const StyleEraInfo &era = kTimeMachineEras[cur_era];
        ImFont *era_font = font_for_style(g_ui_style, base_font);

        dl->PushClipRect(pv_pos, ImVec2(pv_pos.x + pv_sz.x, pv_pos.y + pv_sz.y), true);

        ImVec2 cmin, cmax;
        draw_glass_frame(dl, pv_pos, pv_sz, prev_theme, cmin, cmax);

        const float ip_x = clampf((cmax.x - cmin.x) * 0.045f, 16.0f * dpi, 36.0f * dpi);
        const float ip_y = clampf((cmax.y - cmin.y) * 0.040f, 14.0f * dpi, 30.0f * dpi);
        const float ix0 = cmin.x + ip_x;
        const float ix1 = cmax.x - ip_x;
        const float iw  = std::max(100.0f, ix1 - ix0);
        float y = cmin.y + ip_y;

        /* Header with Era Year + Title + Era Font Pill */
        const float t_sz = clampf(font_size * 0.92f, 18.0f * dpi, 32.0f * dpi);
        const float s_sz = clampf(font_size * 0.58f, 12.0f * dpi, 19.0f * dpi);
        const float mark_w = draw_styled_header_mark(dl, ix0, y, t_sz * 1.15f, prev_theme);
        char ptitle[96];
        std::snprintf(ptitle, sizeof(ptitle), "%s · %s", era.year, era.era_title);
        const char *flbl = font_label_for_style(g_ui_style);
        const float b_sz = s_sz * 0.92f;
        const float bw_est = era_font->CalcTextSizeA(b_sz, FLT_MAX, 0.0f, flbl).x + b_sz * 1.25f;
        draw_text_ellipsis(dl, era_font, t_sz, ImVec2(ix0 + mark_w, y),
                           std::max(80.0f, iw - mark_w - bw_est - 12.0f * dpi), u32(prev_theme.text), ptitle);
        draw_pill_badge(dl, era_font, b_sz, ImVec2(ix1 - bw_est, y + (t_sz - b_sz * 1.48f) * 0.5f),
                        flbl, with_alpha(prev_theme.surface, 0.90f), prev_theme.border, prev_theme.text_muted);
        y += t_sz + 6.0f * dpi;
        draw_text_ellipsis(dl, era_font, s_sz, ImVec2(ix0, y), iw, u32(prev_theme.text_muted), era.tagline);
        y += s_sz + 14.0f * dpi;

        /* Sample styled search/command bar */
        const float sb_h = clampf(font_size * 1.28f, 30.0f * dpi, 42.0f * dpi);
        draw_styled_search_bar(dl, ImVec2(ix0, y), ImVec2(ix1, y + sb_h), prev_theme, true);
        char cmd_hint[96];
        std::snprintf(cmd_hint, sizeof(cmd_hint), "sdlk ask --style %s --theme %s ...",
                      kStyleNames[era.style_idx], kThemeNames[theme_idx]);
        draw_text_ellipsis(dl, era_font, s_sz * 1.02f, ImVec2(ix0 + 14.0f * dpi, y + (sb_h - s_sz) * 0.5f),
                           iw - 28.0f * dpi, u32(prev_theme.text_muted), cmd_hint);
        y += sb_h + 12.0f * dpi;

        /* Sample interactive styled well with 3 selectable rows */
        const float btn_h = clampf(font_size * 1.40f, 34.0f * dpi, 46.0f * dpi);
        const float prog_h = clampf(font_size * 0.62f, 14.0f * dpi, 22.0f * dpi);
        const float bot_reserve = btn_h + prog_h + 36.0f * dpi;
        const float well_h = std::max(120.0f * dpi, (cmax.y - ip_y - bot_reserve) - y);
        const ImVec2 w0(ix0, y), w1(ix1, y + well_h);
        draw_styled_well(dl, w0, w1, prev_theme, true);

        static const char *const kSampleLabels[3] = {
            "api-gateway", "vector-index", "edge-cache"
        };
        static const char *const kSampleSubs[3] = {
            "us-east-1 · 12ms · 4 replicas",
            "us-west-2 · 44ms · GPU pool",
            "ap-south-1 · 8ms · global"
        };
        const float item_pad = 10.0f * dpi;
        const float item_gap = 6.0f * dpi;
        const float item_h = clampf((well_h - item_pad * 2.0f - item_gap * 2.0f) / 3.0f, 36.0f * dpi, 76.0f * dpi);
        const float t_py = w0.y + item_pad + (float)preview_sel_row * (item_h + item_gap);
        if (anim_prev_y < 0.0f) anim_prev_y = t_py;
        else anim_prev_y += (t_py - anim_prev_y) * (1.0f - std::exp(-24.0f * dt));

        draw_styled_focus_row(dl, ImVec2(w0.x + item_pad, anim_prev_y),
                              ImVec2(w1.x - item_pad, anim_prev_y + item_h), prev_theme);

        for (int r = 0; r < 3; ++r) {
            const ImVec2 rp(w0.x + item_pad, w0.y + item_pad + (float)r * (item_h + item_gap));
            const ImVec2 rp1(w1.x - item_pad, rp.y + item_h);
            ImGui::SetCursorScreenPos(rp);
            char rbid[32];
            std::snprintf(rbid, sizeof(rbid), "##pv_row_%d", r);
            if (ImGui::InvisibleButton(rbid, ImVec2(rp1.x - rp.x, item_h))) {
                preview_sel_row = r;
            }
            const bool is_sel = (r == preview_sel_row);
            const float ind_r = clampf(font_size * 0.28f, 7.0f * dpi, 12.0f * dpi);
            const ImVec2 ind_c(rp.x + 18.0f * dpi + ind_r, rp.y + item_h * 0.5f);
            draw_styled_radio_indicator(dl, ind_c, ind_r, prev_theme, is_sel, is_sel, false);

            char knum[4];
            std::snprintf(knum, sizeof(knum), "%d", r + 1);
            const float kc_sz = s_sz * 0.92f;
            const float kh = kc_sz * 1.42f;
            const float kw = std::max(kh, era_font->CalcTextSizeA(kc_sz, FLT_MAX, 0.0f, knum).x + kc_sz * 0.84f);
            draw_keycap(dl, era_font, kc_sz, ImVec2(rp1.x - 12.0f * dpi - kw, rp.y + (item_h - kh) * 0.5f),
                        knum, prev_theme, is_sel);

            const float tx = ind_c.x + ind_r + 14.0f * dpi;
            const float tmax = std::max(40.0f, (rp1.x - 24.0f * dpi - kw) - tx);
            const float l_sz = clampf(font_size * 0.68f, 14.0f * dpi, 23.0f * dpi);
            const float ss_sz = clampf(font_size * 0.50f, 11.0f * dpi, 16.0f * dpi);
            const float ty = rp.y + (item_h - (l_sz + ss_sz + 3.0f * dpi)) * 0.5f;
            draw_text_ellipsis(dl, era_font, l_sz, ImVec2(tx, ty), tmax, u32(prev_theme.text), kSampleLabels[r]);
            draw_text_ellipsis(dl, era_font, ss_sz, ImVec2(tx, ty + l_sz + 3.0f * dpi), tmax,
                               u32(prev_theme.text_muted), kSampleSubs[r]);
        }

        /* Live animated era progress bar */
        const float py = w1.y + 12.0f * dpi;
        const float pfrac = 0.52f + 0.36f * std::sin(now_sec * 1.35f);
        draw_liquid_bar(dl, ImVec2(ix0, py), ImVec2(ix1, py + prog_h), pfrac,
                        prev_theme.accent, prev_theme.accent2, prev_theme, now_sec, true, true);

        /* Bottom Action Row: Cancel + Apply Style */
        const float by = cmax.y - ip_y - btn_h;
        const float b_w = clampf(iw * 0.24f, 110.0f * dpi, 175.0f * dpi);
        const ImVec2 ok0(ix1 - b_w, by), ok1(ix1, by + btn_h);
        const ImVec2 ca0(ok0.x - 12.0f * dpi - b_w * 0.78f, by), ca1(ok0.x - 12.0f * dpi, by + btn_h);

        ImGui::SetCursorScreenPos(ca0);
        if (ImGui::InvisibleButton("##tm_cancel", ImVec2(ca1.x - ca0.x, btn_h))) done = true;
        draw_styled_button(dl, ca0, ca1, prev_theme, false, ImGui::IsItemHovered(), now_sec);
        const float btxt_sz = clampf(font_size * 0.62f, 13.0f * dpi, 20.0f * dpi);
        const ImVec2 csz = era_font->CalcTextSizeA(btxt_sz, FLT_MAX, 0.0f, "Close");
        dl->AddText(era_font, btxt_sz, ImVec2(ca0.x + (ca1.x - ca0.x - csz.x) * 0.5f, ca0.y + (btn_h - csz.y) * 0.5f),
                    u32(prev_theme.text), "Close");

        ImGui::SetCursorScreenPos(ok0);
        if (ImGui::InvisibleButton("##tm_apply", ImVec2(ok1.x - ok0.x, btn_h))) {
            accepted = true;
            done = true;
        }
        draw_styled_button(dl, ok0, ok1, prev_theme, true, ImGui::IsItemHovered(), now_sec);
        const ImVec2 osz = era_font->CalcTextSizeA(btxt_sz, FLT_MAX, 0.0f, "Apply Style");
        dl->AddText(era_font, btxt_sz, ImVec2(ok0.x + (ok1.x - ok0.x - osz.x) * 0.5f, ok0.y + (btn_h - osz.y) * 0.5f),
                    u32(prev_theme.accent_text), "Apply Style");

        /* Left-side shortcut hint inside preview footer */
        const float ky = by + (btn_h - s_sz * 1.42f) * 0.5f;
        float kx = ix0;
        if (ca0.x - ix0 > 180.0f) {
            kx += draw_keycap(dl, era_font, s_sz * 0.88f, ImVec2(kx, ky), "A", prev_theme, auto_tour) + 6.0f;
            dl->AddText(era_font, s_sz * 0.88f, ImVec2(kx, by + (btn_h - s_sz * 0.88f) * 0.5f),
                        u32(prev_theme.text_muted), auto_tour ? "Stop Tour" : "Auto-Tour");
        }

        draw_theme_toast(dl, era_font, font_size, cmin, cmax, prev_theme, theme_idx, now_ms, toast_ms, toast_saved);
        dl->PopClipRect();

        ImGui::End();
        ImGui::Render();
        SDL_SetRenderDrawColor(renderer, 12, 15, 27, 255);
        SDL_RenderClear(renderer);
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
        SDL_RenderPresent(renderer);
        if (cfg.static_print) {
            static int s_static_frames = 0;
            if (++s_static_frames >= 2) {
                s_static_frames = 0;
                return 0;
            }
        } else {
            SDL_Delay(16);
        }
    }

    if (accepted) {
        const char *chosen = kStyleNames[kTimeMachineEras[cur_era].style_idx];
        persist_theme_to_env(kThemeNames[theme_idx]);
        if (!cfg.out_path.empty()) {
            std::ofstream out(cfg.out_path);
            if (out) out << chosen << "\n";
        } else {
            std::printf("%s\n", chosen);
            std::fflush(stdout);
        }
        return 0;
    }

    set_ui_style_index(orig_style_idx);
    (void)initial_theme;
    (void)ui_theme;
    return kExitCancel;
}

/* ============================================================================
 * 2. Live Pipable Retina Charts (`sdlk chart` / `--chart`)
 * ============================================================================ */

struct ChartSeries {
    std::string name;
    std::vector<double> values;
};

struct ChartDataset {
    std::vector<std::string> labels;
    std::vector<ChartSeries> series;
    bool labels_are_categorical = false;
};

static bool try_parse_double(const std::string &s, double &out)
{
    size_t a = 0;
    while (a < s.size() && (std::isspace((unsigned char)s[a]) || s[a] == '"' || s[a] == '\'')) ++a;
    size_t b = s.size();
    while (b > a && (std::isspace((unsigned char)s[b - 1]) || s[b - 1] == '"' || s[b - 1] == '\'' || s[b - 1] == '%')) --b;
    if (a >= b) return false;
    std::string sub = s.substr(a, b - a);
    char *endp = nullptr;
    double v = std::strtod(sub.c_str(), &endp);
    if (endp == sub.c_str() || *endp != '\0' || !std::isfinite(v)) return false;
    out = v;
    return true;
}

static std::vector<std::string> split_chart_row(const std::string &line, char sep)
{
    std::vector<std::string> out;
    if (sep == ' ') {
        std::istringstream iss(line);
        std::string tok;
        while (iss >> tok) out.push_back(tok);
        return out;
    }
    std::string cur;
    bool in_q = false;
    for (char ch : line) {
        if (ch == '"') in_q = !in_q;
        else if (ch == sep && !in_q) {
            out.push_back(cur);
            cur.clear();
        } else {
            cur.push_back(ch);
        }
    }
    out.push_back(cur);
    return out;
}

static void populate_demo_chart(ChartDataset &ds)
{
    ds.labels.clear();
    ds.series.clear();
    ds.labels_are_categorical = false;
    ChartSeries s0{"api-gateway", {}}, s1{"vector-index", {}}, s2{"edge-cache", {}};
    for (int i = 0; i < 48; ++i) {
        char lb[16];
        std::snprintf(lb, sizeof(lb), "%02ds", i);
        ds.labels.push_back(lb);
        const double t = (double)i;
        const double spike = (i == 29 || i == 30) ? 18.0 : ((i == 14) ? 9.0 : 0.0);
        s0.values.push_back(22.0 + 7.5 * std::sin(t * 0.28) + 2.5 * std::cos(t * 0.71) + spike);
        s1.values.push_back(41.0 + 9.0 * std::cos(t * 0.21) + 4.0 * std::sin(t * 0.53) + spike * 0.65);
        s2.values.push_back(9.5  + 3.2 * std::sin(t * 0.34 + 1.1) + 1.4 * std::cos(t * 0.85));
    }
    ds.series.push_back(std::move(s0));
    ds.series.push_back(std::move(s1));
    ds.series.push_back(std::move(s2));
}

static bool parse_chart_text(const std::string &raw, const std::string &sep_hint, ChartDataset &ds)
{
    ds.labels.clear();
    ds.series.clear();
    ds.labels_are_categorical = false;

    /* Trim leading whitespace to check for JSON */
    size_t p = 0;
    while (p < raw.size() && std::isspace((unsigned char)raw[p])) ++p;
    if (p >= raw.size()) return false;

    if (raw[p] == '[') {
        /* Lightweight JSON parser: array of numbers OR array of {"label":..., "val":...} */
        if (raw.find('{', p) == std::string::npos) {
            ChartSeries s{"value", {}};
            size_t i = p + 1;
            while (i < raw.size()) {
                while (i < raw.size() && (std::isspace((unsigned char)raw[i]) || raw[i] == ',' || raw[i] == ']')) ++i;
                if (i >= raw.size()) break;
                size_t j = i;
                while (j < raw.size() && raw[j] != ',' && raw[j] != ']' && !std::isspace((unsigned char)raw[j])) ++j;
                double v = 0.0;
                if (try_parse_double(raw.substr(i, j - i), v)) {
                    s.values.push_back(v);
                    ds.labels.push_back(std::to_string(s.values.size()));
                }
                i = j + 1;
            }
            if (!s.values.empty()) {
                ds.series.push_back(std::move(s));
                return true;
            }
        } else {
            ChartSeries s{"value", {}};
            size_t pos = p;
            while ((pos = raw.find('{', pos)) != std::string::npos) {
                size_t end = raw.find('}', pos);
                if (end == std::string::npos) break;
                std::string obj = raw.substr(pos + 1, end - pos - 1);
                std::string lbl;
                double val = 0.0;
                bool got_val = false;
                auto fields = split_chart_row(obj, ',');
                for (const auto &kv : fields) {
                    size_t col = kv.find(':');
                    if (col == std::string::npos) continue;
                    std::string vstr = kv.substr(col + 1);
                    double tv = 0.0;
                    if (!got_val && try_parse_double(vstr, tv)) {
                        val = tv;
                        got_val = true;
                    } else if (lbl.empty()) {
                        size_t q1 = vstr.find('"');
                        size_t q2 = (q1 != std::string::npos) ? vstr.find('"', q1 + 1) : std::string::npos;
                        if (q1 != std::string::npos && q2 != std::string::npos) lbl = vstr.substr(q1 + 1, q2 - q1 - 1);
                    }
                }
                if (got_val) {
                    ds.labels.push_back(lbl.empty() ? std::to_string(s.values.size() + 1) : lbl);
                    if (!lbl.empty()) ds.labels_are_categorical = true;
                    s.values.push_back(val);
                }
                pos = end + 1;
            }
            if (!s.values.empty()) {
                ds.series.push_back(std::move(s));
                return true;
            }
        }
    }

    /* Line-based CSV / TSV / whitespace / plain numbers parser */
    std::vector<std::string> lines;
    std::istringstream iss(raw);
    std::string ln;
    while (std::getline(iss, ln)) {
        if (!ln.empty() && ln.back() == '\r') ln.pop_back();
        size_t a = 0;
        while (a < ln.size() && std::isspace((unsigned char)ln[a])) ++a;
        if (a < ln.size() && ln[a] != '#') lines.push_back(ln.substr(a));
    }
    if (lines.empty()) return false;

    char sep = ',';
    if (!sep_hint.empty() && sep_hint != ",") {
        sep = sep_hint[0];
    } else if (lines[0].find('\t') != std::string::npos) {
        sep = '\t';
    } else if (lines[0].find(',') != std::string::npos) {
        sep = ',';
    } else {
        sep = ' ';
    }

    auto first = split_chart_row(lines[0], sep);
    /* Single line of space/comma-separated numbers? */
    if (lines.size() == 1 && first.size() >= 2) {
        bool all_num = true;
        std::vector<double> vals;
        for (const auto &tok : first) {
            double v = 0.0;
            if (!try_parse_double(tok, v)) { all_num = false; break; }
            vals.push_back(v);
        }
        if (all_num && !vals.empty()) {
            ChartSeries s{"value", std::move(vals)};
            for (size_t i = 0; i < s.values.size(); ++i) ds.labels.push_back(std::to_string(i + 1));
            ds.series.push_back(std::move(s));
            return true;
        }
    }

    /* Detect header row (all columns non-numeric on row 0) */
    bool has_header = false;
    if (lines.size() >= 2 && first.size() >= 2) {
        bool any_num = false;
        for (const auto &tok : first) {
            double v = 0.0;
            if (try_parse_double(tok, v)) { any_num = true; break; }
        }
        has_header = !any_num;
    }

    size_t start_row = has_header ? 1u : 0u;
    auto sample = split_chart_row(lines[start_row], sep);

    if (sample.size() == 1) {
        /* 1 column of numbers */
        ChartSeries s{has_header ? first[0] : "value", {}};
        for (size_t r = start_row; r < lines.size(); ++r) {
            double v = 0.0;
            if (try_parse_double(lines[r], v)) {
                s.values.push_back(v);
                ds.labels.push_back(std::to_string(s.values.size()));
            }
        }
        if (!s.values.empty()) {
            ds.series.push_back(std::move(s));
            return true;
        }
        return false;
    }

    /* Check if col 0 is numeric and col 1 is a string label (like `du -sk *`: "1024 src") */
    double d0 = 0.0, d1 = 0.0;
    bool col0_num = try_parse_double(sample[0], d0);
    bool col1_num = (sample.size() >= 2) && try_parse_double(sample[1], d1);
    if (!has_header && sample.size() == 2 && col0_num && !col1_num) {
        ChartSeries s{"value", {}};
        ds.labels_are_categorical = true;
        for (size_t r = start_row; r < lines.size(); ++r) {
            auto cols = split_chart_row(lines[r], sep);
            double v = 0.0;
            if (cols.size() >= 2 && try_parse_double(cols[0], v)) {
                ds.labels.push_back(cols[1]);
                s.values.push_back(v);
            }
        }
        if (!s.values.empty()) {
            ds.series.push_back(std::move(s));
            return true;
        }
        return false;
    }

    /* Standard multi-column: col 0 = label/x (unless all columns are numeric), cols 1..N = numeric series */
    bool col0_is_label = !col0_num || has_header || sample.size() == 2;
    size_t first_val_col = col0_is_label ? 1u : 0u;
    size_t nseries = std::min((size_t)6, sample.size() - first_val_col);
    if (nseries == 0) return false;

    for (size_t c = 0; c < nseries; ++c) {
        std::string nm = (has_header && (first_val_col + c) < first.size())
                             ? first[first_val_col + c]
                             : ("series " + std::to_string(c + 1));
        ds.series.push_back(ChartSeries{nm, {}});
    }

    int non_num_labels = 0;
    for (size_t r = start_row; r < lines.size(); ++r) {
        auto cols = split_chart_row(lines[r], sep);
        if (cols.size() <= first_val_col) continue;
        std::vector<double> rvals(nseries, 0.0);
        bool ok_any = false;
        for (size_t c = 0; c < nseries; ++c) {
            if (first_val_col + c < cols.size() && try_parse_double(cols[first_val_col + c], rvals[c])) {
                ok_any = true;
            }
        }
        if (!ok_any) continue;
        std::string lb = col0_is_label ? cols[0] : std::to_string(ds.labels.size() + 1);
        double tmpd = 0.0;
        if (col0_is_label && !try_parse_double(lb, tmpd)) ++non_num_labels;
        ds.labels.push_back(lb);
        for (size_t c = 0; c < nseries; ++c) ds.series[c].values.push_back(rvals[c]);
    }
    ds.labels_are_categorical = (non_num_labels > 0 && ds.series.size() == 1 && ds.labels.size() <= 24);
    return !ds.labels.empty();
}

static std::string fmt_chart_num(double v, const std::string &unit)
{
    char buf[64];
    const double av = std::fabs(v);
    if (av >= 1000000.0) std::snprintf(buf, sizeof(buf), "%.2fM", v / 1000000.0);
    else if (av >= 10000.0) std::snprintf(buf, sizeof(buf), "%.1fk", v / 1000.0);
    else if (std::fabs(v - std::round(v)) < 1e-6 && av < 10000.0) std::snprintf(buf, sizeof(buf), "%.0f", v);
    else if (av >= 100.0) std::snprintf(buf, sizeof(buf), "%.1f", v);
    else std::snprintf(buf, sizeof(buf), "%.2f", v);
    std::string res(buf);
    if (!unit.empty()) res += unit;
    return res;
}

static ImVec4 chart_series_color(size_t idx, const AskTheme &theme)
{
    if (g_ui_style == UiStyle::Scope) {
        const ImVec4 p[4] = {
            theme.is_light ? rgb_hex(0x15803D) : rgb_hex(0x4ADE80),
            theme.is_light ? rgb_hex(0x0F766E) : rgb_hex(0x2DD4BF),
            theme.is_light ? rgb_hex(0xB45309) : rgb_hex(0xFACC15),
            theme.is_light ? rgb_hex(0x1D4ED8) : rgb_hex(0x60A5FA)
        };
        return p[idx % 4];
    }
    if (g_ui_style == UiStyle::Lcars) {
        const ImVec4 p[4] = { rgb_hex(0xFF9900), rgb_hex(0xCC99CC), rgb_hex(0x99CCFF), rgb_hex(0xFFCC99) };
        return p[idx % 4];
    }
    if (g_ui_style == UiStyle::Teenage) {
        const ImVec4 p[4] = { rgb_hex(0xFF5500), rgb_hex(0x2B7DE9), rgb_hex(0x18A96A), rgb_hex(0x8B5CF6) };
        return p[idx % 4];
    }
    if (g_ui_style == UiStyle::Omarchy) {
        const ImVec4 p[4] = {
            theme.is_light ? rgb_hex(0xD20F39) : rgb_hex(0xF7768E),
            theme.is_light ? rgb_hex(0x8839EF) : rgb_hex(0xBB9AF7),
            theme.is_light ? rgb_hex(0x1E66F5) : rgb_hex(0x7AA2F7),
            theme.is_light ? rgb_hex(0xDF8E1D) : rgb_hex(0xE0AF68)
        };
        return p[idx % 4];
    }
    if (g_ui_style == UiStyle::Eink) {
        const ImVec4 ink = theme.is_light ? rgb_hex(0x121212) : rgb_hex(0xECF0F6);
        const ImVec4 mid = theme.is_light ? rgb_hex(0x555555) : rgb_hex(0x9CA3AF);
        return (idx % 2 == 0) ? ink : mid;
    }
    const ImVec4 p[6] = { theme.accent, theme.accent2, theme.ok, theme.warn, theme.err, rgb_hex(0xC084FC) };
    return p[idx % 6];
}

/* Zero-overshoot Fritsch-Carlson monotone cubic Hermite spline with optional progressive tip reveal */
static void build_monotone_spline(const std::vector<ImVec2> &ctrl, float tip_u,
                                  float y_min, float y_max, std::vector<ImVec2> &out)
{
    out.clear();
    const size_t n = ctrl.size();
    if (n < 2) {
        out = ctrl;
        return;
    }
    tip_u = clampf(tip_u, 0.0f, 1.0f);
    std::vector<float> dx(n - 1), d(n - 1), m(n, 0.0f);
    for (size_t i = 0; i + 1 < n; ++i) {
        dx[i] = std::max(0.001f, ctrl[i + 1].x - ctrl[i].x);
        d[i]  = (ctrl[i + 1].y - ctrl[i].y) / dx[i];
    }
    m[0] = d[0];
    m[n - 1] = d[n - 2];
    for (size_t i = 1; i + 1 < n; ++i) {
        if (d[i - 1] * d[i] <= 0.0f) {
            m[i] = 0.0f;
        } else {
            m[i] = 2.0f / (1.0f / d[i - 1] + 1.0f / d[i]);
        }
    }
    for (size_t i = 0; i + 1 < n; ++i) {
        if (std::fabs(d[i]) < 1e-6f) {
            m[i] = 0.0f;
            m[i + 1] = 0.0f;
        } else {
            const float a = m[i] / d[i];
            const float b = m[i + 1] / d[i];
            const float s = a * a + b * b;
            if (s > 9.0f) {
                const float tau = 3.0f / std::sqrt(s);
                m[i]     = tau * a * d[i];
                m[i + 1] = tau * b * d[i];
            }
        }
    }
    const int sub = 6;
    out.reserve((n - 1) * (size_t)sub + 2);
    out.push_back(ctrl[0]);
    for (size_t i = 0; i + 1 < n; ++i) {
        const bool is_last = (i + 2 == n);
        const float max_t = is_last ? tip_u : 1.0f;
        const int steps = is_last ? std::max(1, (int)std::ceil(max_t * (float)sub)) : sub;
        const float h = dx[i];
        for (int s = 1; s <= steps; ++s) {
            const float t = (s == steps) ? max_t : (max_t * ((float)s / (float)steps));
            const float t2 = t * t;
            const float t3 = t2 * t;
            const float h00 = 2.0f * t3 - 3.0f * t2 + 1.0f;
            const float h10 = t3 - 2.0f * t2 + t;
            const float h01 = -2.0f * t3 + 3.0f * t2;
            const float h11 = t3 - t2;
            const float px = ctrl[i].x + t * h;
            const float py = clampf(h00 * ctrl[i].y + h10 * h * m[i] +
                                    h01 * ctrl[i + 1].y + h11 * h * m[i + 1], y_min, y_max);
            out.push_back(ImVec2(px, py));
        }
    }
}

static int run_chart_mode(const AskConfig &cfg, const AskTheme &initial_theme,
                          SDL_Window *window, SDL_Renderer *renderer,
                          ImFont *font, float font_size)
{
    AskTheme theme = initial_theme;
    int theme_idx = theme_index_for_name(cfg.theme);

    ChartDataset ds;
    size_t live_file_offset = 0;
    if (!cfg.input_path.empty()) {
        std::ifstream ifs(cfg.input_path);
        std::ostringstream ss;
        if (ifs) ss << ifs.rdbuf();
        std::string text = ss.str();
        live_file_offset = text.size();
        if (!parse_chart_text(text, cfg.separator, ds) && !cfg.chart_live) {
            populate_demo_chart(ds);
        }
    } else {
        populate_demo_chart(ds);
    }

    /* Chart mode: 0 = Area, 1 = Line, 2 = Bar, 3 = Hist */
    int chart_kind = 0;
    if (cfg.chart_type == "line")      chart_kind = 1;
    else if (cfg.chart_type == "bar")  chart_kind = 2;
    else if (cfg.chart_type == "hist") chart_kind = 3;
    else if (cfg.chart_type == "area") chart_kind = 0;
    else {
        /* auto */
        if (ds.labels_are_categorical) chart_kind = 2;
        else if (ds.series.size() > 1) chart_kind = 1;
        else chart_kind = 0;
    }

    GlassFrameCache glass_cache;
    bool done = false;
    int static_frames = 0;
    Uint64 toast_ms = 0;
    bool toast_saved = false;
    Uint64 last_live_ms = SDL_GetTicks();
    Uint64 last_frame_ms = last_live_ms;
    Uint64 last_arrival_ms = last_live_ms;
    int live_demo_step = (int)ds.labels.size();
    std::string live_partial;

    /* Smooth 60 FPS live conveyor state (--smooth on by default) */
    bool smooth_scroll = cfg.chart_smooth;
    bool show_latest_pt = cfg.chart_latest_point;
    const size_t win_slots = (size_t)std::max(12, cfg.chart_window);
    size_t total_received = ds.labels.size();
    size_t base_sample_id = 0;
    double scroll_head = (total_received > 0) ? (double)(total_received - 1) : 0.0;
    double ema_sample_dt = 0.28; /* auto-adapts to real ping / top arrival cadence */
    bool have_anim_y = false;
    double anim_y_lo = 0.0, anim_y_hi = 1.0;
    bool have_disp_val = false;
    double disp_latest_val = 0.0;

    auto note_sample_arrived = [&](Uint64 ts_ms) {
        if (total_received > 0 && ts_ms > last_arrival_ms) {
            const double gap = clampf((float)(ts_ms - last_arrival_ms) / 1000.0f, 0.04f, 4.0f);
            ema_sample_dt = ema_sample_dt * 0.72 + gap * 0.28;
        }
        last_arrival_ms = ts_ms;
        ++total_received;
        const size_t keep_max = win_slots + 6;
        while (ds.labels.size() > keep_max) {
            ds.labels.erase(ds.labels.begin());
            for (auto &s : ds.series) {
                if (!s.values.empty()) s.values.erase(s.values.begin());
            }
            ++base_sample_id;
        }
    };

    while (!done) {
        const Uint64 now_ms = SDL_GetTicks();
        float dt = (float)(now_ms - last_frame_ms) / 1000.0f;
        last_frame_ms = now_ms;
        dt = clampf(dt, 0.001f, 0.05f);
        const float now_sec = (float)now_ms / 1000.0f;

        /* Live streaming updates (growing input file OR live demo pulse) */
        if (cfg.chart_live && (now_ms - last_live_ms) >= (cfg.input_path.empty() ? 180u : 40u)) {
            last_live_ms = now_ms;
            if (!cfg.input_path.empty()) {
                std::ifstream ifs(cfg.input_path, std::ios::binary);
                if (ifs) {
                    ifs.seekg(0, std::ios::end);
                    const std::streamoff sz = ifs.tellg();
                    if (sz > (std::streamoff)live_file_offset) {
                        ifs.seekg((std::streamoff)live_file_offset, std::ios::beg);
                        std::string chunk((size_t)(sz - (std::streamoff)live_file_offset), '\0');
                        ifs.read(&chunk[0], (std::streamsize)chunk.size());
                        live_file_offset = (size_t)sz;
                        live_partial += chunk;
                        size_t nl = 0;
                        while ((nl = live_partial.find('\n')) != std::string::npos) {
                            std::string ln = live_partial.substr(0, nl);
                            live_partial.erase(0, nl + 1);
                            if (!ln.empty() && ln.back() == '\r') ln.pop_back();
                            if (ln.empty()) continue;
                            const char sep = (ln.find(',') != std::string::npos) ? ',' : ' ';
                            auto cols = split_chart_row(ln, sep);
                            std::vector<double> nums;
                            for (const auto &tok : cols) {
                                double v = 0.0;
                                if (try_parse_double(tok, v)) nums.push_back(v);
                            }
                            if (!nums.empty()) {
                                if (ds.series.empty()) {
                                    for (size_t ci = 0; ci < nums.size(); ++ci) {
                                        ds.series.push_back(ChartSeries{nums.size() == 1 ? "live" : ("ch" + std::to_string(ci + 1)), {}});
                                    }
                                }
                                const size_t nc = std::min(ds.series.size(), nums.size());
                                for (size_t ci = 0; ci < nc; ++ci) ds.series[ci].values.push_back(nums[ci]);
                                for (size_t ci = nc; ci < ds.series.size(); ++ci) {
                                    ds.series[ci].values.push_back(ds.series[ci].values.empty() ? 0.0 : ds.series[ci].values.back());
                                }
                                ds.labels.push_back(std::to_string(total_received + 1));
                                note_sample_arrived(now_ms);
                            }
                        }
                    }
                }
            } else {
                /* Live animated demo telemetry */
                const double t = (double)live_demo_step++;
                char lb[16];
                std::snprintf(lb, sizeof(lb), "%02ds", live_demo_step % 100);
                ds.labels.push_back(lb);
                const double burst = ((live_demo_step % 23) == 0) ? 16.0 : 0.0;
                if (ds.series.size() >= 3) {
                    ds.series[0].values.push_back(22.0 + 7.5 * std::sin(t * 0.28) + 2.5 * std::cos(t * 0.71) + burst);
                    ds.series[1].values.push_back(41.0 + 9.0 * std::cos(t * 0.21) + 4.0 * std::sin(t * 0.53) + burst * 0.6);
                    ds.series[2].values.push_back(9.5  + 3.2 * std::sin(t * 0.34 + 1.1));
                    note_sample_arrived(now_ms);
                }
            }
        }

        /* Advance continuous smooth scroll head so existing points glide left to make room for next point */
        if (total_received > 0) {
            const double latest_id = (double)(total_received - 1);
            if (cfg.chart_live && smooth_scroll) {
                const double elapsed = std::max(0.0, (double)(now_ms - last_arrival_ms) / 1000.0);
                const double lead_room = std::min(0.95, elapsed / std::max(0.08, ema_sample_dt));
                const double target_head = latest_id + lead_room;
                if (scroll_head < latest_id - 4.0) scroll_head = latest_id;
                scroll_head += (target_head - scroll_head) * (1.0 - std::exp(-11.0 * (double)dt));
            } else {
                scroll_head = latest_id;
            }
        }

        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            ImGui_ImplSDL3_ProcessEvent(&event);
            if (event.type == SDL_EVENT_QUIT) {
                done = true;
            } else if (event.type == SDL_EVENT_KEY_DOWN) {
                const SDL_Keycode k = event.key.key;
                const SDL_Keymod mod = event.key.mod;
                if (k == SDLK_ESCAPE || k == SDLK_Q || k == SDLK_RETURN || k == SDLK_KP_ENTER) {
                    done = true;
                } else if (k == SDLK_1) {
                    chart_kind = 0;
                } else if (k == SDLK_2) {
                    chart_kind = 1;
                } else if (k == SDLK_3) {
                    chart_kind = 2;
                } else if (k == SDLK_4) {
                    chart_kind = 3;
                } else if (k == SDLK_M) {
                    smooth_scroll = !smooth_scroll;
                } else if (k == SDLK_P) {
                    show_latest_pt = !show_latest_pt;
                } else if (k == SDLK_T && (mod & SDL_KMOD_CTRL)) {
                    theme_idx = (theme_idx + 1) % kNumThemes;
                    theme = resolve_theme(kThemeNames[theme_idx]);
                    apply_base_style(ImGui::GetStyle(), theme);
                    toast_saved = false;
                    toast_ms = now_ms;
                } else if (k == SDLK_Y && (mod & SDL_KMOD_CTRL)) {
                    set_ui_style_index(g_ui_style_idx + 1);
                    toast_saved = false;
                    toast_ms = now_ms;
                } else if (k == SDLK_S && (mod & SDL_KMOD_CTRL)) {
                    if (persist_theme_to_env(kThemeNames[theme_idx])) {
                        toast_saved = true;
                        toast_ms = now_ms;
                    }
                }
            }
        }

        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        font = font_for_style(g_ui_style, g_era_fonts.sans ? g_era_fonts.sans : font);

        const ImGuiViewport *vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(vp->WorkPos);
        ImGui::SetNextWindowSize(vp->WorkSize);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::Begin("##sdlk_chart", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoBackground);
        ImGui::PopStyleVar(2);

        ImDrawList *dl = ImGui::GetWindowDrawList();
        ImVec2 cmin, cmax;
        compute_glass_card_bounds(vp->WorkPos, vp->WorkSize, cmin, cmax);

        const float pad_x = clampf((cmax.x - cmin.x) * 0.04f, 18.0f, 36.0f);
        const float pad_y = clampf((cmax.y - cmin.y) * 0.036f, 14.0f, 28.0f);
        const float ix0 = cmin.x + pad_x;
        const float ix1 = cmax.x - pad_x;
        const float iw  = std::max(120.0f, ix1 - ix0);
        float y = cmin.y + pad_y;

        /* Compute summary stats across primary series */
        double s_min = 0.0, s_max = 1.0, s_avg = 0.0, s_p95 = 0.0;
        double g_min = 0.0, g_max = 1.0;
        bool have_pts = (!ds.series.empty() && !ds.series[0].values.empty());
        if (have_pts) {
            const auto &v0 = ds.series[0].values;
            std::vector<double> sorted = v0;
            std::sort(sorted.begin(), sorted.end());
            s_min = sorted.front();
            s_max = sorted.back();
            double sum = 0.0;
            for (double v : v0) sum += v;
            s_avg = sum / (double)v0.size();
            s_p95 = sorted[(size_t)std::min(sorted.size() - 1, (size_t)std::floor((double)sorted.size() * 0.95))];
            g_min = s_min;
            g_max = s_max;
            for (const auto &ser : ds.series) {
                for (double v : ser.values) {
                    if (v < g_min) g_min = v;
                    if (v > g_max) g_max = v;
                }
            }
            if (chart_kind == 2 && g_min > 0.0) g_min = 0.0; /* Bars baseline at 0 */
            if (std::fabs(g_max - g_min) < 1e-9) { g_min -= 1.0; g_max += 1.0; }
        }

        /* Header: Title + Interactive Mode Tabs (Area/Line/Bar/Hist) */
        const float cdpi = clampf(font_size / 30.0f, 0.85f, 2.0f);
        const float h_sz = clampf(font_size * 0.96f, 18.0f * cdpi, 32.0f * cdpi);
        const float s_sz = clampf(font_size * 0.56f, 12.0f * cdpi, 17.0f * cdpi);
        const float mark_w = draw_styled_header_mark(dl, ix0, y, h_sz * 1.1f, theme);

        static const char *const kChartTabs[4] = { "Area", "Line", "Bar", "Hist" };
        float tabs_w = 0.0f;
        const float tab_sz = s_sz * 0.92f;
        const float tab_h = tab_sz * 1.52f;
        float tab_ws[4];
        for (int t = 0; t < 4; ++t) {
            tab_ws[t] = font->CalcTextSizeA(tab_sz, FLT_MAX, 0.0f, kChartTabs[t]).x + tab_sz * 1.15f;
            tabs_w += tab_ws[t] + 6.0f;
        }
        draw_text_ellipsis(dl, font, h_sz, ImVec2(ix0 + mark_w, y),
                           std::max(80.0f, iw - mark_w - (cfg.static_print ? 0.0f : tabs_w + 10.0f)),
                           u32(theme.text), cfg.question);
        if (!cfg.static_print) {
            float tx = ix1 - tabs_w + 6.0f;
            const float ty = y + (h_sz - tab_h) * 0.5f;
            for (int t = 0; t < 4; ++t) {
                ImGui::SetCursorScreenPos(ImVec2(tx, ty));
                char tid[24];
                std::snprintf(tid, sizeof(tid), "##ctab_%d", t);
                if (ImGui::InvisibleButton(tid, ImVec2(tab_ws[t], tab_h))) chart_kind = t;
                const bool act = (chart_kind == t);
                const ImVec4 act_bg = (g_ui_style == UiStyle::Scope) ? (theme.is_light ? rgb_hex(0x15803D) : rgb_hex(0x4ADE80))
                                      : ((g_ui_style == UiStyle::Lcars) ? rgb_hex(0xFF9900)
                                         : ((g_ui_style == UiStyle::Omarchy) ? (theme.is_light ? rgb_hex(0xD20F39) : rgb_hex(0xF7768E))
                                            : theme.accent));
                const ImVec4 tab_fg = (act && style_is_editorial(g_ui_style))
                                          ? theme.accent
                                          : (act ? theme.accent_text : theme.text_muted);
                draw_pill_badge(dl, font, tab_sz, ImVec2(tx, ty), kChartTabs[t],
                                act ? act_bg : with_alpha(theme.surface, 0.85f),
                                act ? act_bg : theme.border, tab_fg);
                if (act && style_is_editorial(g_ui_style)) {
                    dl->AddLine(ImVec2(tx + 4.0f, ty + tab_h - 1.0f), ImVec2(tx + tab_ws[t] - 4.0f, ty + tab_h - 1.0f),
                                u32(theme.accent), 2.0f);
                }
                tx += tab_ws[t] + 6.0f;
            }
        }
        y += h_sz + 6.0f;

        /* Subtitle + Stats Strip (min / avg / p95 / max + Trend Delta Pill) */
        char stat_line[180];
        std::string delta_txt;
        bool delta_pos = true;
        if (have_pts) {
            const auto &pv = ds.series[0].values;
            if (pv.size() >= 2 && std::fabs(pv.front()) > 1e-9) {
                const double pct = ((pv.back() - pv.front()) / std::fabs(pv.front())) * 100.0;
                delta_pos = (pct >= 0.0);
                char dbuf[32];
                std::snprintf(dbuf, sizeof(dbuf), "%s%.1f%%", pct >= 0.0 ? "+" : "", pct);
                delta_txt = dbuf;
            }
            std::snprintf(stat_line, sizeof(stat_line), "%s%smin %s · avg %s · p95 %s · max %s  (%zu pts)",
                          cfg.chart_live ? "LIVE · " : "",
                          cfg.subtitle.empty() ? "" : (cfg.subtitle + " · ").c_str(),
                          fmt_chart_num(s_min, cfg.unit).c_str(),
                          fmt_chart_num(s_avg, cfg.unit).c_str(),
                          fmt_chart_num(s_p95, cfg.unit).c_str(),
                          fmt_chart_num(s_max, cfg.unit).c_str(),
                          ds.labels.size());
        } else {
            std::snprintf(stat_line, sizeof(stat_line), "Waiting for streaming data...");
        }
        float stat_max_w = iw;
        if (!delta_txt.empty()) {
            const float dsz = s_sz * 0.88f;
            const float dw = font->CalcTextSizeA(dsz, FLT_MAX, 0.0f, delta_txt.c_str()).x + dsz * 1.35f;
            const ImVec4 dcol = delta_pos ? theme.ok : theme.err;
            draw_pill_badge(dl, font, dsz, ImVec2(ix1 - dw, y - 2.0f), delta_txt.c_str(),
                            with_alpha(dcol, 0.16f), with_alpha(dcol, 0.65f), dcol);
            stat_max_w = std::max(80.0f, iw - dw - 10.0f);
        }
        draw_text_ellipsis(dl, font, s_sz, ImVec2(ix0, y), stat_max_w, u32(theme.text_muted), stat_line);
        y += s_sz + 8.0f;

        /* Multi-series color legend chips */
        if (ds.series.size() > 1 && chart_kind != 3) {
            float lx = ix0;
            for (size_t si = 0; si < ds.series.size(); ++si) {
                const ImVec4 sc = chart_series_color(si, theme);
                const float lsz = s_sz * 0.90f;
                const ImVec2 ltsz = font->CalcTextSizeA(lsz, FLT_MAX, 0.0f, ds.series[si].name.c_str());
                if (lx + 18.0f + ltsz.x > ix1) break;
                dl->AddRectFilled(ImVec2(lx, y + (lsz - 8.0f) * 0.5f),
                                  ImVec2(lx + 10.0f, y + (lsz + 8.0f) * 0.5f),
                                  u32(sc), style_is_sharp(g_ui_style) ? 0.0f : 3.0f);
                dl->AddText(font, lsz, ImVec2(lx + 14.0f, y), u32(theme.text), ds.series[si].name.c_str());
                lx += 26.0f + ltsz.x;
            }
            y += s_sz + 8.0f;
        }

        /* Plot Well */
        const float foot_h = cfg.static_print ? 4.0f : clampf(font_size * 1.15f, 26.0f * cdpi, 34.0f * cdpi);
        const ImVec2 w0(ix0, y);
        const ImVec2 w1(ix1, std::max(y + 120.0f, cmax.y - pad_y - foot_h - 8.0f * cdpi));
        draw_styled_well(dl, w0, w1, theme, true);

        /* Inner plot margins for Y ticks & X labels */
        const float tick_sz = clampf(font_size * 0.48f, 11.0f * cdpi, 14.0f * cdpi);
        const float y_axis_w = clampf(iw * 0.09f, 54.0f * cdpi, 88.0f * cdpi);
        const float x_axis_h = tick_sz * 1.85f;
        const ImVec2 p0(w0.x + y_axis_w, w0.y + 16.0f);
        const ImVec2 p1(w1.x - 18.0f, w1.y - x_axis_h - 8.0f);
        const float pw = std::max(40.0f, p1.x - p0.x);
        const float ph = std::max(40.0f, p1.y - p0.y);

        const ImVec2 mouse = ImGui::GetIO().MousePos;
        const bool hover_plot = (!cfg.static_print &&
                                 mouse.x >= p0.x && mouse.x <= p1.x &&
                                 mouse.y >= p0.y && mouse.y <= p1.y);

        if (have_pts && chart_kind != 3) {
            /* Horizontal gridlines + Y-axis labels (smoothly damped in live smooth mode!) */
            const double target_y_lo = g_min - (chart_kind == 2 ? 0.0 : (g_max - g_min) * 0.08);
            const double target_y_hi = g_max + (g_max - g_min) * 0.12;
            if (!have_anim_y || !cfg.chart_live || !smooth_scroll) {
                anim_y_lo = target_y_lo;
                anim_y_hi = target_y_hi;
                have_anim_y = true;
            } else {
                const double k_y = 1.0 - std::exp(-7.5 * (double)dt);
                anim_y_lo += (target_y_lo - anim_y_lo) * k_y;
                anim_y_hi += (target_y_hi - anim_y_hi) * k_y;
                const double snap_span = std::max(1e-9, target_y_hi - target_y_lo);
                const double px_tol = snap_span * (0.35 / std::max(40.0, (double)ph));
                if (std::fabs(target_y_lo - anim_y_lo) <= px_tol) anim_y_lo = target_y_lo;
                if (std::fabs(target_y_hi - anim_y_hi) <= px_tol) anim_y_hi = target_y_hi;
            }
            const double y_lo = anim_y_lo;
            const double y_hi = anim_y_hi;
            const double y_span = std::max(1e-9, y_hi - y_lo);
            const int ngrid = 4;
            for (int g = 0; g <= ngrid; ++g) {
                const float frac = (float)g / (float)ngrid;
                const float gy = p1.y - frac * ph;
                const double val = y_lo + (double)frac * y_span;
                dl->AddLine(ImVec2(p0.x, gy), ImVec2(p1.x, gy),
                            u32(with_alpha(theme.border, g == 0 ? 0.72f : 0.32f)), g == 0 ? 1.2f : 1.0f);
                const std::string lbl = fmt_chart_num(val, cfg.unit);
                const ImVec2 tsz = font->CalcTextSizeA(tick_sz, FLT_MAX, 0.0f, lbl.c_str());
                dl->AddText(font, tick_sz, ImVec2(p0.x - 8.0f - tsz.x, gy - tsz.y * 0.5f),
                            u32(theme.text_muted), lbl.c_str());
            }

            const size_t n = ds.labels.size();
            auto map_y = [&](double v) -> float {
                return p1.y - (float)((v - y_lo) / y_span) * ph;
            };

            /* Subtle dashed mean (avg) reference line */
            if (!cfg.chart_live && ds.series[0].values.size() >= 3) {
                const float avg_y = clampf(map_y(s_avg), p0.y + 4.0f, p1.y - 4.0f);
                const ImU32 avg_col = u32(with_alpha(theme.accent2, 0.50f));
                for (float dx_d = p0.x; dx_d < p1.x - 42.0f; dx_d += 10.0f) {
                    dl->AddLine(ImVec2(dx_d, avg_y), ImVec2(std::min(dx_d + 5.0f, p1.x - 42.0f), avg_y), avg_col, 1.1f);
                }
                const std::string avg_lbl = "avg";
                const ImVec2 asz = font->CalcTextSizeA(tick_sz * 0.88f, FLT_MAX, 0.0f, avg_lbl.c_str());
                dl->AddText(font, tick_sz * 0.88f, ImVec2(p1.x - asz.x - 4.0f, avg_y - asz.y * 0.5f),
                            u32(with_alpha(theme.accent2, 0.85f)), avg_lbl.c_str());
            }

            if (chart_kind == 2) {
                /* --- BAR CHART --- */
                const size_t ns = ds.series.size();
                const float grp_w = pw / (float)std::max((size_t)1, n);
                const float pad_g = clampf(grp_w * 0.16f, 2.0f, 12.0f);
                const float bw = std::max(3.0f, (grp_w - pad_g * 2.0f) / (float)ns);
                int hov_i = -1;
                for (size_t i = 0; i < n; ++i) {
                    const float gx0 = p0.x + (float)i * grp_w + pad_g;
                    const bool is_h = hover_plot && mouse.x >= (p0.x + (float)i * grp_w) && mouse.x < (p0.x + (float)(i + 1) * grp_w);
                    if (is_h) hov_i = (int)i;
                    for (size_t si = 0; si < ns; ++si) {
                        if (i >= ds.series[si].values.size()) continue;
                        const double v = ds.series[si].values[i];
                        const float bx0 = gx0 + (float)si * bw;
                        const float bx1 = bx0 + std::max(2.0f, bw - (ns > 1 ? 2.0f : 0.0f));
                        const float by0 = clampf(map_y(v), p0.y, p1.y);
                        const ImVec4 col = is_h ? lerp_col(chart_series_color(si, theme), rgb_hex(0xFFFFFF), 0.16f)
                                                : chart_series_color(si, theme);
                        const float br = style_is_sharp(g_ui_style) ? 0.0f : clampf(bw * 0.18f, 2.0f, 6.0f);
                        if (g_ui_style == UiStyle::Brutal) {
                            dl->AddRectFilled(ImVec2(bx0 + 3.0f, by0 + 3.0f), ImVec2(bx1 + 3.0f, p1.y), IM_COL32(0, 0, 0, 230), 0.0f);
                            dl->AddRectFilled(ImVec2(bx0, by0), ImVec2(bx1, p1.y), u32(col), 0.0f);
                            dl->AddRect(ImVec2(bx0, by0), ImVec2(bx1, p1.y), IM_COL32(0, 0, 0, 255), 0.0f, 0, 2.0f);
                        } else if (g_ui_style == UiStyle::Omarchy) {
                            dl->AddRectFilledMultiColor(ImVec2(bx0, by0), ImVec2(bx1, p1.y),
                                                        u32(rgb_hex(0xF7768E)), u32(rgb_hex(0xF7768E)),
                                                        u32(rgb_hex(0xBB9AF7)), u32(rgb_hex(0xBB9AF7)));
                        } else if (style_is_beveled(g_ui_style)) {
                            dl->AddRectFilled(ImVec2(bx0, by0), ImVec2(bx1, p1.y), u32(col), 0.0f);
                            draw_bevel_3d(dl, ImVec2(bx0, by0), ImVec2(bx1, p1.y), true, theme.is_light, 1.5f);
                        } else if (g_ui_style == UiStyle::Eink || g_ui_style == UiStyle::Gem) {
                            dl->AddRectFilled(ImVec2(bx0, by0), ImVec2(bx1, p1.y), u32(col), 0.0f);
                            draw_stipple_rect(dl, ImVec2(bx0, by0), ImVec2(bx1, p1.y),
                                              IM_COL32(255, 255, 255, 55), 5.0f, 2.0f);
                            dl->AddRect(ImVec2(bx0, by0), ImVec2(bx1, p1.y),
                                        theme.is_light ? IM_COL32(0, 0, 0, 255) : IM_COL32(236, 240, 246, 255), 0.0f, 0, 1.4f);
                        } else {
                            const ImVec4 top_c = lerp_col(col, rgb_hex(0xFFFFFF), 0.14f);
                            const ImVec4 bot_c = with_alpha(col, 0.72f);
                            dl->AddRectFilledMultiColor(ImVec2(bx0, by0), ImVec2(bx1, p1.y),
                                                        u32(top_c), u32(top_c), u32(bot_c), u32(bot_c));
                            dl->AddLine(ImVec2(bx0, by0 + 1.0f), ImVec2(bx1, by0 + 1.0f),
                                        u32(lerp_col(col, rgb_hex(0xFFFFFF), 0.35f)), 2.0f);
                            (void)br;
                        }
                        /* Direct value label on sparse bar charts */
                        if (n <= 12 && ns == 1 && (by0 - p0.y) > tick_sz + 4.0f) {
                            const std::string vs = fmt_chart_num(v, cfg.unit);
                            const ImVec2 vsz = font->CalcTextSizeA(tick_sz, FLT_MAX, 0.0f, vs.c_str());
                            dl->AddText(font, tick_sz, ImVec2((bx0 + bx1 - vsz.x) * 0.5f, by0 - vsz.y - 3.0f),
                                        u32(theme.text), vs.c_str());
                        }
                    }
                }
                /* X labels */
                const size_t step = std::max((size_t)1, n / 8);
                for (size_t i = 0; i < n; i += step) {
                    const float cx = p0.x + ((float)i + 0.5f) * grp_w;
                    const std::string lb = sanitize_display_text(ds.labels[i]);
                    const ImVec2 lsz = font->CalcTextSizeA(tick_sz, FLT_MAX, 0.0f, lb.c_str());
                    draw_text_ellipsis(dl, font, tick_sz, ImVec2(cx - std::min(lsz.x, grp_w * (float)step) * 0.5f, p1.y + 6.0f),
                                       grp_w * (float)step - 4.0f, u32(theme.text_muted), lb);
                }
                if (hov_i >= 0) {
                    char tip[128];
                    std::snprintf(tip, sizeof(tip), "%s: %s", ds.labels[(size_t)hov_i].c_str(),
                                  fmt_chart_num(ds.series[0].values[(size_t)hov_i], cfg.unit).c_str());
                    const float tx = clampf(mouse.x + 12.0f, p0.x + 4.0f, p1.x - 160.0f);
                    const float ty = clampf(mouse.y - 34.0f, p0.y + 4.0f, p1.y - 36.0f);
                    draw_pill_badge(dl, font, tick_sz * 1.05f, ImVec2(tx, ty), tip,
                                    with_alpha(theme.surface_active, 0.96f), theme.accent, theme.text);
                }
            } else {
                /* --- AREA & MULTI-SERIES LINE CHART --- */
                const bool use_conveyor = (cfg.chart_live && smooth_scroll);
                const float live_right_pad = (use_conveyor && show_latest_pt) ? 74.0f : (use_conveyor ? 12.0f : 0.0f);
                const float plot_right = std::floor(std::max(p0.x + 40.0f, p1.x - live_right_pad));
                const float eff_pw = std::max(40.0f, plot_right - p0.x);
                const int slot_dx_i = std::max(4, (int)std::round(eff_pw / (float)std::max((size_t)8, win_slots - 1)));
                /* On Retina/wide panes (>=1000px plot), step in 4px (=2pt) quanta so single-frame
                 * disjoint-strip a=c stays within strip budget even under 10 MB terminal storage caps. */
                const int64_t px_quantum = (eff_pw >= 1000.0f) ? 4 : 1;
                const int64_t raw_scroll_px = (int64_t)std::floor(scroll_head * (double)slot_dx_i);
                const int64_t scroll_px = (raw_scroll_px / px_quantum) * px_quantum;
                auto map_x = [&](size_t i) -> float {
                    if (use_conveyor) {
                        const int64_t sid = (int64_t)(base_sample_id + i);
                        return plot_right - (float)(scroll_px - sid * (int64_t)slot_dx_i);
                    }
                    if (n <= 1) return p0.x + pw * 0.5f;
                    return p0.x + ((float)i / (float)(n - 1)) * pw;
                };
                /* Progressive "electron beam" tip reveal + arrival shockwave timing */
                const float arrival_age = std::max(0.0f, (float)(now_ms - last_arrival_ms) / 1000.0f);
                const float tip_dur = clampf((float)(ema_sample_dt * 0.58), 0.14f, 0.42f);
                const float raw_u = use_conveyor ? clampf(arrival_age / tip_dur, 0.0f, 1.0f) : 1.0f;
                const float inv_u = 1.0f - raw_u;
                const float tip_u = 1.0f - inv_u * inv_u * inv_u; /* easeOutCubic */

                dl->PushClipRect(ImVec2(std::floor(p0.x), std::floor(p0.y) - 10.0f),
                                 ImVec2(std::ceil(p1.x) + 8.0f, std::ceil(p1.y) + 10.0f), true);
                for (size_t si = 0; si < ds.series.size(); ++si) {
                    const auto &vals = ds.series[si].values;
                    if (vals.empty()) continue;
                    const ImVec4 col = chart_series_color(si, theme);
                    if (vals.size() == 1) {
                        const ImVec2 pt(map_x(0), clampf(map_y(vals[0]), p0.y, p1.y));
                        const float pulse = 0.5f + 0.5f * std::sin(now_sec * 5.0f);
                        dl->AddCircleFilled(pt, 8.0f + pulse * 4.0f, u32(with_alpha(col, 0.22f)), 20);
                        dl->AddCircleFilled(pt, 4.5f, u32(col), 20);
                        continue;
                    }
                    std::vector<ImVec2> ctrl;
                    ctrl.reserve(vals.size());
                    for (size_t i = 0; i < vals.size(); ++i) {
                        ctrl.push_back(ImVec2(map_x(i), clampf(map_y(vals[i]), p0.y, p1.y)));
                    }
                    std::vector<ImVec2> pts;
                    if (smooth_scroll) {
                        build_monotone_spline(ctrl, tip_u, p0.y, p1.y, pts);
                    } else {
                        pts = ctrl;
                    }
                    /* Area fill under primary series (sweeps smoothly right beneath the moving beam tip!) */
                    if (chart_kind == 0 && pts.size() >= 2) {
                        const ImU32 top_c = u32(with_alpha(col, si == 0 ? 0.30f : 0.14f));
                        const ImU32 bot_c = u32(with_alpha(col, 0.02f));
                        const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
                        for (size_t i = 0; i + 1 < pts.size(); ++i) {
                            ImVec2 q0 = pts[i], q1 = pts[i + 1];
                            ImVec2 b1(q1.x, p1.y), b0(q0.x, p1.y);
                            dl->PrimReserve(6, 4);
                            const ImDrawIdx idx0 = (ImDrawIdx)dl->_VtxCurrentIdx;
                            dl->PrimWriteVtx(q0, uv, top_c);
                            dl->PrimWriteVtx(q1, uv, top_c);
                            dl->PrimWriteVtx(b1, uv, bot_c);
                            dl->PrimWriteVtx(b0, uv, bot_c);
                            dl->PrimWriteIdx(idx0 + 0); dl->PrimWriteIdx(idx0 + 1); dl->PrimWriteIdx(idx0 + 2);
                            dl->PrimWriteIdx(idx0 + 0); dl->PrimWriteIdx(idx0 + 2); dl->PrimWriteIdx(idx0 + 3);
                        }
                    }
                    /* Phosphor / HUD outer glow trace */
                    if (g_ui_style == UiStyle::Scope || g_ui_style == UiStyle::Neon || g_ui_style == UiStyle::Omarchy) {
                        dl->AddPolyline(pts.data(), (int)pts.size(), u32(with_alpha(col, 0.28f)), ImDrawFlags_None, 6.0f);
                    }
                    dl->AddPolyline(pts.data(), (int)pts.size(), u32(col), ImDrawFlags_None, 2.4f);

                    /* "Hot-Tip" CRT phosphor comet trail along the newest ~12 spline vertices */
                    if (use_conveyor && pts.size() >= 4) {
                        const size_t tail_len = std::min((size_t)12, pts.size() - 1);
                        const size_t start_k = pts.size() - 1 - tail_len;
                        const ImVec4 hot = lerp_col(col, rgb_hex(0xFFFFFF), theme.is_light ? 0.25f : 0.62f);
                        for (size_t k = start_k; k + 1 < pts.size(); ++k) {
                            const float frac = (float)(k - start_k + 1) / (float)tail_len;
                            dl->AddLine(pts[k], pts[k + 1], u32(with_alpha(hot, frac * frac * 0.72f)), 2.2f + frac * 1.4f);
                        }
                    }

                    if (!smooth_scroll && ctrl.size() <= 32) {
                        for (const auto &pt : ctrl) {
                            dl->AddCircleFilled(pt, 3.2f, u32(col), 12);
                        }
                    }
                    /* Pulsing latest incoming data point beacon + arrival ripple + TradingView rolling price tag */
                    if (show_latest_pt && !pts.empty() && (cfg.chart_live || si == 0)) {
                        const ImVec2 tip = pts.back();
                        /* Expanding arrival sonar ripple when a fresh point lands */
                        if (use_conveyor && arrival_age < 0.50f) {
                            const float ru = arrival_age / 0.50f;
                            const float r_ease = 1.0f - (1.0f - ru) * (1.0f - ru);
                            const float ring_r = 5.0f + r_ease * 20.0f;
                            const float ring_a = (1.0f - ru) * (1.0f - ru) * 0.68f;
                            dl->AddCircle(tip, ring_r, u32(with_alpha(col, ring_a)), 24, 1.8f);
                        }
                        const float pulse = 0.5f + 0.5f * std::sin(now_sec * 5.2f + (float)si);
                        dl->AddCircleFilled(tip, 7.0f + pulse * 3.5f, u32(with_alpha(col, 0.26f)), 20);
                        dl->AddCircleFilled(tip, 4.4f, u32(col), 18);
                        dl->AddCircleFilled(tip, 1.9f, IM_COL32(255, 255, 255, theme.is_light ? 210 : 235), 14);
                        if (si == 0 && tip.x <= p1.x - 10.0f) {
                            /* Smoothly rolling numeric readout (TradingView / Bloomberg live edge tag) */
                            const double tgt_v = vals.back();
                            if (!have_disp_val || !use_conveyor) {
                                disp_latest_val = tgt_v;
                                have_disp_val = true;
                            } else {
                                disp_latest_val += (tgt_v - disp_latest_val) * (1.0 - std::exp(-12.0 * (double)dt));
                                if (std::fabs(tgt_v - disp_latest_val) <= std::max(1e-6, std::fabs(tgt_v) * 0.002)) {
                                    disp_latest_val = tgt_v;
                                }
                            }
                            const std::string lval = fmt_chart_num(disp_latest_val, cfg.unit);
                            const float bsz = tick_sz * 1.02f;
                            const float bh = bsz * 1.48f;
                            const float bw_tag = font->CalcTextSizeA(bsz, FLT_MAX, 0.0f, lval.c_str()).x + bsz * 1.25f;
                            const float bx = use_conveyor ? std::max(tip.x + 12.0f, p1.x - bw_tag - 2.0f)
                                                          : std::min(p1.x - bw_tag, tip.x + 10.0f);
                            const float by = clampf(tip.y - bh * 0.5f, p0.y + 2.0f, p1.y - bh - 2.0f);
                            /* Faint dashed horizontal reference leader from tip to right-edge tag */
                            if (bx > tip.x + 10.0f) {
                                for (float dx_l = tip.x + 7.0f; dx_l < bx - 3.0f; dx_l += 6.0f) {
                                    dl->AddLine(ImVec2(dx_l, tip.y), ImVec2(std::min(bx - 3.0f, dx_l + 3.0f), tip.y),
                                                u32(with_alpha(col, 0.45f)), 1.0f);
                                }
                            }
                            draw_pill_badge(dl, font, bsz, ImVec2(bx, by), lval.c_str(),
                                            with_alpha(theme.surface_active, 0.96f), col, theme.text);
                        }
                    }
                }
                dl->PopClipRect();
                /* X-axis ticks (anchored to sample IDs in conveyor mode so labels glide with integer dx) */
                if (use_conveyor) {
                    const size_t x_stride = std::max((size_t)2, win_slots / 5);
                    dl->PushClipRect(ImVec2(std::floor(p0.x), std::floor(p1.y)),
                                     ImVec2(std::ceil(plot_right) + 4.0f, std::ceil(p1.y + x_axis_h + 4.0f)), true);
                    for (size_t i = 0; i < n; ++i) {
                        const size_t sid = base_sample_id + i;
                        if ((sid % x_stride) != 0) continue;
                        const float tx = map_x(i);
                        if (tx < p0.x - 24.0f || tx > plot_right + 24.0f) continue;
                        const std::string lb = sanitize_display_text(ds.labels[i]);
                        const ImVec2 lsz = font->CalcTextSizeA(tick_sz, FLT_MAX, 0.0f, lb.c_str());
                        dl->AddText(font, tick_sz, ImVec2(std::floor(tx - lsz.x * 0.5f), std::floor(p1.y + 6.0f)),
                                    u32(theme.text_muted), lb.c_str());
                    }
                    dl->PopClipRect();
                } else {
                    const int nx = std::min((int)n, 6);
                    for (int t = 0; t < nx; ++t) {
                        const size_t idx = (nx <= 1) ? 0 : (size_t)((t * (int)(n - 1)) / (nx - 1));
                        const float tx = map_x(idx);
                        if (tx < p0.x - 4.0f || tx > p1.x + 4.0f) continue;
                        const std::string lb = sanitize_display_text(ds.labels[idx]);
                        const ImVec2 lsz = font->CalcTextSizeA(tick_sz, FLT_MAX, 0.0f, lb.c_str());
                        dl->AddText(font, tick_sz, ImVec2(clampf(tx - lsz.x * 0.5f, p0.x, p1.x - lsz.x), p1.y + 6.0f),
                                    u32(theme.text_muted), lb.c_str());
                    }
                }
                /* Interactive Hover Crosshair + Live Readout Tooltip */
                if (hover_plot && n >= 2) {
                    size_t hi = 0;
                    float best_dx = FLT_MAX;
                    for (size_t i = 0; i < n; ++i) {
                        const float dx = std::fabs(map_x(i) - mouse.x);
                        if (dx < best_dx) { best_dx = dx; hi = i; }
                    }
                    const float hx = map_x(hi);
                    if (hx >= p0.x && hx <= p1.x) {
                        dl->AddLine(ImVec2(hx, p0.y), ImVec2(hx, p1.y), u32(with_alpha(theme.accent, 0.72f)), 1.2f);
                        std::string tip = ds.labels[hi];
                        for (size_t si = 0; si < ds.series.size(); ++si) {
                            if (hi >= ds.series[si].values.size()) continue;
                            const double v = ds.series[si].values[hi];
                            const float hy = clampf(map_y(v), p0.y, p1.y);
                            const ImVec4 sc = chart_series_color(si, theme);
                            dl->AddCircleFilled(ImVec2(hx, hy), 5.0f, u32(sc), 16);
                            dl->AddCircle(ImVec2(hx, hy), 5.0f, u32(theme.card_bg), 16, 1.5f);
                            tip += " · " + (ds.series.size() > 1 ? (ds.series[si].name + "=") : "") + fmt_chart_num(v, cfg.unit);
                        }
                        const float tw_est = font->CalcTextSizeA(tick_sz, FLT_MAX, 0.0f, tip.c_str()).x + 24.0f;
                        const float tx = (hx + 12.0f + tw_est < p1.x) ? (hx + 12.0f) : std::max(p0.x + 4.0f, hx - 12.0f - tw_est);
                        draw_pill_badge(dl, font, tick_sz, ImVec2(tx, p0.y + 6.0f), tip.c_str(),
                                        with_alpha(theme.surface_active, 0.96f), theme.accent, theme.text);
                    }
                }
            }
        } else if (have_pts && chart_kind == 3) {
            /* --- HISTOGRAM + P50 / P95 MARKERS --- */
            const auto &v0 = ds.series[0].values;
            const int nbins = (int)clampf(std::sqrt((float)v0.size()) * 1.4f, 6.0f, 18.0f);
            std::vector<int> bins((size_t)nbins, 0);
            const double span = std::max(1e-9, s_max - s_min);
            int max_b = 1;
            for (double v : v0) {
                int bi = (int)std::floor(((v - s_min) / span) * (double)nbins);
                if (bi < 0) bi = 0;
                if (bi >= nbins) bi = nbins - 1;
                if (++bins[(size_t)bi] > max_b) max_b = bins[(size_t)bi];
            }
            const float bw = pw / (float)nbins;
            const ImVec4 bcol = chart_series_color(0, theme);
            for (int b = 0; b < nbins; ++b) {
                const float x0 = p0.x + (float)b * bw + 2.0f;
                const float x1 = p0.x + (float)(b + 1) * bw - 2.0f;
                const float bh = ((float)bins[(size_t)b] / (float)max_b) * (ph - 10.0f);
                const float y0 = p1.y - bh;
                const ImVec4 h_top = lerp_col(bcol, rgb_hex(0xFFFFFF), 0.12f);
                const ImVec4 h_bot = with_alpha(bcol, 0.68f);
                dl->AddRectFilledMultiColor(ImVec2(x0, y0), ImVec2(x1, p1.y),
                                            u32(h_top), u32(h_top), u32(h_bot), u32(h_bot));
                if (bh >= 3.0f) {
                    dl->AddLine(ImVec2(x0, y0 + 1.0f), ImVec2(x1, y0 + 1.0f),
                                u32(lerp_col(bcol, rgb_hex(0xFFFFFF), 0.35f)), 2.0f);
                }
                if (bins[(size_t)b] > 0 && bw >= 22.0f) {
                    char cb[16];
                    std::snprintf(cb, sizeof(cb), "%d", bins[(size_t)b]);
                    const ImVec2 csz = font->CalcTextSizeA(tick_sz, FLT_MAX, 0.0f, cb);
                    dl->AddText(font, tick_sz, ImVec2((x0 + x1 - csz.x) * 0.5f, y0 - csz.y - 2.0f),
                                u32(theme.text_muted), cb);
                }
            }
            dl->AddLine(ImVec2(p0.x, p1.y), ImVec2(p1.x, p1.y), u32(theme.border), 1.2f);
            /* p50 median + p95 tail vertical markers */
            {
                std::vector<double> hs = v0;
                std::sort(hs.begin(), hs.end());
                const double s_p50 = hs[hs.size() / 2];
                const float p50x = p0.x + (float)((s_p50 - s_min) / span) * pw;
                for (float dy_d = p0.y; dy_d < p1.y; dy_d += 8.0f) {
                    dl->AddLine(ImVec2(p50x, dy_d), ImVec2(p50x, std::min(dy_d + 4.0f, p1.y)),
                                u32(with_alpha(theme.accent2, 0.85f)), 1.4f);
                }
                const ImVec2 p50sz = font->CalcTextSizeA(tick_sz, FLT_MAX, 0.0f, "p50");
                const float p50lx = (p50x + 5.0f + p50sz.x <= p1.x) ? (p50x + 5.0f) : std::max(p0.x, p50x - 5.0f - p50sz.x);
                dl->AddText(font, tick_sz, ImVec2(p50lx, p0.y), u32(theme.accent2), "p50");
            }
            const float p95x = p0.x + (float)((s_p95 - s_min) / span) * pw;
            dl->AddLine(ImVec2(p95x, p0.y), ImVec2(p95x, p1.y), u32(theme.warn), 1.6f);
            {
                const ImVec2 p95sz = font->CalcTextSizeA(tick_sz, FLT_MAX, 0.0f, "p95");
                const float p95lx = (p95x + 5.0f + p95sz.x <= p1.x) ? (p95x + 5.0f) : std::max(p0.x, p95x - 5.0f - p95sz.x);
                dl->AddText(font, tick_sz, ImVec2(p95lx, p0.y), u32(theme.warn), "p95");
            }
            dl->AddText(font, tick_sz, ImVec2(p0.x, p1.y + 6.0f), u32(theme.text_muted),
                        fmt_chart_num(s_min, cfg.unit).c_str());
            const std::string mx_s = fmt_chart_num(s_max, cfg.unit);
            const ImVec2 msz = font->CalcTextSizeA(tick_sz, FLT_MAX, 0.0f, mx_s.c_str());
            dl->AddText(font, tick_sz, ImVec2(p1.x - msz.x, p1.y + 6.0f), u32(theme.text_muted), mx_s.c_str());
        }

        /* Footer legend */
        if (!cfg.static_print) {
            const float fy = cmax.y - pad_y * 0.65f - foot_h;
            const float hsz = clampf(font_size * 0.54f, 11.0f * cdpi, 15.0f * cdpi);
            const float kh = hsz * 1.42f;
            const float ky = fy + (foot_h - kh) * 0.5f;
            const float ly = fy + (foot_h - hsz) * 0.5f;
            float lx = ix0;
            auto leg = [&](const char *ktxt, const char *dtxt) {
                const float kw = std::max(kh, font->CalcTextSizeA(hsz, FLT_MAX, 0.0f, ktxt).x + hsz * 0.84f);
                const ImVec2 dsz = font->CalcTextSizeA(hsz, FLT_MAX, 0.0f, dtxt);
                if (lx + kw + dsz.x + 18.0f > ix1) return;
                lx += draw_keycap(dl, font, hsz, ImVec2(lx, ky), ktxt, theme) + 6.0f;
                dl->AddText(font, hsz, ImVec2(lx, ly), u32(theme.text_muted), dtxt);
                lx += dsz.x + 16.0f;
            };
            leg("1-4", "Chart");
            if (cfg.chart_live) {
                leg("M", smooth_scroll ? "Smooth:ON" : "Smooth:OFF");
                leg("P", show_latest_pt ? "Lead:ON" : "Lead:OFF");
            }
            leg("^Y", "Style");
            leg("^T", "Theme");
            leg("Esc", "Quit");
        }

        draw_theme_toast(dl, font, font_size, cmin, cmax, theme, theme_idx, now_ms, toast_ms, toast_saved);

        ImGui::End();
        ImGui::Render();

        int cur_w = 0, cur_h = 0;
        SDL_GetWindowSizeInPixels(window, &cur_w, &cur_h);
        if (!glass_cache.blit(renderer, theme, theme_idx, cur_w, cur_h)) {
            SDL_SetRenderDrawColor(renderer, 12, 15, 27, 255);
            SDL_RenderClear(renderer);
        }
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
        SDL_RenderPresent(renderer);

        if (cfg.static_print) {
            if (++static_frames >= 2) done = true;
        } else {
            SDL_Delay(16);
        }
    }

    return 0;
}
