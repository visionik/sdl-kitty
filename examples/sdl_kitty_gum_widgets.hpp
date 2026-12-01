/*
 * sdl_kitty_gum_widgets.hpp — Full Retina Gum Widget Suite:
 *   - run_file_mode()   (`sdlk file` / `sdlk gum file`)
 *   - run_table_mode()  (`sdlk table` / `sdlk gum table`)
 *   - run_write_mode()  (`sdlk write` / `sdlk gum write`)
 *   - run_pager_mode()  (`sdlk pager` / `sdlk gum pager`)
 *   - run_render_mode() (`sdlk gum format` / `style` / `join` inline Retina cards)
 *
 * Included inside the anonymous namespace of examples/sdl_kitty_ask.cpp so all
 * widgets share GlassFrameCache, PreviewCache, wait_for_input_ms, fuzzy_match,
 * themes, keycaps, pills, and live Ctrl+T / Ctrl+S theme persistence.
 */

static std::string read_entire_file(const std::string &path, size_t max_bytes = 2 * 1024 * 1024)
{
    std::string out;
    FILE *fp = path.empty() ? nullptr : std::fopen(path.c_str(), "rb");
    if (!fp) return out;
    char buf[4096];
    size_t n = 0;
    while (out.size() < max_bytes && (n = std::fread(buf, 1, sizeof(buf), fp)) > 0) {
        const size_t take = std::min(n, max_bytes - out.size());
        out.append(buf, take);
    }
    std::fclose(fp);
    return out;
}

static std::string format_human_size(off_t bytes)
{
    char buf[32];
    if (bytes < 1024) {
        std::snprintf(buf, sizeof(buf), "%lld B", (long long)bytes);
    } else if (bytes < 1024 * 1024) {
        std::snprintf(buf, sizeof(buf), "%.1f KB", (double)bytes / 1024.0);
    } else if (bytes < 1024LL * 1024 * 1024) {
        std::snprintf(buf, sizeof(buf), "%.1f MB", (double)bytes / (1024.0 * 1024.0));
    } else {
        std::snprintf(buf, sizeof(buf), "%.1f GB", (double)bytes / (1024.0 * 1024.0 * 1024.0));
    }
    return std::string(buf);
}

static std::string shorten_home_path(const std::string &path)
{
    const char *home = std::getenv("HOME");
    if (home && home[0]) {
        const size_t hlen = std::strlen(home);
        if (path.size() >= hlen && path.compare(0, hlen, home) == 0 &&
            (path.size() == hlen || path[hlen] == '/')) {
            return "~" + path.substr(hlen);
        }
    }
    return path;
}

static std::string lower_ext(const std::string &name)
{
    const size_t dot = name.rfind('.');
    if (dot == std::string::npos || dot + 1 >= name.size()) return "";
    std::string ext = name.substr(dot + 1);
    for (char &c : ext) c = (char)std::tolower((unsigned char)c);
    return ext;
}

static bool is_image_ext(const std::string &ext)
{
    return ext == "png" || ext == "bmp";
}

static bool is_code_ext(const std::string &ext)
{
    return ext == "c" || ext == "cc" || ext == "cpp" || ext == "cxx" || ext == "h" ||
           ext == "hpp" || ext == "py" || ext == "sh" || ext == "zsh" || ext == "bash" ||
           ext == "js" || ext == "ts" || ext == "tsx" || ext == "jsx" || ext == "rs" ||
           ext == "go" || ext == "swift" || ext == "rb" || ext == "sql" ||
           ext == "md" || ext == "json" || ext == "toml" || ext == "yaml" ||
           ext == "yml" || ext == "cmake" || ext == "lua" || ext == "css" || ext == "html";
}

/* -------------------------------------------------------------------------
 * Zero-Dependency Multi-Language Syntax Highlighter & Rich Markdown Inline
 * ------------------------------------------------------------------------- */

static bool is_ident_start(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static bool is_ident_char(char c)
{
    return is_ident_start(c) || (c >= '0' && c <= '9');
}

static bool is_syntax_keyword(const char *s, size_t len)
{
    static const char *const kWords[] = {
        "if", "else", "elif", "for", "while", "do", "done", "then", "fi", "esac",
        "switch", "case", "default", "break", "continue", "return", "yield",
        "func", "function", "fn", "def", "class", "struct", "enum", "union",
        "trait", "impl", "interface", "protocol", "extension", "type", "typedef",
        "const", "constexpr", "let", "var", "mut", "static", "inline", "extern",
        "pub", "public", "private", "protected", "internal", "local", "export",
        "import", "from", "as", "package", "module", "namespace", "using",
        "template", "typename", "auto", "void", "bool", "int", "float", "double",
        "char", "size_t", "uint8_t", "uint32_t", "uint64_t", "int32_t", "int64_t",
        "true", "false", "null", "nullptr", "nil", "None", "True", "False",
        "self", "Self", "this", "super", "new", "delete", "sizeof", "match",
        "async", "await", "try", "catch", "throw", "throws", "defer", "guard",
        "in", "not", "and", "or", "is", "lambda", "with", "pass", "raise",
        "SELECT", "FROM", "WHERE", "JOIN", "ORDER", "GROUP", "BY", "LIMIT",
        "INSERT", "UPDATE", "DELETE", "CREATE", "TABLE", "VALUES", "AND", "OR"
    };
    for (const char *kw : kWords) {
        if (std::strlen(kw) == len && std::memcmp(s, kw, len) == 0) return true;
    }
    return false;
}

static void draw_syntax_line(ImDrawList *dl, ImFont *font, float sz,
                             ImVec2 pos, float max_w,
                             const std::string &line, const AskTheme &theme)
{
    if (line.empty() || max_w <= 8.0f) return;
    const float x_limit = pos.x + max_w;
    float x = pos.x;
    const char *p = line.c_str();
    const size_t n = line.size();

    auto emit = [&](const char *seg, size_t len, ImVec4 col) -> bool {
        if (len == 0 || x >= x_limit) return false;
        const ImVec2 tsz = font->CalcTextSizeA(sz, FLT_MAX, 0.0f, seg, seg + len);
        if (x + tsz.x <= x_limit) {
            dl->AddText(font, sz, ImVec2(x, pos.y), u32(col), seg, seg + len);
            x += tsz.x;
            return true;
        }
        /* Clip last segment gracefully with ellipsis */
        draw_text_ellipsis(dl, font, sz, ImVec2(x, pos.y), std::max(0.0f, x_limit - x),
                           u32(col), std::string(seg, len));
        x = x_limit;
        return false;
    };

    const ImVec4 c_base = with_alpha(theme.text, 0.90f);
    const ImVec4 c_kw   = theme.accent;
    const ImVec4 c_str  = theme.ok;
    const ImVec4 c_num  = theme.warn;
    const ImVec4 c_type = theme.accent2;
    const ImVec4 c_cmt  = theme.text_muted;

    size_t i = 0;
    while (i < n && x < x_limit) {
        const char ch = p[i];

        /* Line comments: // or # (non-preprocessor) or -- */
        if ((ch == '/' && i + 1 < n && p[i + 1] == '/') ||
            (ch == '-' && i + 2 < n && p[i + 1] == '-' && p[i + 2] == ' ')) {
            emit(p + i, n - i, c_cmt);
            break;
        }
        if (ch == '#') {
            /* Preprocessor (#include, #define, #if, #pragma) vs comment */
            size_t j = i + 1;
            while (j < n && (p[j] == ' ' || p[j] == '\t')) ++j;
            size_t k = j;
            while (k < n && is_ident_char(p[k])) ++k;
            const size_t wl = k - j;
            const bool is_pp = (wl > 0) && (
                (wl == 7 && std::memcmp(p + j, "include", 7) == 0) ||
                (wl == 6 && std::memcmp(p + j, "define", 6) == 0) ||
                (wl == 5 && std::memcmp(p + j, "ifdef", 5) == 0) ||
                (wl == 6 && std::memcmp(p + j, "ifndef", 6) == 0) ||
                (wl == 5 && std::memcmp(p + j, "endif", 5) == 0) ||
                (wl == 6 && std::memcmp(p + j, "pragma", 6) == 0) ||
                (wl == 2 && std::memcmp(p + j, "if", 2) == 0) ||
                (wl == 4 && std::memcmp(p + j, "else", 4) == 0) ||
                (wl == 4 && std::memcmp(p + j, "elif", 4) == 0));
            if (is_pp) {
                emit(p + i, k - i, c_kw);
                i = k;
                continue;
            }
            emit(p + i, n - i, c_cmt);
            break;
        }
        /* Inline block comment */
        if (ch == '/' && i + 1 < n && p[i + 1] == '*') {
            size_t j = i + 2;
            while (j + 1 < n && !(p[j] == '*' && p[j + 1] == '/')) ++j;
            j = (j + 1 < n) ? (j + 2) : n;
            emit(p + i, j - i, c_cmt);
            i = j;
            continue;
        }
        /* Strings: "...", '...', `...` */
        if (ch == '"' || ch == '\'' || ch == '`') {
            size_t j = i + 1;
            while (j < n && p[j] != ch) {
                if (p[j] == '\\' && j + 1 < n) j += 2;
                else ++j;
            }
            if (j < n) ++j;
            emit(p + i, j - i, c_str);
            i = j;
            continue;
        }
        /* Decorators / attributes: @foo */
        if (ch == '@' && i + 1 < n && is_ident_start(p[i + 1])) {
            size_t j = i + 2;
            while (j < n && is_ident_char(p[j])) ++j;
            emit(p + i, j - i, c_type);
            i = j;
            continue;
        }
        /* Numbers */
        if ((ch >= '0' && ch <= '9') && (i == 0 || !is_ident_char(p[i - 1]))) {
            size_t j = i + 1;
            while (j < n && (std::isalnum((unsigned char)p[j]) || p[j] == '.' || p[j] == '_')) ++j;
            emit(p + i, j - i, c_num);
            i = j;
            continue;
        }
        /* Identifiers: keyword / UpperCamelType / function( */
        if (is_ident_start(ch)) {
            size_t j = i + 1;
            while (j < n && is_ident_char(p[j])) ++j;
            const size_t len = j - i;
            ImVec4 col = c_base;
            if (is_syntax_keyword(p + i, len)) {
                col = c_kw;
            } else if ((j < n && p[j] == '(') || (ch >= 'A' && ch <= 'Z' && len > 1)) {
                col = c_type;
            }
            emit(p + i, len, col);
            i = j;
            continue;
        }
        /* Punctuation / whitespace run */
        size_t j = i + 1;
        while (j < n) {
            const char c2 = p[j];
            if (is_ident_start(c2) || (c2 >= '0' && c2 <= '9') ||
                c2 == '"' || c2 == '\'' || c2 == '`' || c2 == '#' ||
                c2 == '@' || c2 == '/' || c2 == '-') break;
            ++j;
        }
        emit(p + i, j - i, c_base);
        i = j;
    }
}

/* Rich inline Markdown text renderer supporting `code` pills and **bold** spans */
static void draw_markdown_inline(ImDrawList *dl, ImFont *font, float sz,
                                 ImVec2 pos, float max_w,
                                 const std::string &text, const AskTheme &theme,
                                 ImVec4 base_col)
{
    if (text.empty() || max_w <= 8.0f) return;
    const float x_limit = pos.x + max_w;
    float x = pos.x;
    const size_t n = text.size();
    size_t i = 0;

    auto emit_plain = [&](const std::string &s, ImVec4 col) {
        if (s.empty() || x >= x_limit) return;
        const ImVec2 tsz = font->CalcTextSizeA(sz, FLT_MAX, 0.0f, s.c_str());
        if (x + tsz.x <= x_limit) {
            dl->AddText(font, sz, ImVec2(x, pos.y), u32(col), s.c_str());
            x += tsz.x;
        } else {
            draw_text_ellipsis(dl, font, sz, ImVec2(x, pos.y), std::max(0.0f, x_limit - x), u32(col), s);
            x = x_limit;
        }
    };

    while (i < n && x < x_limit) {
        /* Inline `code` pill */
        if (text[i] == '`') {
            const size_t end = text.find('`', i + 1);
            if (end != std::string::npos && end > i + 1) {
                const std::string code = text.substr(i + 1, end - i - 1);
                const float csz = sz * 0.88f;
                const ImVec2 tsz = font->CalcTextSizeA(csz, FLT_MAX, 0.0f, code.c_str());
                const float pw = tsz.x + 12.0f;
                const float ph = sz * 1.24f;
                if (x + pw <= x_limit) {
                    const ImVec2 p0(x, pos.y - (ph - sz) * 0.42f);
                    const ImVec2 p1(x + pw, p0.y + ph);
                    dl->AddRectFilled(p0, p1, u32(theme.well_bg), 5.0f);
                    dl->AddRect(p0, p1, u32(with_alpha(theme.border, 0.90f)), 5.0f, 0, 1.0f);
                    dl->AddText(font, csz, ImVec2(p0.x + 6.0f, p0.y + (ph - csz) * 0.5f),
                                u32(theme.accent2), code.c_str());
                    x += pw + 2.0f;
                } else {
                    emit_plain(code, theme.accent2);
                }
                i = end + 1;
                continue;
            }
        }
        /* Inline **bold** emphasis */
        if (i + 1 < n && text[i] == '*' && text[i + 1] == '*') {
            const size_t end = text.find("**", i + 2);
            if (end != std::string::npos && end > i + 2) {
                const std::string bold = text.substr(i + 2, end - i - 2);
                emit_plain(bold, theme.heading);
                i = end + 2;
                continue;
            }
        }
        /* Collect plain run up to next ` or ** */
        size_t j = i + 1;
        while (j < n && text[j] != '`' && !(j + 1 < n && text[j] == '*' && text[j + 1] == '*')) ++j;
        emit_plain(text.substr(i, j - i), base_col);
        i = j;
    }
}

/* Vector file/folder/image/code icons for Retina file browser */
static void draw_fs_icon(ImDrawList *dl, ImVec2 c, float r,
                         bool is_dir, bool is_img, bool is_code,
                         const AskTheme &theme)
{
    if (is_dir) {
        const ImVec4 fc = theme.warn;
        const ImVec2 p0(c.x - r * 1.05f, c.y - r * 0.72f);
        const ImVec2 p1(c.x + r * 1.05f, c.y + r * 0.80f);
        /* Folder tab */
        dl->AddRectFilled(ImVec2(p0.x, p0.y - r * 0.24f),
                          ImVec2(p0.x + r * 0.92f, p0.y + r * 0.28f),
                          u32(with_alpha(fc, 0.82f)), r * 0.22f);
        /* Folder body */
        dl->AddRectFilled(p0, p1, u32(with_alpha(fc, 0.24f)), r * 0.26f);
        dl->AddRect(p0, p1, u32(with_alpha(fc, 0.90f)), r * 0.26f, 0, 1.5f);
    } else if (is_img) {
        const ImVec4 ic = theme.accent2;
        const ImVec2 p0(c.x - r * 0.96f, c.y - r * 0.78f);
        const ImVec2 p1(c.x + r * 0.96f, c.y + r * 0.78f);
        dl->AddRectFilled(p0, p1, u32(with_alpha(ic, 0.16f)), r * 0.24f);
        dl->AddRect(p0, p1, u32(with_alpha(ic, 0.92f)), r * 0.24f, 0, 1.5f);
        dl->AddCircleFilled(ImVec2(p0.x + r * 0.56f, p0.y + r * 0.46f), r * 0.20f, u32(ic), 12);
        ImVec2 mt[4] = {
            ImVec2(p0.x + r * 0.18f, p1.y - r * 0.18f),
            ImVec2(c.x - r * 0.10f, c.y + r * 0.04f),
            ImVec2(c.x + r * 0.30f, c.y + r * 0.30f),
            ImVec2(p1.x - r * 0.18f, p1.y - r * 0.18f)
        };
        dl->AddPolyline(mt, 4, u32(ic), ImDrawFlags_None, 1.5f);
    } else if (is_code) {
        const ImVec4 cc = theme.accent;
        const ImVec2 p0(c.x - r * 0.82f, c.y - r * 0.96f);
        const ImVec2 p1(c.x + r * 0.82f, c.y + r * 0.96f);
        dl->AddRectFilled(p0, p1, u32(with_alpha(cc, 0.14f)), r * 0.22f);
        dl->AddRect(p0, p1, u32(with_alpha(cc, 0.85f)), r * 0.22f, 0, 1.4f);
        /* Tiny < > chevrons */
        ImVec2 lv[3] = {
            ImVec2(c.x - r * 0.14f, c.y - r * 0.30f),
            ImVec2(c.x - r * 0.46f, c.y),
            ImVec2(c.x - r * 0.14f, c.y + r * 0.30f)
        };
        ImVec2 rv[3] = {
            ImVec2(c.x + r * 0.14f, c.y - r * 0.30f),
            ImVec2(c.x + r * 0.46f, c.y),
            ImVec2(c.x + r * 0.14f, c.y + r * 0.30f)
        };
        dl->AddPolyline(lv, 3, u32(cc), ImDrawFlags_None, 1.6f);
        dl->AddPolyline(rv, 3, u32(cc), ImDrawFlags_None, 1.6f);
    } else {
        const ImVec4 dc = theme.text_muted;
        const ImVec2 p0(c.x - r * 0.78f, c.y - r * 0.94f);
        const ImVec2 p1(c.x + r * 0.78f, c.y + r * 0.94f);
        dl->AddRectFilled(p0, p1, u32(with_alpha(dc, 0.12f)), r * 0.20f);
        dl->AddRect(p0, p1, u32(with_alpha(dc, 0.72f)), r * 0.20f, 0, 1.3f);
        dl->AddLine(ImVec2(c.x - r * 0.42f, c.y - r * 0.24f),
                    ImVec2(c.x + r * 0.42f, c.y - r * 0.24f), u32(with_alpha(dc, 0.75f)), 1.3f);
        dl->AddLine(ImVec2(c.x - r * 0.42f, c.y + r * 0.16f),
                    ImVec2(c.x + r * 0.24f, c.y + r * 0.16f), u32(with_alpha(dc, 0.75f)), 1.3f);
    }
}

/* -------------------------------------------------------------------------
 * 1. Retina File Browser (`sdlk file` / `sdlk gum file`)
 * ------------------------------------------------------------------------- */

struct FsEntry {
    std::string name;
    std::string full_path;
    bool is_dir = false;
    bool is_img = false;
    bool is_code = false;
    off_t size = 0;
};

static std::vector<FsEntry> scan_directory_entries(const std::string &dir_path, bool show_hidden)
{
    std::vector<FsEntry> out;
    DIR *dp = opendir(dir_path.c_str());
    if (!dp) return out;
    struct dirent *de = nullptr;
    while ((de = readdir(dp)) != nullptr) {
        const char *nm = de->d_name;
        if (std::strcmp(nm, ".") == 0 || std::strcmp(nm, "..") == 0) continue;
        if (!show_hidden && nm[0] == '.') continue;
        FsEntry e;
        e.name = nm;
        e.full_path = (dir_path == "/") ? ("/" + e.name) : (dir_path + "/" + e.name);
        struct stat st;
        if (stat(e.full_path.c_str(), &st) == 0) {
            e.is_dir = S_ISDIR(st.st_mode);
            e.size = st.st_size;
        }
        if (!e.is_dir) {
            const std::string ext = lower_ext(e.name);
            e.is_img = is_image_ext(ext);
            e.is_code = is_code_ext(ext);
        }
        out.push_back(std::move(e));
    }
    closedir(dp);
    std::sort(out.begin(), out.end(), [](const FsEntry &a, const FsEntry &b) {
        if (a.is_dir != b.is_dir) return a.is_dir > b.is_dir;
        const size_t n = std::min(a.name.size(), b.name.size());
        for (size_t i = 0; i < n; ++i) {
            const int ca = std::tolower((unsigned char)a.name[i]);
            const int cb = std::tolower((unsigned char)b.name[i]);
            if (ca != cb) return ca < cb;
        }
        return a.name.size() < b.name.size();
    });
    return out;
}

static int run_file_mode(const AskConfig &cfg, const AskTheme &initial_theme,
                         SDL_Window *window, SDL_Renderer *renderer,
                         ImFont *font, float font_size)
{
    const float base_font_size = font_size;
    AskTheme theme = initial_theme;
    int theme_idx = theme_index_for_name(cfg.theme);
    Uint64 theme_toast_ms = 0;
    bool theme_toast_saved = false;
    GlassFrameCache glass_cache;
    PreviewCache previews(renderer);

    char resolved[PATH_MAX];
    std::string cur_dir = ".";
    if (realpath(cfg.input_path.empty() ? "." : cfg.input_path.c_str(), resolved)) {
        cur_dir = resolved;
        struct stat st;
        if (stat(cur_dir.c_str(), &st) == 0 && !S_ISDIR(st.st_mode)) {
            const size_t sl = cur_dir.rfind('/');
            if (sl != std::string::npos) cur_dir = (sl == 0) ? "/" : cur_dir.substr(0, sl);
        }
    }

    bool show_hidden = cfg.show_hidden;
    std::vector<FsEntry> entries = scan_directory_entries(cur_dir, show_hidden);

    bool search_open = cfg.start_filter;
    bool swallow_next_slash = false;
    std::string search_query;
    int focus_pos = 0;
    bool ensure_focus_visible = true;
    float anim_focus_y = -1.0f;
    float target_scroll_y = 0.0f;
    bool scroll_target_active = false;
    Uint64 last_tick_ms = SDL_GetTicks();

    /* Cached right-pane preview (text lines or child directory entries) */
    std::string preview_cached_path;
    bool preview_is_binary = false;
    std::vector<std::string> preview_lines;

    auto load_preview_meta = [&](const FsEntry &e) {
        if (preview_cached_path == e.full_path) return;
        preview_cached_path = e.full_path;
        preview_is_binary = false;
        preview_lines.clear();
        if (e.is_dir) {
            auto children = scan_directory_entries(e.full_path, show_hidden);
            for (size_t i = 0; i < children.size() && i < 16; ++i) {
                preview_lines.push_back((children[i].is_dir ? "[dir] " : "      ") + children[i].name);
            }
            if (children.size() > 16) {
                char more[48];
                std::snprintf(more, sizeof(more), "... +%zu more items", children.size() - 16);
                preview_lines.push_back(more);
            }
        } else if (!e.is_img) {
            std::string raw = read_entire_file(e.full_path, 6144);
            const size_t check_n = std::min(raw.size(), (size_t)512);
            for (size_t i = 0; i < check_n; ++i) {
                if (raw[i] == '\0') { preview_is_binary = true; break; }
            }
            if (!preview_is_binary) {
                std::string cur;
                for (size_t i = 0; i < raw.size() && preview_lines.size() < 26; ++i) {
                    const char ch = raw[i];
                    if (ch == '\r') continue;
                    if (ch == '\n') {
                        preview_lines.push_back(sanitize_display_text(cur));
                        cur.clear();
                    } else if (ch == '\t') {
                        cur += "  ";
                    } else {
                        cur.push_back(ch);
                    }
                }
                if (!cur.empty() && preview_lines.size() < 26) {
                    preview_lines.push_back(sanitize_display_text(cur));
                }
            }
        }
    };

    struct VisFile { int idx; int score; std::vector<int> hits; };
    auto build_vis = [&]() -> std::vector<VisFile> {
        std::vector<VisFile> out;
        for (size_t i = 0; i < entries.size(); ++i) {
            FuzzyResult fr = fuzzy_match(search_query, entries[i].name, "");
            if (fr.matched) {
                out.push_back(VisFile{(int)i, fr.score, std::move(fr.label_hits)});
            }
        }
        if (!search_query.empty()) {
            std::stable_sort(out.begin(), out.end(), [](const VisFile &a, const VisFile &b) {
                return a.score > b.score;
            });
        }
        return out;
    };

    auto change_dir = [&](const std::string &next_dir, const std::string &select_name = "") {
        char rp[PATH_MAX];
        if (!realpath(next_dir.c_str(), rp)) return;
        cur_dir = rp;
        entries = scan_directory_entries(cur_dir, show_hidden);
        search_query.clear();
        if (!cfg.start_filter) search_open = false;
        focus_pos = 0;
        if (!select_name.empty()) {
            for (size_t i = 0; i < entries.size(); ++i) {
                if (entries[i].name == select_name) { focus_pos = (int)i; break; }
            }
        }
        anim_focus_y = -1.0f;
        target_scroll_y = 0.0f;
        scroll_target_active = false;
        ensure_focus_visible = true;
        preview_cached_path.clear();
    };

    SDL_StartTextInput(window);
    bool done = false, confirmed = false, cancelled = false;
    std::string chosen_path;
    bool has_pending_ev = false;
    SDL_Event pending_ev{};
    int settle_frames = 4;

    while (!done) {
        const Uint64 frame_start_ms = SDL_GetTicks();
        std::vector<VisFile> vis = build_vis();
        if (vis.empty()) focus_pos = -1;
        else focus_pos = std::max(0, std::min(focus_pos, (int)vis.size() - 1));

        auto handle_ev = [&](const SDL_Event &ev) {
            settle_frames = 3;
            ImGui_ImplSDL3_ProcessEvent(&ev);
            if (ev.type == SDL_EVENT_QUIT) {
                cancelled = true; done = true;
            } else if (ev.type == SDL_EVENT_TEXT_INPUT) {
                if (search_open && ev.text.text && ev.text.text[0]) {
                    const char *t = ev.text.text;
                    if (swallow_next_slash && t[0] == '/' && t[1] == '\0') {
                        swallow_next_slash = false;
                    } else {
                        for (const char *p = t; *p; ++p) {
                            if ((unsigned char)*p >= 0x20 && (unsigned char)*p < 0x7F && search_query.size() < 64) {
                                search_query.push_back(*p);
                            }
                        }
                        vis = build_vis();
                        focus_pos = vis.empty() ? -1 : 0;
                        ensure_focus_visible = true;
                    }
                }
            } else if (ev.type == SDL_EVENT_KEY_DOWN) {
                const SDL_Keycode key = ev.key.key;
                const SDL_Keymod mod = ev.key.mod;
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
                } else if (search_open && key == SDLK_U && (mod & SDL_KMOD_CTRL)) {
                    search_query.clear();
                    vis = build_vis();
                    focus_pos = vis.empty() ? -1 : 0;
                } else if (key == SDLK_ESCAPE) {
                    if (search_open && !search_query.empty()) {
                        search_query.clear();
                        if (!cfg.start_filter) search_open = false;
                    } else if (search_open && !cfg.start_filter) {
                        search_open = false;
                    } else {
                        cancelled = true; done = true;
                    }
                } else if (key == SDLK_UP || (!search_open && key == SDLK_K)) {
                    if (!vis.empty()) {
                        focus_pos = (focus_pos <= 0) ? ((int)vis.size() - 1) : (focus_pos - 1);
                        ensure_focus_visible = true;
                    }
                } else if (key == SDLK_DOWN || (!search_open && key == SDLK_J)) {
                    if (!vis.empty()) {
                        focus_pos = (focus_pos + 1) % (int)vis.size();
                        ensure_focus_visible = true;
                    }
                } else if (key == SDLK_PAGEUP) {
                    if (!vis.empty()) { focus_pos = std::max(0, focus_pos - 6); ensure_focus_visible = true; }
                } else if (key == SDLK_PAGEDOWN) {
                    if (!vis.empty()) { focus_pos = std::min((int)vis.size() - 1, focus_pos + 6); ensure_focus_visible = true; }
                } else if (key == SDLK_HOME || (!search_open && key == SDLK_G && !(mod & SDL_KMOD_SHIFT))) {
                    if (!vis.empty()) { focus_pos = 0; ensure_focus_visible = true; }
                } else if (key == SDLK_END || (!search_open && key == SDLK_G && (mod & SDL_KMOD_SHIFT))) {
                    if (!vis.empty()) { focus_pos = (int)vis.size() - 1; ensure_focus_visible = true; }
                } else if (!search_open && (key == SDLK_LEFT || key == SDLK_H || key == SDLK_BACKSPACE)) {
                    if (cur_dir != "/") {
                        const size_t sl = cur_dir.rfind('/');
                        const std::string child_nm = (sl != std::string::npos) ? cur_dir.substr(sl + 1) : "";
                        const std::string parent = (sl == 0 || sl == std::string::npos) ? "/" : cur_dir.substr(0, sl);
                        change_dir(parent, child_nm);
                        vis = build_vis();
                    }
                } else if (!search_open && (key == SDLK_RIGHT || key == SDLK_L)) {
                    if (focus_pos >= 0 && focus_pos < (int)vis.size()) {
                        const FsEntry &fe = entries[(size_t)vis[(size_t)focus_pos].idx];
                        if (fe.is_dir) {
                            change_dir(fe.full_path);
                            vis = build_vis();
                        }
                    }
                } else if (!search_open && key == SDLK_PERIOD) {
                    show_hidden = !show_hidden;
                    change_dir(cur_dir);
                    vis = build_vis();
                } else if (!search_open && (key == SDLK_SLASH || (key == SDLK_F && (mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI))))) {
                    search_open = true;
                    search_query.clear();
                    if (key == SDLK_SLASH) swallow_next_slash = true;
                } else if (search_open && key == SDLK_BACKSPACE) {
                    if (!search_query.empty()) {
                        search_query.pop_back();
                        vis = build_vis();
                        focus_pos = vis.empty() ? -1 : 0;
                    } else if (!cfg.start_filter) {
                        search_open = false;
                    }
                } else if (key == SDLK_RETURN || key == SDLK_KP_ENTER) {
                    if (focus_pos >= 0 && focus_pos < (int)vis.size()) {
                        const FsEntry &fe = entries[(size_t)vis[(size_t)focus_pos].idx];
                        if (fe.is_dir) {
                            if (cfg.pick_dirs && !cfg.pick_files) {
                                chosen_path = fe.full_path;
                                confirmed = true; done = true;
                            } else {
                                change_dir(fe.full_path);
                                vis = build_vis();
                            }
                        } else if (cfg.pick_files) {
                            chosen_path = fe.full_path;
                            confirmed = true; done = true;
                        }
                    } else if (cfg.pick_dirs && !cfg.pick_files) {
                        chosen_path = cur_dir;
                        confirmed = true; done = true;
                    }
                } else if (!search_open && key == SDLK_SPACE && cfg.pick_dirs) {
                    if (focus_pos >= 0 && focus_pos < (int)vis.size() && entries[(size_t)vis[(size_t)focus_pos].idx].is_dir) {
                        chosen_path = entries[(size_t)vis[(size_t)focus_pos].idx].full_path;
                    } else {
                        chosen_path = cur_dir;
                    }
                    confirmed = true; done = true;
                }
            }
        };

        if (has_pending_ev) { has_pending_ev = false; handle_ev(pending_ev); }
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) handle_ev(ev);

        vis = build_vis();
        if (vis.empty()) focus_pos = -1;
        else focus_pos = std::max(0, std::min(focus_pos, (int)vis.size() - 1));

        const Uint64 now_ms = SDL_GetTicks();
        const float dt = clampf((float)(now_ms - last_tick_ms) / 1000.0f, 0.001f, 0.1f);
        last_tick_ms = now_ms;
        bool any_animating = false;

        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        font = font_for_style(g_ui_style, g_era_fonts.sans ? g_era_fonts.sans : font);

        const ImGuiViewport *vp = ImGui::GetMainViewport();
        font_size = responsive_font_size(cfg, base_font_size, (int)vp->WorkSize.x, (int)vp->WorkSize.y);
        ImGui::SetNextWindowPos(vp->WorkPos);
        ImGui::SetNextWindowSize(vp->WorkSize);
        ImGui::Begin("##file_canvas", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoBackground);

        ImDrawList *dl = ImGui::GetWindowDrawList();
        const float ideal_card_h = clampf(font_size * 7.0f + (float)std::max(10, (int)entries.size()) * (font_size * 1.55f),
                                          font_size * 22.0f, font_size * 36.0f);
        ImVec2 cmin, cmax;
        compute_glass_card_bounds(vp->WorkPos, vp->WorkSize, cmin, cmax, ideal_card_h);
        const float cw = cmax.x - cmin.x;
        const float ch = cmax.y - cmin.y;
        const float pad_x = clampf(cw * 0.028f, 18.0f, 32.0f);
        const float pad_y = clampf(ch * 0.028f, 14.0f, 26.0f);
        const float ix0 = cmin.x + pad_x;
        const float ix1 = cmax.x - pad_x;
        const float iw = ix1 - ix0;
        float y = cmin.y + pad_y;

        /* Header: Title + Breadcrumb Path + Count/Hidden Pills */
        const float title_sz = font_size * 1.12f;
        const float badge_sz = font_size * 0.64f;
        char cnt_buf[32];
        std::snprintf(cnt_buf, sizeof(cnt_buf), "%zu items", vis.size());
        const ImVec2 csz = font->CalcTextSizeA(badge_sz, FLT_MAX, 0.0f, cnt_buf);
        float rx = ix1 - (csz.x + badge_sz * 1.16f);
        draw_pill_badge(dl, font, badge_sz, ImVec2(rx, y + (title_sz - badge_sz * 1.48f) * 0.5f),
                        cnt_buf, theme.surface, theme.border, theme.text_muted);

        if (show_hidden) {
            const char *ht = "Hidden: on";
            const ImVec2 hsz = font->CalcTextSizeA(badge_sz, FLT_MAX, 0.0f, ht);
            rx -= (hsz.x + badge_sz * 1.16f + 8.0f);
            draw_pill_badge(dl, font, badge_sz, ImVec2(rx, y + (title_sz - badge_sz * 1.48f) * 0.5f),
                            ht, with_alpha(theme.warn, 0.16f), with_alpha(theme.warn, 0.45f), theme.warn);
        }

        const float hmark_w = draw_styled_header_mark(dl, ix0, y, title_sz, theme);
        const std::string bread = shorten_home_path(cur_dir);
        draw_text_ellipsis(dl, font, title_sz, ImVec2(ix0 + hmark_w, y),
                           std::max(80.0f, rx - (ix0 + hmark_w) - 12.0f),
                           u32(theme.text), bread);
        y += title_sz + 6.0f;

        if (search_open) {
            const float s_sz = font_size * 0.80f;
            const float sh = s_sz * 1.68f;
            const ImVec2 sp0(ix0, y), sp1(ix1, y + sh);
            draw_styled_search_bar(dl, sp0, sp1, theme, true);
            draw_vec_icon(dl, ImVec2(sp0.x + sh * 0.50f, sp0.y + sh * 0.50f), s_sz * 0.40f, VecIcon::Search, theme.accent);
            const float qx = sp0.x + sh * 0.94f;
            const float qy = sp0.y + (sh - s_sz) * 0.5f;
            if (search_query.empty()) {
                dl->AddText(font, s_sz, ImVec2(qx, qy), u32(with_alpha(theme.text_muted, 0.72f)), "Filter files in folder...");
            } else {
                dl->AddText(font, s_sz, ImVec2(qx, qy), u32(theme.text), search_query.c_str());
            }
            const ImVec2 qsz = font->CalcTextSizeA(s_sz, FLT_MAX, 0.0f, search_query.c_str());
            const bool caret_on = (((now_ms / 530) & 1) == 0);
            dl->AddLine(ImVec2(qx + qsz.x + 2.0f, sp0.y + sh * 0.24f),
                        ImVec2(qx + qsz.x + 2.0f, sp0.y + sh * 0.76f),
                        u32(with_alpha(theme.accent, caret_on ? 0.96f : 0.16f)), 2.0f);
            y += sh + 8.0f;
        }

        const float footer_h = std::max(font_size * 1.50f, 40.0f);
        const float body_bot = cmax.y - pad_y - footer_h - 10.0f;
        const float body_h = std::max(80.0f, body_bot - y);
        const bool show_prev = (iw >= 640.0f);
        const float gap_x = show_prev ? 14.0f : 0.0f;
        const float prev_w = show_prev ? clampf(iw * 0.42f, 240.0f, 480.0f) : 0.0f;
        const float list_w = iw - prev_w - gap_x;

        /* Left Pane: Directory Listing */
        const ImVec2 lp0(ix0, y), lp1(ix0 + list_w, body_bot);
        draw_styled_well(dl, lp0, lp1, theme, false);

        const float list_view_h = body_h - 14.0f;
        ImGui::SetCursorScreenPos(ImVec2(lp0.x + 7.0f, lp0.y + 7.0f));
        ImGui::BeginChild("##file_list", ImVec2(list_w - 18.0f, list_view_h),
                          0, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar);
        ImDrawList *ldl = ImGui::GetWindowDrawList();
        const float inner_w = ImGui::GetContentRegionAvail().x;
        const float row_sz = font_size * 0.84f;
        const float sz_sz = font_size * 0.66f;
        const float row_h = row_sz * 1.72f;
        const float row_gap = 4.0f;
        const float row_step = row_h + row_gap;

        if (vis.empty()) {
            const char *em = search_query.empty() ? "Empty directory" : "No matching files";
            const ImVec2 esz = font->CalcTextSizeA(row_sz, FLT_MAX, 0.0f, em);
            const ImVec2 orig = ImGui::GetCursorScreenPos();
            ldl->AddText(font, row_sz, ImVec2(orig.x + (inner_w - esz.x) * 0.5f, orig.y + list_view_h * 0.38f),
                         u32(theme.text_muted), em);
        } else {
            const ImVec2 orig = ImGui::GetCursorScreenPos();
            const float total_h = (float)vis.size() * row_step - row_gap;
            ImGui::Dummy(ImVec2(inner_w, total_h));
            const float max_sy = std::max(0.0f, total_h - list_view_h);
            const float target_fy = (focus_pos >= 0) ? (orig.y + (float)focus_pos * row_step) : -1.0f;

            if (focus_pos >= 0 && ensure_focus_visible) {
                const float local_y = (float)focus_pos * row_step;
                const float cur_sy = ImGui::GetScrollY();
                if (local_y - row_h * 0.5f < cur_sy) {
                    target_scroll_y = clampf(local_y - list_view_h * 0.35f, 0.0f, max_sy);
                    scroll_target_active = true;
                } else if (local_y + row_h * 1.5f > cur_sy + list_view_h) {
                    target_scroll_y = clampf(local_y + row_h - list_view_h * 0.65f, 0.0f, max_sy);
                    scroll_target_active = true;
                }
                ensure_focus_visible = false;
            }
            if (target_fy >= 0.0f) {
                if (anim_focus_y < 0.0f) anim_focus_y = target_fy;
                else {
                    anim_focus_y += (target_fy - anim_focus_y) * (1.0f - std::exp(-24.0f * dt));
                    if (std::fabs(target_fy - anim_focus_y) < 0.3f) anim_focus_y = target_fy;
                    else any_animating = true;
                }
            }

            const float cur_sy = ImGui::GetScrollY();
            const size_t k0 = (cur_sy > 0.0f) ? std::min(vis.size(), (size_t)std::floor(cur_sy / row_step)) : 0;
            const size_t k1 = std::min(vis.size(), (size_t)std::ceil((cur_sy + list_view_h) / row_step) + 1);

            /* Focus highlight row */
            if (target_fy >= 0.0f) {
                const ImVec2 fp0(orig.x, anim_focus_y), fp1(orig.x + inner_w, anim_focus_y + row_h);
                draw_styled_focus_row(ldl, fp0, fp1, theme);
            }

            for (size_t k = k0; k < k1; ++k) {
                const FsEntry &fe = entries[(size_t)vis[k].idx];
                const bool is_foc = ((int)k == focus_pos);
                const ImVec2 rp(orig.x, orig.y + (float)k * row_step);
                const ImVec2 rp1(rp.x + inner_w, rp.y + row_h);
                ImGui::SetCursorScreenPos(rp);
                char cid[32];
                std::snprintf(cid, sizeof(cid), "##fs_%zu", k);
                const bool clk = ImGui::InvisibleButton(cid, ImVec2(inner_w, row_h));
                const bool hov = ImGui::IsItemHovered();
                const bool dbl = hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
                if (clk) focus_pos = (int)k;
                if (dbl) {
                    if (fe.is_dir) { change_dir(fe.full_path); break; }
                    else if (cfg.pick_files) { chosen_path = fe.full_path; confirmed = true; done = true; break; }
                }
                if (!is_foc && hov) {
                    ldl->AddRectFilled(rp, rp1, u32(theme.surface_hover), 9.0f);
                }
                const float ir = row_sz * 0.42f;
                const ImVec2 ic(rp.x + 18.0f + ir, rp.y + row_h * 0.50f);
                draw_fs_icon(ldl, ic, ir, fe.is_dir, fe.is_img, fe.is_code, theme);

                const std::string meta_txt = fe.is_dir ? "DIR" : format_human_size(fe.size);
                const ImVec2 msz = font->CalcTextSizeA(sz_sz, FLT_MAX, 0.0f, meta_txt.c_str());
                const float mx = rp1.x - msz.x - 12.0f;
                ldl->AddText(font, sz_sz, ImVec2(mx, rp.y + (row_h - sz_sz) * 0.5f),
                             u32(fe.is_dir ? with_alpha(theme.warn, 0.85f) : theme.text_muted),
                             meta_txt.c_str());

                const float tx = ic.x + ir + 12.0f;
                draw_label_with_hits(ldl, font, row_sz, ImVec2(tx, rp.y + (row_h - row_sz) * 0.5f),
                                     std::max(40.0f, mx - tx - 10.0f),
                                     u32(is_foc ? theme.text : with_alpha(theme.text, 0.90f)),
                                     u32(theme.accent2),
                                     sanitize_display_text(fe.name), vis[k].hits);
            }
        }
        float lsy = ImGui::GetScrollY();
        const float lsm = ImGui::GetScrollMaxY();
        if (scroll_target_active) {
            if (std::fabs(ImGui::GetIO().MouseWheel) > 0.01f) scroll_target_active = false;
            else {
                const float ct = clampf(target_scroll_y, 0.0f, lsm);
                float nsy = lsy + (ct - lsy) * (1.0f - std::exp(-18.0f * dt));
                if (std::fabs(ct - nsy) < 0.6f) { nsy = ct; scroll_target_active = false; }
                else any_animating = true;
                ImGui::SetScrollY(nsy);
                lsy = nsy;
            }
        }
        ImGui::EndChild();

        if (lsm > 1.0f) {
            const float sb_w = 4.0f, sb_x0 = lp1.x - 7.5f, sb_y0 = lp0.y + 10.0f, sb_y1 = lp1.y - 10.0f;
            const float th = std::max(20.0f, sb_y1 - sb_y0);
            const float ratio = clampf(list_view_h / (list_view_h + lsm), 0.10f, 1.0f);
            const float thumb = clampf(th * ratio, 20.0f, th);
            const float ty0 = sb_y0 + (th - thumb) * clampf(lsy / lsm, 0.0f, 1.0f);
            dl->AddRectFilled(ImVec2(sb_x0, sb_y0), ImVec2(sb_x0 + sb_w, sb_y1), u32(with_alpha(theme.border, 0.35f)), 2.0f);
            dl->AddRectFilled(ImVec2(sb_x0, ty0), ImVec2(sb_x0 + sb_w, ty0 + thumb), u32(with_alpha(theme.accent, 0.78f)), 2.0f);
        }

        /* Right Pane: Live Image / Directory / Code Preview */
        if (show_prev) {
            const ImVec2 pp0(lp1.x + gap_x, y), pp1(ix1, body_bot);
            draw_styled_well(dl, pp0, pp1, theme, false);

            if (focus_pos >= 0 && focus_pos < (int)vis.size()) {
                const FsEntry &fe = entries[(size_t)vis[(size_t)focus_pos].idx];
                load_preview_meta(fe);
                const float ppad = 14.0f;
                const float hdr_sz = font_size * 0.84f;
                draw_text_ellipsis(dl, font, hdr_sz, ImVec2(pp0.x + ppad, pp0.y + ppad),
                                   (pp1.x - pp0.x) - ppad * 2.0f, u32(theme.text),
                                   sanitize_display_text(fe.name));
                const float sub_sz = font_size * 0.64f;
                const std::string sub_info = fe.is_dir
                    ? "Directory"
                    : (format_human_size(fe.size) + (fe.is_img ? " · Image" : (fe.is_code ? " · Source" : " · File")));
                dl->AddText(font, sub_sz, ImVec2(pp0.x + ppad, pp0.y + ppad + hdr_sz + 3.0f),
                            u32(theme.text_muted), sub_info.c_str());

                const float stage_y0 = pp0.y + ppad + hdr_sz + sub_sz + 14.0f;
                const ImVec2 st0(pp0.x + ppad, stage_y0), st1(pp1.x - ppad, pp1.y - ppad);
                draw_styled_well(dl, st0, st1, theme, false);

                const PreviewTex *ptex = fe.is_img ? previews.get(fe.full_path) : nullptr;
                if (ptex && ptex->tex && ptex->w > 0 && ptex->h > 0) {
                    const float sw = (st1.x - st0.x) - 20.0f;
                    const float sh = (st1.y - st0.y) - 20.0f;
                    const float scale = std::min(sw / (float)ptex->w, sh / (float)ptex->h);
                    const float dw = (float)ptex->w * scale, dh = (float)ptex->h * scale;
                    const ImVec2 i0(st0.x + ((st1.x - st0.x) - dw) * 0.5f, st0.y + ((st1.y - st0.y) - dh) * 0.5f);
                    const ImVec2 i1(i0.x + dw, i0.y + dh);
                    dl->AddRectFilled(ImVec2(i0.x - 4.0f, i0.y + 4.0f), ImVec2(i1.x + 4.0f, i1.y + 8.0f),
                                      IM_COL32(0, 0, 0, theme.is_light ? 32 : 110), 8.0f);
                    dl->AddImage((ImTextureID)(intptr_t)ptex->tex, i0, i1);
                    dl->AddRect(i0, i1, u32(with_alpha(theme.border, 0.7f)), 3.0f, 0, 1.0f);
                    char rbuf[32];
                    std::snprintf(rbuf, sizeof(rbuf), "%dx%d", ptex->w, ptex->h);
                    const float rsz = font_size * 0.58f;
                    const ImVec2 rts = font->CalcTextSizeA(rsz, FLT_MAX, 0.0f, rbuf);
                    draw_pill_badge(dl, font, rsz,
                                    ImVec2(st1.x - rts.x - rsz * 1.16f - 8.0f, st1.y - rsz * 1.48f - 8.0f),
                                    rbuf, with_alpha(theme.surface, 0.88f), theme.border, theme.text);
                } else if (preview_is_binary) {
                    const char *bm = "Binary file preview unavailable";
                    const ImVec2 bsz = font->CalcTextSizeA(sub_sz, FLT_MAX, 0.0f, bm);
                    dl->AddText(font, sub_sz,
                                ImVec2(st0.x + ((st1.x - st0.x) - bsz.x) * 0.5f,
                                       st0.y + ((st1.y - st0.y) - bsz.y) * 0.5f),
                                u32(theme.text_muted), bm);
                } else {
                    const float code_sz = clampf(font_size * 0.74f, 14.0f, 40.0f);
                    const float lh = code_sz * 1.40f;
                    float py = st0.y + 10.0f;
                    dl->PushClipRect(ImVec2(st0.x + 6.0f, st0.y + 6.0f),
                                     ImVec2(st1.x - 6.0f, st1.y - 6.0f), true);
                    for (size_t li = 0; li < preview_lines.size() && (py + code_sz) <= (st1.y - 8.0f); ++li) {
                        const std::string &ln = preview_lines[li];
                        if (fe.is_dir) {
                            const ImVec4 col = (ln.rfind("[dir] ", 0) == 0) ? theme.warn : with_alpha(theme.text, 0.88f);
                            draw_text_ellipsis(dl, font, code_sz, ImVec2(st0.x + 12.0f, py),
                                               (st1.x - st0.x) - 24.0f, u32(col), ln);
                        } else if (fe.is_code) {
                            draw_syntax_line(dl, font, code_sz, ImVec2(st0.x + 12.0f, py),
                                             (st1.x - st0.x) - 24.0f, ln, theme);
                        } else {
                            draw_text_ellipsis(dl, font, code_sz, ImVec2(st0.x + 12.0f, py),
                                               (st1.x - st0.x) - 24.0f, u32(with_alpha(theme.text, 0.88f)), ln);
                        }
                        py += lh;
                    }
                    dl->PopClipRect();
                }
            }
        }

        /* Footer */
        const float fy = cmax.y - pad_y - footer_h;
        dl->AddLine(ImVec2(ix0, fy - 6.0f), ImVec2(ix1, fy - 6.0f), u32(with_alpha(theme.border, 0.55f)), 1.0f);
        const float hint_sz = font_size * 0.64f;
        const float kh = hint_sz * 1.42f;
        const float ky = fy + (footer_h - kh) * 0.5f;
        const float ly = fy + (footer_h - hint_sz) * 0.5f;
        float lx = ix0;
        auto leg = [&](const char *k, const char *d) {
            const float kw = std::max(kh, font->CalcTextSizeA(hint_sz, FLT_MAX, 0.0f, k).x + hint_sz * 0.84f);
            const ImVec2 dsz = font->CalcTextSizeA(hint_sz, FLT_MAX, 0.0f, d);
            if (lx + kw + dsz.x + 22.0f > ix1 - 120.0f) return;
            draw_keycap(dl, font, hint_sz, ImVec2(lx, ky), k, theme);
            lx += kw + 6.0f;
            dl->AddText(font, hint_sz, ImVec2(lx, ly), u32(theme.text_muted), d);
            lx += dsz.x + 14.0f;
        };
        leg("h/l", "Back/Open");
        leg("/", "Filter");
        leg(".", "Hidden");
        leg("Enter", cfg.pick_dirs && !cfg.pick_files ? "Select Dir" : "Open/Pick");
        leg("^T", "Theme");
        leg("^Y", "Style");
        leg("Esc", "Cancel");

        const bool toast_visible = draw_theme_toast(dl, font, font_size, cmin, cmax,
                                                    theme, theme_idx, theme_toast_ms, now_ms, theme_toast_saved);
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
        const bool animating = any_animating || toast_visible || ensure_focus_visible || (settle_frames > 0);
        if (animating) {
            const Uint64 el = SDL_GetTicks() - frame_start_ms;
            if (el < 16 && wait_for_input_ms((int)(16 - el), &pending_ev, nullptr, -1)) has_pending_ev = true;
        } else if (search_open) {
            const Uint64 bkt = SDL_GetTicks() / 530;
            while (!done) {
                const Uint64 cm = SDL_GetTicks();
                if ((cm / 530) != bkt) break;
                bool tw = false;
                if (wait_for_input_ms(std::min(80, std::max(15, 530 - (int)(cm % 530))), &pending_ev, &tw, -1)) {
                    has_pending_ev = true; break;
                }
                if (tw) { settle_frames = std::max(settle_frames, 8); break; }
            }
        } else {
            while (!done) {
                bool tw = false;
                if (wait_for_input_ms(120, &pending_ev, &tw, -1)) { has_pending_ev = true; break; }
                if (tw) { settle_frames = std::max(settle_frames, 8); break; }
            }
        }
    }

    SDL_StopTextInput(window);
    if (cancelled || !confirmed) return kExitCancel;
    return write_text_result(cfg, chosen_path);
}

/* -------------------------------------------------------------------------
 * 2. Retina CSV/TSV Table (`sdlk table` / `sdlk gum table`)
 * ------------------------------------------------------------------------- */

struct TableRow {
    std::string raw;
    std::vector<std::string> cells;
};

static std::vector<std::string> split_delimited_row(const std::string &line, char sep)
{
    std::vector<std::string> cols;
    std::string cur;
    bool in_quotes = false;
    for (size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (in_quotes) {
            if (c == '"') {
                if (i + 1 < line.size() && line[i + 1] == '"') {
                    cur.push_back('"');
                    ++i;
                } else {
                    in_quotes = false;
                }
            } else {
                cur.push_back(c);
            }
        } else {
            if (c == '"' && cur.empty()) {
                in_quotes = true;
            } else if (c == sep) {
                cols.push_back(cur);
                cur.clear();
            } else {
                cur.push_back(c);
            }
        }
    }
    cols.push_back(cur);
    return cols;
}

static int run_table_mode(const AskConfig &cfg, const AskTheme &initial_theme,
                          SDL_Window *window, SDL_Renderer *renderer,
                          ImFont *font, float font_size)
{
    const float base_font_size = font_size;
    AskTheme theme = initial_theme;
    int theme_idx = theme_index_for_name(cfg.theme);
    Uint64 theme_toast_ms = 0;
    bool theme_toast_saved = false;
    GlassFrameCache glass_cache;

    const char sep = cfg.separator.empty() ? ',' : cfg.separator[0];
    const std::string content = read_entire_file(cfg.input_path);
    std::vector<std::string> headers;
    std::vector<TableRow> rows;
    {
        size_t pos = 0;
        bool first = true;
        while (pos < content.size()) {
            size_t nl = content.find('\n', pos);
            if (nl == std::string::npos) nl = content.size();
            std::string ln = content.substr(pos, nl - pos);
            if (!ln.empty() && ln.back() == '\r') ln.pop_back();
            pos = (nl < content.size()) ? (nl + 1) : nl;
            if (ln.empty()) continue;
            auto cells = split_delimited_row(ln, sep);
            if (first) {
                headers = std::move(cells);
                first = false;
            } else {
                TableRow tr;
                tr.raw = ln;
                tr.cells = std::move(cells);
                rows.push_back(std::move(tr));
            }
        }
    }
    const size_t ncols = std::max((size_t)1, headers.size());
    for (auto &r : rows) {
        if (r.cells.size() < ncols) r.cells.resize(ncols);
    }
    if (headers.empty()) headers.push_back("Value");

    bool search_open = cfg.start_filter;
    bool swallow_next_slash = false;
    std::string search_query;
    int sort_col = -1;
    bool sort_asc = true;
    int focus_pos = rows.empty() ? -1 : 0;
    bool ensure_focus_visible = true;
    float anim_focus_y = -1.0f;
    float target_scroll_y = 0.0f;
    bool scroll_target_active = false;
    Uint64 last_tick_ms = SDL_GetTicks();

    auto build_vis = [&]() -> std::vector<int> {
        std::vector<int> idx;
        idx.reserve(rows.size());
        for (size_t i = 0; i < rows.size(); ++i) {
            if (search_query.empty()) {
                idx.push_back((int)i);
            } else {
                bool ok = false;
                for (size_t c = 0; c < ncols; ++c) {
                    if (fuzzy_match(search_query, rows[i].cells[c], "").matched) {
                        ok = true; break;
                    }
                }
                if (ok) idx.push_back((int)i);
            }
        }
        if (sort_col >= 0 && (size_t)sort_col < ncols) {
            std::stable_sort(idx.begin(), idx.end(), [&](int a, int b) {
                const std::string &sa = rows[(size_t)a].cells[(size_t)sort_col];
                const std::string &sb = rows[(size_t)b].cells[(size_t)sort_col];
                char *ea = nullptr, *eb = nullptr;
                const double da = std::strtod(sa.c_str(), &ea);
                const double db = std::strtod(sb.c_str(), &eb);
                const bool num = (ea && *ea == '\0' && !sa.empty() && eb && *eb == '\0' && !sb.empty());
                if (num) return sort_asc ? (da < db) : (da > db);
                return sort_asc ? (sa < sb) : (sa > sb);
            });
        }
        return idx;
    };

    SDL_StartTextInput(window);
    bool done = false, confirmed = false, cancelled = false;
    bool has_pending_ev = false;
    SDL_Event pending_ev{};
    int settle_frames = cfg.static_print ? 1 : 4;

    while (!done) {
        const Uint64 frame_start_ms = SDL_GetTicks();
        std::vector<int> vis = build_vis();
        if (vis.empty()) focus_pos = -1;
        else focus_pos = std::max(0, std::min(focus_pos, (int)vis.size() - 1));

        auto handle_ev = [&](const SDL_Event &ev) {
            settle_frames = 3;
            ImGui_ImplSDL3_ProcessEvent(&ev);
            if (ev.type == SDL_EVENT_QUIT) {
                cancelled = true; done = true;
            } else if (ev.type == SDL_EVENT_TEXT_INPUT) {
                if (search_open && ev.text.text && ev.text.text[0]) {
                    const char *t = ev.text.text;
                    if (swallow_next_slash && t[0] == '/' && t[1] == '\0') swallow_next_slash = false;
                    else {
                        for (const char *p = t; *p; ++p) {
                            if ((unsigned char)*p >= 0x20 && (unsigned char)*p < 0x7F && search_query.size() < 64)
                                search_query.push_back(*p);
                        }
                        vis = build_vis();
                        focus_pos = vis.empty() ? -1 : 0;
                        ensure_focus_visible = true;
                    }
                }
            } else if (ev.type == SDL_EVENT_KEY_DOWN) {
                const SDL_Keycode key = ev.key.key;
                const SDL_Keymod mod = ev.key.mod;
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
                } else if (search_open && key == SDLK_U && (mod & SDL_KMOD_CTRL)) {
                    search_query.clear();
                    vis = build_vis();
                    focus_pos = vis.empty() ? -1 : 0;
                } else if (key == SDLK_ESCAPE) {
                    if (search_open && !search_query.empty()) {
                        search_query.clear();
                        if (!cfg.start_filter) search_open = false;
                    } else if (search_open && !cfg.start_filter) {
                        search_open = false;
                    } else {
                        cancelled = true; done = true;
                    }
                } else if (key == SDLK_UP || (!search_open && key == SDLK_K)) {
                    if (!vis.empty()) { focus_pos = (focus_pos <= 0) ? ((int)vis.size() - 1) : (focus_pos - 1); ensure_focus_visible = true; }
                } else if (key == SDLK_DOWN || (!search_open && key == SDLK_J)) {
                    if (!vis.empty()) { focus_pos = (focus_pos + 1) % (int)vis.size(); ensure_focus_visible = true; }
                } else if (key == SDLK_PAGEUP) {
                    if (!vis.empty()) { focus_pos = std::max(0, focus_pos - 8); ensure_focus_visible = true; }
                } else if (key == SDLK_PAGEDOWN) {
                    if (!vis.empty()) { focus_pos = std::min((int)vis.size() - 1, focus_pos + 8); ensure_focus_visible = true; }
                } else if (key == SDLK_HOME || (!search_open && key == SDLK_G && !(mod & SDL_KMOD_SHIFT))) {
                    if (!vis.empty()) { focus_pos = 0; ensure_focus_visible = true; }
                } else if (key == SDLK_END || (!search_open && key == SDLK_G && (mod & SDL_KMOD_SHIFT))) {
                    if (!vis.empty()) { focus_pos = (int)vis.size() - 1; ensure_focus_visible = true; }
                } else if (!search_open && (key == SDLK_SLASH || (key == SDLK_F && (mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI))))) {
                    search_open = true; search_query.clear();
                    if (key == SDLK_SLASH) swallow_next_slash = true;
                } else if (search_open && key == SDLK_BACKSPACE) {
                    if (!search_query.empty()) {
                        search_query.pop_back();
                        vis = build_vis();
                        focus_pos = vis.empty() ? -1 : 0;
                    } else if (!cfg.start_filter) {
                        search_open = false;
                    }
                } else if (key == SDLK_RETURN || key == SDLK_KP_ENTER) {
                    if (focus_pos >= 0 && focus_pos < (int)vis.size()) {
                        confirmed = true; done = true;
                    }
                }
            }
        };

        if (!cfg.static_print) {
            if (has_pending_ev) { has_pending_ev = false; handle_ev(pending_ev); }
            SDL_Event ev;
            while (SDL_PollEvent(&ev)) handle_ev(ev);
        }

        vis = build_vis();
        if (vis.empty()) focus_pos = -1;
        else focus_pos = std::max(0, std::min(focus_pos, (int)vis.size() - 1));

        const Uint64 now_ms = SDL_GetTicks();
        const float dt = clampf((float)(now_ms - last_tick_ms) / 1000.0f, 0.001f, 0.1f);
        last_tick_ms = now_ms;
        bool any_animating = false;

        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        font = font_for_style(g_ui_style, g_era_fonts.sans ? g_era_fonts.sans : font);

        const ImGuiViewport *vp = ImGui::GetMainViewport();
        font_size = responsive_font_size(cfg, base_font_size, (int)vp->WorkSize.x, (int)vp->WorkSize.y);
        ImGui::SetNextWindowPos(vp->WorkPos);
        ImGui::SetNextWindowSize(vp->WorkSize);
        ImGui::Begin("##table_canvas", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoBackground);

        ImDrawList *dl = ImGui::GetWindowDrawList();
        const float ideal_card_h = clampf(font_size * 8.2f + (search_open ? font_size * 2.0f : 0.0f) +
                                          (float)std::max(4, (int)vis.size()) * (font_size * 1.50f),
                                          font_size * 14.0f, font_size * 34.0f);
        ImVec2 cmin, cmax;
        compute_glass_card_bounds(vp->WorkPos, vp->WorkSize, cmin, cmax, ideal_card_h);
        const float cw = cmax.x - cmin.x;
        const float ch = cmax.y - cmin.y;
        const float pad_x = clampf(cw * 0.028f, 18.0f, 32.0f);
        const float pad_y = clampf(ch * 0.028f, 14.0f, 26.0f);
        const float ix0 = cmin.x + pad_x, ix1 = cmax.x - pad_x;
        float y = cmin.y + pad_y;

        /* Header */
        const float title_sz = font_size * 1.12f;
        const float badge_sz = font_size * 0.64f;
        char rbuf[40];
        std::snprintf(rbuf, sizeof(rbuf), "%zu rows · %zu cols", vis.size(), ncols);
        const ImVec2 rsz = font->CalcTextSizeA(badge_sz, FLT_MAX, 0.0f, rbuf);
        const float rx = ix1 - (rsz.x + badge_sz * 1.16f);
        draw_pill_badge(dl, font, badge_sz, ImVec2(rx, y + (title_sz - badge_sz * 1.48f) * 0.5f),
                        rbuf, theme.surface, theme.border, theme.text_muted);

        const float hmark_w = draw_styled_header_mark(dl, ix0, y, title_sz, theme);
        draw_text_ellipsis(dl, font, title_sz, ImVec2(ix0 + hmark_w, y),
                           std::max(80.0f, rx - (ix0 + hmark_w) - 12.0f),
                           u32(theme.text), sanitize_display_text(cfg.question));
        y += title_sz + 8.0f;

        if (search_open) {
            const float s_sz = font_size * 0.78f;
            const float sh = s_sz * 1.65f;
            const ImVec2 sp0(ix0, y), sp1(ix1, y + sh);
            draw_styled_search_bar(dl, sp0, sp1, theme, true);
            draw_vec_icon(dl, ImVec2(sp0.x + sh * 0.50f, sp0.y + sh * 0.50f), s_sz * 0.38f, VecIcon::Search, theme.accent);
            const float qx = sp0.x + sh * 0.94f;
            const float qy = sp0.y + (sh - s_sz) * 0.5f;
            if (search_query.empty()) {
                dl->AddText(font, s_sz, ImVec2(qx, qy), u32(with_alpha(theme.text_muted, 0.72f)), "Filter table across all columns...");
            } else {
                dl->AddText(font, s_sz, ImVec2(qx, qy), u32(theme.text), search_query.c_str());
            }
            const ImVec2 qsz = font->CalcTextSizeA(s_sz, FLT_MAX, 0.0f, search_query.c_str());
            const bool caret_on = (((now_ms / 530) & 1) == 0);
            dl->AddLine(ImVec2(qx + qsz.x + 2.0f, sp0.y + sh * 0.24f),
                        ImVec2(qx + qsz.x + 2.0f, sp0.y + sh * 0.76f),
                        u32(with_alpha(theme.accent, caret_on ? 0.96f : 0.16f)), 2.0f);
            y += sh + 8.0f;
        }

        const float footer_h = cfg.static_print ? 0.0f : std::max(font_size * 1.45f, 38.0f);
        const float tbl_bot = cmax.y - pad_y - (cfg.static_print ? 0.0f : (footer_h + 10.0f));
        const ImVec2 t0(ix0, y), t1(ix1, tbl_bot);
        draw_styled_well(dl, t0, t1, theme, false);

        /* Compute proportional column widths from actual header + sample cell widths */
        const float cell_sz = font_size * 0.90f;
        const float hdr_sz = font_size * 0.82f;
        const float inner_tbl_w = (t1.x - t0.x) - 20.0f;
        std::vector<float> col_w(ncols, 80.0f);
        float sum_w = 0.0f;
        const size_t sample_n = std::min(rows.size(), (size_t)80);
        for (size_t c = 0; c < ncols; ++c) {
            float mw = font->CalcTextSizeA(hdr_sz, FLT_MAX, 0.0f, headers[c].c_str()).x + 36.0f;
            for (size_t i = 0; i < sample_n; ++i) {
                const float w = font->CalcTextSizeA(cell_sz, FLT_MAX, 0.0f, rows[i].cells[c].c_str()).x + 26.0f;
                if (w > mw) mw = w;
            }
            col_w[c] = clampf(mw, 64.0f, inner_tbl_w * 0.48f);
            sum_w += col_w[c];
        }
        if (sum_w > 1.0f) {
            const float sc = inner_tbl_w / sum_w;
            for (size_t c = 0; c < ncols; ++c) col_w[c] *= sc;
        }

        /* Sticky Header Bar (clickable to sort column!) */
        const float hdr_h = hdr_sz * 2.05f;
        if (style_is_beveled(g_ui_style)) {
            dl->AddRectFilled(ImVec2(t0.x + 2.0f, t0.y + 2.0f), ImVec2(t1.x - 2.0f, t0.y + hdr_h),
                              u32(theme.surface), 0.0f);
            draw_bevel_3d(dl, ImVec2(t0.x + 2.0f, t0.y + 2.0f), ImVec2(t1.x - 2.0f, t0.y + hdr_h),
                          true, theme.is_light, 1.5f);
        } else if (g_ui_style == UiStyle::Brutal || g_ui_style == UiStyle::Eink || g_ui_style == UiStyle::Gem) {
            dl->AddRectFilled(ImVec2(t0.x + 2.0f, t0.y + 2.0f), ImVec2(t1.x - 2.0f, t0.y + hdr_h),
                              u32(theme.surface), 0.0f);
            dl->AddLine(ImVec2(t0.x, t0.y + hdr_h), ImVec2(t1.x, t0.y + hdr_h),
                        theme.is_light ? IM_COL32(0, 0, 0, 255) : IM_COL32(236, 240, 246, 255),
                        g_ui_style == UiStyle::Brutal ? 2.2f : 1.5f);
        } else if (g_ui_style == UiStyle::Neon || g_ui_style == UiStyle::Blueprint || g_ui_style == UiStyle::Scope) {
            dl->AddRectFilled(ImVec2(t0.x + 10.0f, t0.y + 1.0f), ImVec2(t1.x - 10.0f, t0.y + hdr_h),
                              u32(with_alpha(theme.accent, 0.14f)), 0.0f);
            dl->AddLine(ImVec2(t0.x + 4.0f, t0.y + hdr_h), ImVec2(t1.x - 4.0f, t0.y + hdr_h),
                        u32(with_alpha(theme.accent2, 0.72f)), 1.2f);
        } else if (style_is_editorial(g_ui_style)) {
            dl->AddLine(ImVec2(t0.x, t0.y + hdr_h), ImVec2(t1.x, t0.y + hdr_h),
                        u32(with_alpha(theme.border, 0.75f)), 1.0f);
        } else {
            const float hr = (g_ui_style == UiStyle::Mica || g_ui_style == UiStyle::Omarchy || g_ui_style == UiStyle::Teenage) ? 6.0f : 14.0f;
            dl->AddRectFilled(ImVec2(t0.x + 1.0f, t0.y + 1.0f), ImVec2(t1.x - 1.0f, t0.y + hdr_h),
                              u32(theme.surface), hr, ImDrawFlags_RoundCornersTop);
            dl->AddLine(ImVec2(t0.x + 1.0f, t0.y + hdr_h), ImVec2(t1.x - 1.0f, t0.y + hdr_h),
                        u32(theme.border), 1.0f);
        }
        float cx = t0.x + 10.0f;
        for (size_t c = 0; c < ncols; ++c) {
            if (!cfg.static_print) {
                ImGui::SetCursorScreenPos(ImVec2(cx, t0.y + 2.0f));
                char hid[32];
                std::snprintf(hid, sizeof(hid), "##th_%zu", c);
                if (ImGui::InvisibleButton(hid, ImVec2(col_w[c], hdr_h - 4.0f))) {
                    if (sort_col == (int)c) sort_asc = !sort_asc;
                    else { sort_col = (int)c; sort_asc = true; }
                }
            }
            std::string hlbl = sanitize_display_text(headers[c]);
            if (sort_col == (int)c) hlbl += (sort_asc ? " ^" : " v");
            draw_text_ellipsis(dl, font, hdr_sz, ImVec2(cx + 8.0f, t0.y + (hdr_h - hdr_sz) * 0.5f),
                               col_w[c] - 14.0f,
                               u32((sort_col == (int)c) ? theme.accent : theme.text_muted), hlbl);
            if (c + 1 < ncols) {
                dl->AddLine(ImVec2(cx + col_w[c], t0.y + 6.0f), ImVec2(cx + col_w[c], t0.y + hdr_h - 6.0f),
                            u32(with_alpha(theme.border, 0.55f)), 1.0f);
            }
            cx += col_w[c];
        }

        /* Viewport-Culled Table Rows */
        const float view_h = std::max(24.0f, (t1.y - t0.y) - hdr_h - 8.0f);
        ImGui::SetCursorScreenPos(ImVec2(t0.x + 6.0f, t0.y + hdr_h + 4.0f));
        ImGui::BeginChild("##table_rows", ImVec2((t1.x - t0.x) - 16.0f, view_h),
                          0, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar);
        ImDrawList *rdl = ImGui::GetWindowDrawList();
        const float row_h = cell_sz * 1.85f;
        const float row_gap = 2.0f;
        const float row_step = row_h + row_gap;
        const ImVec2 orig = ImGui::GetCursorScreenPos();
        const float total_h = vis.empty() ? 0.0f : ((float)vis.size() * row_step - row_gap);
        if (total_h > 0.0f) ImGui::Dummy(ImVec2(inner_tbl_w, total_h));

        const float max_sy = std::max(0.0f, total_h - view_h);
        if (!cfg.static_print && focus_pos >= 0 && ensure_focus_visible) {
            const float ly = (float)focus_pos * row_step;
            const float sy = ImGui::GetScrollY();
            if (ly - row_h * 0.4f < sy) {
                target_scroll_y = clampf(ly - view_h * 0.35f, 0.0f, max_sy);
                scroll_target_active = true;
            } else if (ly + row_h * 1.4f > sy + view_h) {
                target_scroll_y = clampf(ly + row_h - view_h * 0.65f, 0.0f, max_sy);
                scroll_target_active = true;
            }
            ensure_focus_visible = false;
        }
        const float target_fy = (!cfg.static_print && focus_pos >= 0) ? (orig.y + (float)focus_pos * row_step) : -1.0f;
        if (target_fy >= 0.0f) {
            if (anim_focus_y < 0.0f) anim_focus_y = target_fy;
            else {
                anim_focus_y += (target_fy - anim_focus_y) * (1.0f - std::exp(-24.0f * dt));
                if (std::fabs(target_fy - anim_focus_y) < 0.3f) anim_focus_y = target_fy;
                else any_animating = true;
            }
        }

        const float sy = ImGui::GetScrollY();
        const size_t k0 = (sy > 0.0f) ? std::min(vis.size(), (size_t)std::floor(sy / row_step)) : 0;
        const size_t k1 = std::min(vis.size(), (size_t)std::ceil((sy + view_h) / row_step) + 1);

        if (target_fy >= 0.0f) {
            const ImVec2 fp0(orig.x, anim_focus_y), fp1(orig.x + inner_tbl_w, anim_focus_y + row_h);
            draw_styled_focus_row(rdl, fp0, fp1, theme);
        }

        for (size_t k = k0; k < k1; ++k) {
            const TableRow &tr = rows[(size_t)vis[k]];
            const bool is_foc = (!cfg.static_print && (int)k == focus_pos);
            const ImVec2 rp(orig.x, orig.y + (float)k * row_step);
            const ImVec2 rp1(rp.x + inner_tbl_w, rp.y + row_h);
            if (!cfg.static_print) {
                ImGui::SetCursorScreenPos(rp);
                char rid[32];
                std::snprintf(rid, sizeof(rid), "##tr_%zu", k);
                if (ImGui::InvisibleButton(rid, ImVec2(inner_tbl_w, row_h))) focus_pos = (int)k;
                if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    focus_pos = (int)k; confirmed = true; done = true;
                }
            }
            if (!is_foc && (k % 2 == 1) && !style_is_editorial(g_ui_style)) {
                const float zr = style_is_sharp(g_ui_style) ? 0.0f : 5.0f;
                rdl->AddRectFilled(rp, rp1, u32(with_alpha(theme.surface, g_ui_style == UiStyle::Neon ? 0.18f : 0.36f)), zr);
            }
            float rx_c = rp.x + (g_ui_style == UiStyle::Neon ? 12.0f : 4.0f);
            for (size_t c = 0; c < ncols; ++c) {
                const ImVec4 col = is_foc ? theme.text : (c == 0 ? theme.text : with_alpha(theme.text, 0.86f));
                draw_text_ellipsis(rdl, font, cell_sz, ImVec2(rx_c + 8.0f, rp.y + (row_h - cell_sz) * 0.5f),
                                   col_w[c] - 14.0f, u32(col), sanitize_display_text(tr.cells[c]));
                rx_c += col_w[c];
            }
        }

        float lsy = ImGui::GetScrollY();
        const float lsm = ImGui::GetScrollMaxY();
        if (scroll_target_active) {
            if (std::fabs(ImGui::GetIO().MouseWheel) > 0.01f) scroll_target_active = false;
            else {
                const float ct = clampf(target_scroll_y, 0.0f, lsm);
                float nsy = lsy + (ct - lsy) * (1.0f - std::exp(-18.0f * dt));
                if (std::fabs(ct - nsy) < 0.6f) { nsy = ct; scroll_target_active = false; }
                else any_animating = true;
                ImGui::SetScrollY(nsy);
                lsy = nsy;
            }
        }
        ImGui::EndChild();

        if (lsm > 1.0f) {
            const float sb_w = 4.0f, sb_x0 = t1.x - 7.5f, sb_y0 = t0.y + hdr_h + 6.0f, sb_y1 = t1.y - 8.0f;
            const float th = std::max(20.0f, sb_y1 - sb_y0);
            const float thumb = clampf(th * clampf(view_h / (view_h + lsm), 0.10f, 1.0f), 20.0f, th);
            const float ty0 = sb_y0 + (th - thumb) * clampf(lsy / lsm, 0.0f, 1.0f);
            dl->AddRectFilled(ImVec2(sb_x0, sb_y0), ImVec2(sb_x0 + sb_w, sb_y1), u32(with_alpha(theme.border, 0.35f)), 2.0f);
            dl->AddRectFilled(ImVec2(sb_x0, ty0), ImVec2(sb_x0 + sb_w, ty0 + thumb), u32(with_alpha(theme.accent, 0.78f)), 2.0f);
        }

        if (!cfg.static_print) {
            const float fy = cmax.y - pad_y - footer_h;
            dl->AddLine(ImVec2(ix0, fy - 6.0f), ImVec2(ix1, fy - 6.0f), u32(with_alpha(theme.border, 0.55f)), 1.0f);
            const float hint_sz = font_size * 0.64f;
            const float kh = hint_sz * 1.42f;
            const float ky = fy + (footer_h - kh) * 0.5f;
            const float ly = fy + (footer_h - hint_sz) * 0.5f;
            float lx = ix0;
            auto leg = [&](const char *k, const char *d) {
                const float kw = std::max(kh, font->CalcTextSizeA(hint_sz, FLT_MAX, 0.0f, k).x + hint_sz * 0.84f);
                const ImVec2 dsz = font->CalcTextSizeA(hint_sz, FLT_MAX, 0.0f, d);
                if (lx + kw + dsz.x + 22.0f > ix1 - 80.0f) return;
                draw_keycap(dl, font, hint_sz, ImVec2(lx, ky), k, theme);
                lx += kw + 6.0f;
                dl->AddText(font, hint_sz, ImVec2(lx, ly), u32(theme.text_muted), d);
                lx += dsz.x + 14.0f;
            };
            leg("j/k", "Move");
            leg("/", "Filter");
            leg("Click", "Sort Col");
            leg("Enter", "Select Row");
            leg("^T", "Theme");
            leg("^Y", "Style");
            leg("Esc", "Cancel");
        }

        const bool toast_visible = draw_theme_toast(dl, font, font_size, cmin, cmax,
                                                    theme, theme_idx, theme_toast_ms, now_ms, theme_toast_saved);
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

        if (cfg.static_print) {
            static int t_static_frames = 0;
            if (++t_static_frames >= 2) {
                t_static_frames = 0;
                confirmed = true;
                break;
            }
            continue;
        }
        if (done) break;
        if (settle_frames > 0) --settle_frames;
        const bool animating = any_animating || toast_visible || ensure_focus_visible || (settle_frames > 0);
        if (animating) {
            const Uint64 el = SDL_GetTicks() - frame_start_ms;
            if (el < 16 && wait_for_input_ms((int)(16 - el), &pending_ev, nullptr, -1)) has_pending_ev = true;
        } else if (search_open) {
            const Uint64 bkt = SDL_GetTicks() / 530;
            while (!done) {
                const Uint64 cm = SDL_GetTicks();
                if ((cm / 530) != bkt) break;
                bool tw = false;
                if (wait_for_input_ms(std::min(80, std::max(15, 530 - (int)(cm % 530))), &pending_ev, &tw, -1)) {
                    has_pending_ev = true; break;
                }
                if (tw) { settle_frames = std::max(settle_frames, 8); break; }
            }
        } else {
            while (!done) {
                bool tw = false;
                if (wait_for_input_ms(120, &pending_ev, &tw, -1)) { has_pending_ev = true; break; }
                if (tw) { settle_frames = std::max(settle_frames, 8); break; }
            }
        }
    }

    SDL_StopTextInput(window);
    if (cfg.static_print) return 0;
    if (cancelled || !confirmed) return kExitCancel;
    std::vector<int> vis = build_vis();
    if (focus_pos < 0 || focus_pos >= (int)vis.size()) return kExitCancel;
    return write_text_result(cfg, rows[(size_t)vis[(size_t)focus_pos]].raw);
}

/* -------------------------------------------------------------------------
 * 3. Retina Multi-Line Editor (`sdlk write` / `sdlk gum write`)
 * ------------------------------------------------------------------------- */

static std::string strip_ansi_sgr(const std::string &in)
{
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '\x1b' && i + 1 < in.size() && in[i + 1] == '[') {
            i += 2;
            while (i < in.size() && !((in[i] >= 'A' && in[i] <= 'Z') || (in[i] >= 'a' && in[i] <= 'z'))) {
                ++i;
            }
            continue;
        }
        if (in[i] == '\r') continue;
        if (in[i] == '\t') { out += "  "; continue; }
        out.push_back(in[i]);
    }
    return out;
}

static int run_write_mode(const AskConfig &cfg, const AskTheme &initial_theme,
                          SDL_Window *window, SDL_Renderer *renderer,
                          ImFont *font, float font_size)
{
    const float base_font_size = font_size;
    AskTheme theme = initial_theme;
    int theme_idx = theme_index_for_name(cfg.theme);
    Uint64 theme_toast_ms = 0;
    bool theme_toast_saved = false;
    GlassFrameCache glass_cache;

    std::vector<std::string> lines;
    {
        std::string init = !cfg.initial_value.empty() ? cfg.initial_value : read_entire_file(cfg.input_path);
        size_t pos = 0;
        while (pos <= init.size()) {
            size_t nl = init.find('\n', pos);
            std::string seg = (nl == std::string::npos) ? init.substr(pos) : init.substr(pos, nl - pos);
            if (!seg.empty() && seg.back() == '\r') seg.pop_back();
            lines.push_back(seg);
            if (nl == std::string::npos) break;
            pos = nl + 1;
        }
        if (lines.empty()) lines.push_back("");
    }

    int cur_row = (int)lines.size() - 1;
    int cur_col = (int)lines[(size_t)cur_row].size();
    bool ensure_cur_visible = true;

    auto total_chars = [&]() -> size_t {
        size_t c = 0;
        for (size_t i = 0; i < lines.size(); ++i) {
            c += lines[i].size() + ((i + 1 < lines.size()) ? 1 : 0);
        }
        return c;
    };

    auto insert_text = [&](const char *txt) {
        if (!txt) return;
        for (const char *p = txt; *p; ++p) {
            const unsigned char c = (unsigned char)*p;
            if (cfg.char_limit > 0 && (int)total_chars() >= cfg.char_limit) break;
            if (c == '\r') continue;
            if (c == '\n') {
                std::string tail = lines[(size_t)cur_row].substr((size_t)cur_col);
                lines[(size_t)cur_row].erase((size_t)cur_col);
                lines.insert(lines.begin() + cur_row + 1, tail);
                ++cur_row;
                cur_col = 0;
            } else if (c == '\t') {
                lines[(size_t)cur_row].insert((size_t)cur_col, "  ");
                cur_col += 2;
            } else if (c >= 0x20) {
                lines[(size_t)cur_row].insert((size_t)cur_col, 1, (char)c);
                ++cur_col;
            }
        }
        ensure_cur_visible = true;
    };

    SDL_StartTextInput(window);
    bool done = false, confirmed = false, cancelled = false;
    bool has_pending_ev = false;
    SDL_Event pending_ev{};
    int settle_frames = 4;

    while (!done) {
        const Uint64 frame_start_ms = SDL_GetTicks();
        auto handle_ev = [&](const SDL_Event &ev) {
            settle_frames = 3;
            ImGui_ImplSDL3_ProcessEvent(&ev);
            if (ev.type == SDL_EVENT_QUIT) {
                cancelled = true; done = true;
            } else if (ev.type == SDL_EVENT_TEXT_INPUT) {
                insert_text(ev.text.text);
            } else if (ev.type == SDL_EVENT_KEY_DOWN) {
                const SDL_Keycode key = ev.key.key;
                const SDL_Keymod mod = ev.key.mod;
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
                } else if (key == SDLK_ESCAPE) {
                    cancelled = true; done = true;
                } else if ((key == SDLK_D && (mod & SDL_KMOD_CTRL)) ||
                           ((key == SDLK_RETURN || key == SDLK_KP_ENTER) && (mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)))) {
                    confirmed = true; done = true;
                } else if (key == SDLK_V && (mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI))) {
                    char *clip = SDL_GetClipboardText();
                    if (clip) { insert_text(clip); SDL_free(clip); }
                } else if (key == SDLK_U && (mod & SDL_KMOD_CTRL)) {
                    lines[(size_t)cur_row].erase(0, (size_t)cur_col);
                    cur_col = 0;
                } else if (key == SDLK_K && (mod & SDL_KMOD_CTRL)) {
                    lines[(size_t)cur_row].erase((size_t)cur_col);
                } else if (key == SDLK_RETURN || key == SDLK_KP_ENTER) {
                    insert_text("\n");
                } else if (key == SDLK_TAB) {
                    insert_text("  ");
                } else if (key == SDLK_BACKSPACE) {
                    if (cur_col > 0) {
                        lines[(size_t)cur_row].erase((size_t)(cur_col - 1), 1);
                        --cur_col;
                    } else if (cur_row > 0) {
                        const int prev_len = (int)lines[(size_t)(cur_row - 1)].size();
                        lines[(size_t)(cur_row - 1)] += lines[(size_t)cur_row];
                        lines.erase(lines.begin() + cur_row);
                        --cur_row;
                        cur_col = prev_len;
                    }
                    ensure_cur_visible = true;
                } else if (key == SDLK_DELETE) {
                    if (cur_col < (int)lines[(size_t)cur_row].size()) {
                        lines[(size_t)cur_row].erase((size_t)cur_col, 1);
                    } else if (cur_row + 1 < (int)lines.size()) {
                        lines[(size_t)cur_row] += lines[(size_t)(cur_row + 1)];
                        lines.erase(lines.begin() + cur_row + 1);
                    }
                } else if (key == SDLK_LEFT) {
                    if (cur_col > 0) --cur_col;
                    else if (cur_row > 0) { --cur_row; cur_col = (int)lines[(size_t)cur_row].size(); }
                    ensure_cur_visible = true;
                } else if (key == SDLK_RIGHT) {
                    if (cur_col < (int)lines[(size_t)cur_row].size()) ++cur_col;
                    else if (cur_row + 1 < (int)lines.size()) { ++cur_row; cur_col = 0; }
                    ensure_cur_visible = true;
                } else if (key == SDLK_UP) {
                    if (cur_row > 0) {
                        --cur_row;
                        cur_col = std::min(cur_col, (int)lines[(size_t)cur_row].size());
                        ensure_cur_visible = true;
                    }
                } else if (key == SDLK_DOWN) {
                    if (cur_row + 1 < (int)lines.size()) {
                        ++cur_row;
                        cur_col = std::min(cur_col, (int)lines[(size_t)cur_row].size());
                        ensure_cur_visible = true;
                    }
                } else if (key == SDLK_HOME || (key == SDLK_A && (mod & SDL_KMOD_CTRL))) {
                    cur_col = 0;
                } else if (key == SDLK_END || (key == SDLK_E && (mod & SDL_KMOD_CTRL))) {
                    cur_col = (int)lines[(size_t)cur_row].size();
                }
            }
        };

        if (has_pending_ev) { has_pending_ev = false; handle_ev(pending_ev); }
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) handle_ev(ev);

        const Uint64 now_ms = SDL_GetTicks();
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        font = font_for_style(g_ui_style, g_era_fonts.sans ? g_era_fonts.sans : font);

        const ImGuiViewport *vp = ImGui::GetMainViewport();
        font_size = responsive_font_size(cfg, base_font_size, (int)vp->WorkSize.x, (int)vp->WorkSize.y);
        ImGui::SetNextWindowPos(vp->WorkPos);
        ImGui::SetNextWindowSize(vp->WorkSize);
        ImGui::Begin("##write_canvas", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoBackground);

        ImDrawList *dl = ImGui::GetWindowDrawList();
        const float ideal_card_h = clampf(font_size * 7.8f + (float)std::max(8, (int)lines.size() + 3) * (font_size * 1.46f),
                                          font_size * 17.5f, font_size * 32.0f);
        ImVec2 cmin, cmax;
        compute_glass_card_bounds(vp->WorkPos, vp->WorkSize, cmin, cmax, ideal_card_h);
        const float cw = cmax.x - cmin.x, ch = cmax.y - cmin.y;
        const float pad_x = clampf(cw * 0.030f, 18.0f, 34.0f);
        const float pad_y = clampf(ch * 0.030f, 16.0f, 28.0f);
        const float ix0 = cmin.x + pad_x, ix1 = cmax.x - pad_x;
        float y = cmin.y + pad_y;

        /* Header */
        const float title_sz = font_size * 1.15f;
        const float badge_sz = font_size * 0.64f;
        char cbuf[48];
        if (cfg.char_limit > 0) {
            std::snprintf(cbuf, sizeof(cbuf), "%zu ln · %zu / %d", lines.size(), total_chars(), cfg.char_limit);
        } else {
            std::snprintf(cbuf, sizeof(cbuf), "%zu lines · %zu chars", lines.size(), total_chars());
        }
        const ImVec2 csz = font->CalcTextSizeA(badge_sz, FLT_MAX, 0.0f, cbuf);
        const float rx = ix1 - (csz.x + badge_sz * 1.16f);
        draw_pill_badge(dl, font, badge_sz, ImVec2(rx, y + (title_sz - badge_sz * 1.48f) * 0.5f),
                        cbuf, theme.surface, theme.border, theme.text_muted);

        const float hmark_w = draw_styled_header_mark(dl, ix0, y, title_sz, theme);
        draw_text_ellipsis(dl, font, title_sz, ImVec2(ix0 + hmark_w, y),
                           std::max(80.0f, rx - (ix0 + hmark_w) - 12.0f),
                           u32(theme.text), sanitize_display_text(cfg.question));
        y += title_sz + 4.0f;
        if (!cfg.subtitle.empty()) {
            const float sub_sz = font_size * 0.76f;
            draw_text_ellipsis(dl, font, sub_sz, ImVec2(ix0 + hmark_w, y), (ix1 - ix0) - hmark_w,
                               u32(theme.text_muted), sanitize_display_text(cfg.subtitle));
            y += sub_sz + 4.0f;
        }
        y += 8.0f;

        /* Editor Well */
        const float footer_h = std::max(font_size * 1.58f, 44.0f);
        const float ed_bot = cmax.y - pad_y - footer_h - 10.0f;
        const ImVec2 e0(ix0, y), e1(ix1, ed_bot);
        draw_styled_well(dl, e0, e1, theme, true);

        const float ed_view_h = std::max(40.0f, (e1.y - e0.y) - 16.0f);
        const float ed_sz = font_size * 0.84f;
        const float ln_h = ed_sz * 1.46f;
        const float gutter_w = cfg.show_line_numbers ? (font_size * 2.1f) : 12.0f;

        ImGui::SetCursorScreenPos(ImVec2(e0.x + 8.0f, e0.y + 8.0f));
        ImGui::BeginChild("##write_area", ImVec2((e1.x - e0.x) - 20.0f, ed_view_h),
                          0, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar);
        ImDrawList *edl = ImGui::GetWindowDrawList();
        const float inner_w = ImGui::GetContentRegionAvail().x;
        const ImVec2 orig = ImGui::GetCursorScreenPos();
        const float total_h = (float)lines.size() * ln_h + ln_h;
        ImGui::Dummy(ImVec2(inner_w, total_h));

        /* Click-to-place caret inside editor well */
        if (ImGui::IsWindowHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            const ImVec2 mp = ImGui::GetIO().MousePos;
            const int clicked_row = std::max(0, std::min((int)lines.size() - 1,
                                             (int)std::floor((mp.y - orig.y) / ln_h)));
            cur_row = clicked_row;
            const std::string &ln = lines[(size_t)cur_row];
            const float rel_x = mp.x - (orig.x + gutter_w);
            int best_col = (int)ln.size();
            if (rel_x <= 0.0f) {
                best_col = 0;
            } else {
                float prev_w = 0.0f;
                for (size_t ci = 1; ci <= ln.size(); ++ci) {
                    const float cw_i = font->CalcTextSizeA(ed_sz, FLT_MAX, 0.0f, ln.c_str(), ln.c_str() + ci).x;
                    if (rel_x < (prev_w + cw_i) * 0.5f) {
                        best_col = (int)(ci - 1);
                        break;
                    }
                    prev_w = cw_i;
                }
            }
            cur_col = std::max(0, std::min(best_col, (int)ln.size()));
            ensure_cur_visible = true;
            settle_frames = 3;
        }

        if (ensure_cur_visible) {
            const float cy = (float)cur_row * ln_h;
            const float sy = ImGui::GetScrollY();
            if (cy < sy) ImGui::SetScrollY(cy);
            else if (cy + ln_h > sy + ed_view_h) ImGui::SetScrollY(cy + ln_h - ed_view_h);
            ensure_cur_visible = false;
        }

        const bool empty_all = (lines.size() == 1 && lines[0].empty());
        if (empty_all && !cfg.placeholder.empty()) {
            edl->AddText(font, ed_sz, ImVec2(orig.x + gutter_w, orig.y + (ln_h - ed_sz) * 0.5f),
                         u32(with_alpha(theme.text_muted, 0.65f)),
                         sanitize_display_text(cfg.placeholder).c_str());
        }

        const float sy = ImGui::GetScrollY();
        const size_t r0 = (sy > 0.0f) ? std::min(lines.size(), (size_t)std::floor(sy / ln_h)) : 0;
        const size_t r1 = std::min(lines.size(), (size_t)std::ceil((sy + ed_view_h) / ln_h) + 1);
        for (size_t r = r0; r < r1; ++r) {
            const float ry = orig.y + (float)r * ln_h;
            if ((int)r == cur_row) {
                edl->AddRectFilled(ImVec2(orig.x, ry), ImVec2(orig.x + inner_w, ry + ln_h),
                                   u32(with_alpha(theme.accent, theme.is_light ? 0.08f : 0.10f)), 5.0f);
            }
            if (cfg.show_line_numbers) {
                char lnb[16];
                std::snprintf(lnb, sizeof(lnb), "%zu", r + 1);
                const float lnsz = ed_sz * 0.78f;
                const ImVec2 lnts = font->CalcTextSizeA(lnsz, FLT_MAX, 0.0f, lnb);
                edl->AddText(font, lnsz,
                             ImVec2(orig.x + gutter_w - lnts.x - 10.0f, ry + (ln_h - lnsz) * 0.5f),
                             u32((int)r == cur_row ? theme.accent : with_alpha(theme.text_muted, 0.55f)), lnb);
            }
            const std::string disp = sanitize_display_text(lines[r]);
            edl->AddText(font, ed_sz, ImVec2(orig.x + gutter_w, ry + (ln_h - ed_sz) * 0.5f),
                         u32(theme.text), disp.c_str());
            if ((int)r == cur_row) {
                const std::string pfx = sanitize_display_text(lines[r].substr(0, (size_t)cur_col));
                const ImVec2 psz = font->CalcTextSizeA(ed_sz, FLT_MAX, 0.0f, pfx.c_str());
                const bool caret_on = (((now_ms / 530) & 1) == 0);
                const float cx = orig.x + gutter_w + psz.x + 1.0f;
                edl->AddLine(ImVec2(cx, ry + ln_h * 0.16f), ImVec2(cx, ry + ln_h * 0.84f),
                             u32(with_alpha(theme.accent, caret_on ? 0.96f : 0.16f)), 2.2f);
            }
        }
        ImGui::EndChild();

        /* Footer: keycaps + Cancel / Submit pill buttons */
        const float fy = cmax.y - pad_y - footer_h;
        dl->AddLine(ImVec2(ix0, fy - 6.0f), ImVec2(ix1, fy - 6.0f), u32(with_alpha(theme.border, 0.55f)), 1.0f);
        const float btn_h = footer_h * 0.84f;
        const float btn_y = fy + (footer_h - btn_h) * 0.5f;
        const float btn_sz = font_size * 0.80f;
        const float ok_w = 122.0f, cn_w = 96.0f;
        const ImVec2 ok0(ix1 - ok_w, btn_y), ok1(ix1, btn_y + btn_h);
        ImGui::SetCursorScreenPos(ok0);
        if (ImGui::InvisibleButton("##write_submit", ImVec2(ok_w, btn_h))) { confirmed = true; done = true; }
        draw_liquid_bar(dl, ok0, ok1, 1.0f, theme.accent, lerp_col(theme.accent, theme.accent2, 0.65f),
                        theme, (float)now_ms * 0.001f, false, false);
        const ImVec2 ots = font->CalcTextSizeA(btn_sz, FLT_MAX, 0.0f, "Submit");
        dl->AddText(font, btn_sz, ImVec2(ok0.x + (ok_w - ots.x) * 0.5f, ok0.y + (btn_h - ots.y) * 0.5f),
                    u32(theme.accent_text), "Submit");

        const ImVec2 cn0(ok0.x - 10.0f - cn_w, btn_y), cn1(ok0.x - 10.0f, btn_y + btn_h);
        ImGui::SetCursorScreenPos(cn0);
        if (ImGui::InvisibleButton("##write_cancel", ImVec2(cn_w, btn_h))) { cancelled = true; done = true; }
        draw_styled_button(dl, cn0, cn1, theme, false, ImGui::IsItemHovered(), (float)now_ms * 0.001f);
        const ImVec2 cts = font->CalcTextSizeA(btn_sz, FLT_MAX, 0.0f, "Cancel");
        dl->AddText(font, btn_sz, ImVec2(cn0.x + (cn_w - cts.x) * 0.5f, cn0.y + (btn_h - cts.y) * 0.5f),
                    u32(theme.text_muted), "Cancel");

        const float hint_sz = font_size * 0.64f;
        const float kh = hint_sz * 1.42f;
        const float ky = fy + (footer_h - kh) * 0.5f;
        const float ly = fy + (footer_h - hint_sz) * 0.5f;
        float lx = ix0;
        auto leg = [&](const char *k, const char *d) {
            const float kw = std::max(kh, font->CalcTextSizeA(hint_sz, FLT_MAX, 0.0f, k).x + hint_sz * 0.84f);
            const ImVec2 dsz = font->CalcTextSizeA(hint_sz, FLT_MAX, 0.0f, d);
            if (lx + kw + dsz.x + 22.0f > cn0.x - 12.0f) return;
            draw_keycap(dl, font, hint_sz, ImVec2(lx, ky), k, theme);
            lx += kw + 6.0f;
            dl->AddText(font, hint_sz, ImVec2(lx, ly), u32(theme.text_muted), d);
            lx += dsz.x + 14.0f;
        };
        leg("^D", "Submit");
        leg("Enter", "Newline");
        leg("^V", "Paste");
        leg("^T", "Theme");
        leg("^Y", "Style");
        leg("Esc", "Cancel");

        const bool toast_visible = draw_theme_toast(dl, font, font_size, cmin, cmax,
                                                    theme, theme_idx, theme_toast_ms, now_ms, theme_toast_saved);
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
        if (toast_visible || ensure_cur_visible || settle_frames > 0) {
            const Uint64 el = SDL_GetTicks() - frame_start_ms;
            if (el < 16 && wait_for_input_ms((int)(16 - el), &pending_ev, nullptr, -1)) has_pending_ev = true;
        } else {
            const Uint64 bkt = SDL_GetTicks() / 530;
            while (!done) {
                const Uint64 cm = SDL_GetTicks();
                if ((cm / 530) != bkt) break;
                bool tw = false;
                if (wait_for_input_ms(std::min(80, std::max(15, 530 - (int)(cm % 530))), &pending_ev, &tw, -1)) {
                    has_pending_ev = true; break;
                }
                if (tw) { settle_frames = std::max(settle_frames, 8); break; }
            }
        }
    }

    SDL_StopTextInput(window);
    if (cancelled || !confirmed) return kExitCancel;
    std::string result;
    for (size_t i = 0; i < lines.size(); ++i) {
        if (i > 0) result.push_back('\n');
        result += lines[i];
    }
    return write_text_result(cfg, result);
}

/* -------------------------------------------------------------------------
 * 4. Retina Searchable Pager (`sdlk pager` / `sdlk gum pager`)
 * ------------------------------------------------------------------------- */

static int run_pager_mode(const AskConfig &cfg, const AskTheme &initial_theme,
                          SDL_Window *window, SDL_Renderer *renderer,
                          ImFont *font, float font_size)
{
    const float base_font_size = font_size;
    AskTheme theme = initial_theme;
    int theme_idx = theme_index_for_name(cfg.theme);
    Uint64 theme_toast_ms = 0;
    bool theme_toast_saved = false;
    GlassFrameCache glass_cache;

    std::vector<std::string> lines;
    {
        std::string raw = read_entire_file(cfg.input_path);
        size_t pos = 0;
        while (pos < raw.size()) {
            size_t nl = raw.find('\n', pos);
            if (nl == std::string::npos) nl = raw.size();
            lines.push_back(sanitize_display_text(strip_ansi_sgr(raw.substr(pos, nl - pos))));
            pos = (nl < raw.size()) ? (nl + 1) : nl;
        }
        if (lines.empty()) lines.push_back("(empty)");
    }

    /* Detect unified diff documents so indented `-   code` lines color as deletions */
    bool is_diff_doc = false;
    for (size_t i = 0; i < std::min(lines.size(), (size_t)200); ++i) {
        if (lines[i].rfind("@@ ", 0) == 0 || lines[i].rfind("diff --git ", 0) == 0 ||
            lines[i].rfind("+++ ", 0) == 0) {
            is_diff_doc = true;
            break;
        }
    }

    bool search_open = false;
    bool swallow_next_slash = false;
    std::string search_query;
    std::vector<int> match_rows;
    int match_idx = -1;
    int scroll_delta_rows = 0;
    int scroll_jump = 0; /* -1 top, +1 bottom, 2 jump to match_rows[match_idx] */

    auto recompute_matches = [&]() {
        match_rows.clear();
        match_idx = -1;
        if (search_query.empty()) return;
        std::string ql = search_query;
        for (char &c : ql) c = (char)std::tolower((unsigned char)c);
        for (size_t i = 0; i < lines.size(); ++i) {
            std::string ll = lines[i];
            for (char &c : ll) c = (char)std::tolower((unsigned char)c);
            if (ll.find(ql) != std::string::npos) {
                match_rows.push_back((int)i);
            }
        }
        if (!match_rows.empty()) {
            match_idx = 0;
            scroll_jump = 2;
        }
    };

    SDL_StartTextInput(window);
    bool done = false;
    bool has_pending_ev = false;
    SDL_Event pending_ev{};
    int settle_frames = 4;

    while (!done) {
        const Uint64 frame_start_ms = SDL_GetTicks();
        auto handle_ev = [&](const SDL_Event &ev) {
            settle_frames = 3;
            ImGui_ImplSDL3_ProcessEvent(&ev);
            if (ev.type == SDL_EVENT_QUIT) {
                done = true;
            } else if (ev.type == SDL_EVENT_TEXT_INPUT) {
                if (search_open && ev.text.text && ev.text.text[0]) {
                    const char *t = ev.text.text;
                    if (swallow_next_slash && t[0] == '/' && t[1] == '\0') swallow_next_slash = false;
                    else {
                        for (const char *p = t; *p; ++p) {
                            if ((unsigned char)*p >= 0x20 && (unsigned char)*p < 0x7F && search_query.size() < 64)
                                search_query.push_back(*p);
                        }
                        recompute_matches();
                    }
                }
            } else if (ev.type == SDL_EVENT_KEY_DOWN) {
                const SDL_Keycode key = ev.key.key;
                const SDL_Keymod mod = ev.key.mod;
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
                } else if (key == SDLK_ESCAPE) {
                    if (search_open) {
                        search_open = false;
                        search_query.clear();
                        match_rows.clear();
                        match_idx = -1;
                    } else {
                        done = true;
                    }
                } else if (!search_open && key == SDLK_Q) {
                    done = true;
                } else if (key == SDLK_UP || (!search_open && key == SDLK_K)) {
                    scroll_delta_rows -= 2;
                } else if (key == SDLK_DOWN || (!search_open && key == SDLK_J)) {
                    scroll_delta_rows += 2;
                } else if (key == SDLK_PAGEUP || (!search_open && key == SDLK_B)) {
                    scroll_delta_rows -= 12;
                } else if (key == SDLK_PAGEDOWN || (!search_open && key == SDLK_SPACE)) {
                    scroll_delta_rows += 12;
                } else if (key == SDLK_HOME || (!search_open && key == SDLK_G && !(mod & SDL_KMOD_SHIFT))) {
                    scroll_jump = -1;
                } else if (key == SDLK_END || (!search_open && key == SDLK_G && (mod & SDL_KMOD_SHIFT))) {
                    scroll_jump = 1;
                } else if (!search_open && key == SDLK_SLASH) {
                    search_open = true; search_query.clear(); swallow_next_slash = true;
                } else if (search_open && (key == SDLK_RETURN || key == SDLK_KP_ENTER)) {
                    search_open = false;
                } else if (search_open && key == SDLK_BACKSPACE) {
                    if (!search_query.empty()) { search_query.pop_back(); recompute_matches(); }
                    else search_open = false;
                } else if (!search_open && key == SDLK_N && !match_rows.empty()) {
                    if (mod & SDL_KMOD_SHIFT) match_idx = (match_idx <= 0) ? ((int)match_rows.size() - 1) : (match_idx - 1);
                    else match_idx = (match_idx + 1) % (int)match_rows.size();
                    scroll_jump = 2;
                }
            }
        };

        if (has_pending_ev) { has_pending_ev = false; handle_ev(pending_ev); }
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) handle_ev(ev);

        const Uint64 now_ms = SDL_GetTicks();
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        font = font_for_style(g_ui_style, g_era_fonts.sans ? g_era_fonts.sans : font);

        const ImGuiViewport *vp = ImGui::GetMainViewport();
        font_size = responsive_font_size(cfg, base_font_size, (int)vp->WorkSize.x, (int)vp->WorkSize.y);
        ImGui::SetNextWindowPos(vp->WorkPos);
        ImGui::SetNextWindowSize(vp->WorkSize);
        ImGui::Begin("##pager_canvas", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoBackground);

        ImDrawList *dl = ImGui::GetWindowDrawList();
        const float ideal_card_h = (lines.size() < 26)
            ? clampf(font_size * 7.0f + (float)std::max(8, (int)lines.size()) * (font_size * 1.32f),
                     font_size * 15.0f, font_size * 36.0f)
            : 0.0f;
        ImVec2 cmin, cmax;
        compute_glass_card_bounds(vp->WorkPos, vp->WorkSize, cmin, cmax, ideal_card_h);
        const float cw = cmax.x - cmin.x, ch = cmax.y - cmin.y;
        const float pad_x = clampf(cw * 0.028f, 18.0f, 32.0f);
        const float pad_y = clampf(ch * 0.028f, 14.0f, 26.0f);
        const float ix0 = cmin.x + pad_x, ix1 = cmax.x - pad_x;
        float y = cmin.y + pad_y;

        const float title_sz = font_size * 1.10f;
        const float badge_sz = font_size * 0.64f;
        char lbuf[48];
        std::snprintf(lbuf, sizeof(lbuf), "%zu lines", lines.size());
        const ImVec2 lsz = font->CalcTextSizeA(badge_sz, FLT_MAX, 0.0f, lbuf);
        float rx = ix1 - (lsz.x + badge_sz * 1.16f);
        draw_pill_badge(dl, font, badge_sz, ImVec2(rx, y + (title_sz - badge_sz * 1.48f) * 0.5f),
                        lbuf, theme.surface, theme.border, theme.text_muted);

        if (!search_query.empty()) {
            char mbuf[40];
            if (match_rows.empty()) std::snprintf(mbuf, sizeof(mbuf), "0 matches");
            else std::snprintf(mbuf, sizeof(mbuf), "%d / %zu matches", match_idx + 1, match_rows.size());
            const ImVec2 msz = font->CalcTextSizeA(badge_sz, FLT_MAX, 0.0f, mbuf);
            rx -= (msz.x + badge_sz * 1.16f + 8.0f);
            const ImVec4 mc = match_rows.empty() ? theme.err : theme.accent2;
            draw_pill_badge(dl, font, badge_sz, ImVec2(rx, y + (title_sz - badge_sz * 1.48f) * 0.5f),
                            mbuf, with_alpha(mc, 0.16f), with_alpha(mc, 0.45f), mc);
        }

        const float hmark_w = draw_styled_header_mark(dl, ix0, y, title_sz, theme);
        draw_text_ellipsis(dl, font, title_sz, ImVec2(ix0 + hmark_w, y),
                           std::max(80.0f, rx - (ix0 + hmark_w) - 12.0f),
                           u32(theme.text), sanitize_display_text(cfg.question));
        y += title_sz + 8.0f;

        if (search_open) {
            const float s_sz = font_size * 0.78f, sh = s_sz * 1.65f;
            const ImVec2 sp0(ix0, y), sp1(ix1, y + sh);
            draw_styled_search_bar(dl, sp0, sp1, theme, true);
            draw_vec_icon(dl, ImVec2(sp0.x + sh * 0.50f, sp0.y + sh * 0.50f), s_sz * 0.38f, VecIcon::Search, theme.accent);
            const float qx = sp0.x + sh * 0.94f, qy = sp0.y + (sh - s_sz) * 0.5f;
            if (search_query.empty()) {
                dl->AddText(font, s_sz, ImVec2(qx, qy), u32(with_alpha(theme.text_muted, 0.72f)), "Search document...");
            } else {
                dl->AddText(font, s_sz, ImVec2(qx, qy), u32(theme.text), search_query.c_str());
            }
            const ImVec2 qsz = font->CalcTextSizeA(s_sz, FLT_MAX, 0.0f, search_query.c_str());
            const bool caret_on = (((now_ms / 530) & 1) == 0);
            dl->AddLine(ImVec2(qx + qsz.x + 2.0f, sp0.y + sh * 0.24f),
                        ImVec2(qx + qsz.x + 2.0f, sp0.y + sh * 0.76f),
                        u32(with_alpha(theme.accent, caret_on ? 0.96f : 0.16f)), 2.0f);
            y += sh + 8.0f;
        }

        const float footer_h = std::max(font_size * 1.45f, 38.0f);
        const float body_bot = cmax.y - pad_y - footer_h - 10.0f;
        const ImVec2 b0(ix0, y), b1(ix1, body_bot);
        draw_styled_well(dl, b0, b1, theme, false);

        const float view_h = std::max(40.0f, (b1.y - b0.y) - 14.0f);
        const float txt_sz = clampf(font_size * 0.86f, 15.0f, 44.0f);
        const float ln_h = txt_sz * 1.44f;
        const float gutter_w = cfg.show_line_numbers ? (txt_sz * 3.2f) : 12.0f;

        ImGui::SetCursorScreenPos(ImVec2(b0.x + 8.0f, b0.y + 7.0f));
        ImGui::BeginChild("##pager_body", ImVec2((b1.x - b0.x) - 20.0f, view_h),
                          0, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar);
        ImDrawList *pdl = ImGui::GetWindowDrawList();
        const float inner_w = ImGui::GetContentRegionAvail().x;
        const ImVec2 orig = ImGui::GetCursorScreenPos();
        const float total_h = (float)lines.size() * ln_h;
        const float max_sy = std::max(0.0f, total_h - view_h);
        ImGui::Dummy(ImVec2(inner_w, total_h));

        const float cur_sy = ImGui::GetScrollY();
        if (scroll_jump == -1) { ImGui::SetScrollY(0.0f); scroll_jump = 0; scroll_delta_rows = 0; }
        else if (scroll_jump == 1) { ImGui::SetScrollY(max_sy); scroll_jump = 0; scroll_delta_rows = 0; }
        else if (scroll_jump == 2 && match_idx >= 0 && match_idx < (int)match_rows.size()) {
            const float ty = clampf((float)match_rows[(size_t)match_idx] * ln_h - view_h * 0.3f, 0.0f, max_sy);
            ImGui::SetScrollY(ty);
            scroll_jump = 0;
        } else if (scroll_delta_rows != 0) {
            ImGui::SetScrollY(clampf(cur_sy + (float)scroll_delta_rows * ln_h, 0.0f, max_sy));
            scroll_delta_rows = 0;
        }

        const float sy = ImGui::GetScrollY();
        const size_t r0 = (sy > 0.0f) ? std::min(lines.size(), (size_t)std::floor(sy / ln_h)) : 0;
        const size_t r1 = std::min(lines.size(), (size_t)std::ceil((sy + view_h) / ln_h) + 1);
        const int active_match_row = (match_idx >= 0 && match_idx < (int)match_rows.size()) ? match_rows[(size_t)match_idx] : -1;

        for (size_t r = r0; r < r1; ++r) {
            const float ry = orig.y + (float)r * ln_h;
            const std::string &ln = lines[r];
            if ((int)r == active_match_row) {
                pdl->AddRectFilled(ImVec2(orig.x, ry), ImVec2(orig.x + inner_w, ry + ln_h),
                                   u32(with_alpha(theme.accent2, 0.20f)), 5.0f);
            }
            if (cfg.show_line_numbers) {
                char lnb[16];
                std::snprintf(lnb, sizeof(lnb), "%zu", r + 1);
                const float gsz = txt_sz * 0.80f;
                const ImVec2 gts = font->CalcTextSizeA(gsz, FLT_MAX, 0.0f, lnb);
                pdl->AddText(font, gsz, ImVec2(orig.x + gutter_w - gts.x - 10.0f, ry + (ln_h - gsz) * 0.5f),
                             u32(with_alpha(theme.text_muted, 0.55f)), lnb);
            }
            /* Diff, Markdown & multi-language syntax coloring */
            const ImVec2 lpos(orig.x + gutter_w, ry + (ln_h - txt_sz) * 0.5f);
            const float lmax = std::max(40.0f, inner_w - gutter_w - 8.0f);
            if (ln.rfind("+++", 0) == 0 || ln.rfind("---", 0) == 0) {
                draw_text_ellipsis(pdl, font, txt_sz, lpos, lmax, u32(theme.heading), ln);
            } else if (ln.rfind("+", 0) == 0 && (is_diff_doc || (ln.size() > 1 && ln[1] != ' '))) {
                draw_text_ellipsis(pdl, font, txt_sz, lpos, lmax, u32(theme.ok), ln);
            } else if (ln.rfind("-", 0) == 0 && (is_diff_doc || (ln.size() > 1 && ln[1] != ' '))) {
                draw_text_ellipsis(pdl, font, txt_sz, lpos, lmax, u32(theme.err), ln);
            } else if (ln.rfind("@@", 0) == 0) {
                draw_text_ellipsis(pdl, font, txt_sz, lpos, lmax, u32(theme.accent2), ln);
            } else if (ln.rfind("# ", 0) == 0 || ln.rfind("## ", 0) == 0 || ln.rfind("### ", 0) == 0) {
                draw_text_ellipsis(pdl, font, txt_sz, lpos, lmax, u32(theme.heading), ln);
            } else {
                draw_syntax_line(pdl, font, txt_sz, lpos, lmax, ln, theme);
            }
        }
        const float psy = ImGui::GetScrollY(), psm = ImGui::GetScrollMaxY();
        ImGui::EndChild();

        if (psm > 1.0f) {
            const float sb_w = 4.0f, sb_x0 = b1.x - 7.5f, sb_y0 = b0.y + 8.0f, sb_y1 = b1.y - 8.0f;
            const float th = std::max(20.0f, sb_y1 - sb_y0);
            const float thumb = clampf(th * clampf(view_h / (view_h + psm), 0.10f, 1.0f), 20.0f, th);
            const float ty0 = sb_y0 + (th - thumb) * clampf(psy / psm, 0.0f, 1.0f);
            dl->AddRectFilled(ImVec2(sb_x0, sb_y0), ImVec2(sb_x0 + sb_w, sb_y1), u32(with_alpha(theme.border, 0.35f)), 2.0f);
            dl->AddRectFilled(ImVec2(sb_x0, ty0), ImVec2(sb_x0 + sb_w, ty0 + thumb), u32(with_alpha(theme.accent, 0.78f)), 2.0f);
            if (psy > 1.0f) {
                dl->AddRectFilledMultiColor(ImVec2(b0.x + 2.0f, b0.y + 2.0f), ImVec2(b1.x - 12.0f, b0.y + 20.0f),
                                            u32(with_alpha(theme.well_bg, 0.92f)), u32(with_alpha(theme.well_bg, 0.92f)),
                                            u32(with_alpha(theme.well_bg, 0.0f)),  u32(with_alpha(theme.well_bg, 0.0f)));
            }
            if (psy < psm - 1.0f) {
                dl->AddRectFilledMultiColor(ImVec2(b0.x + 2.0f, b1.y - 20.0f), ImVec2(b1.x - 12.0f, b1.y - 2.0f),
                                            u32(with_alpha(theme.well_bg, 0.0f)),  u32(with_alpha(theme.well_bg, 0.0f)),
                                            u32(with_alpha(theme.well_bg, 0.92f)), u32(with_alpha(theme.well_bg, 0.92f)));
            }
        }

        const float fy = cmax.y - pad_y - footer_h;
        dl->AddLine(ImVec2(ix0, fy - 6.0f), ImVec2(ix1, fy - 6.0f), u32(with_alpha(theme.border, 0.55f)), 1.0f);
        const float hint_sz = font_size * 0.64f, kh = hint_sz * 1.42f;
        const float ky = fy + (footer_h - kh) * 0.5f, ly = fy + (footer_h - hint_sz) * 0.5f;
        float lx = ix0;
        auto leg = [&](const char *k, const char *d) {
            const float kw = std::max(kh, font->CalcTextSizeA(hint_sz, FLT_MAX, 0.0f, k).x + hint_sz * 0.84f);
            const ImVec2 dsz = font->CalcTextSizeA(hint_sz, FLT_MAX, 0.0f, d);
            if (lx + kw + dsz.x + 22.0f > ix1 - 80.0f) return;
            draw_keycap(dl, font, hint_sz, ImVec2(lx, ky), k, theme);
            lx += kw + 6.0f;
            dl->AddText(font, hint_sz, ImVec2(lx, ly), u32(theme.text_muted), d);
            lx += dsz.x + 14.0f;
        };
        leg("j/k", "Scroll");
        leg("g/G", "Top/End");
        leg("/", "Search");
        if (!match_rows.empty()) leg("n/N", "Next/Prev");
        leg("^T", "Theme");
        leg("^Y", "Style");
        leg("q", "Quit");

        /* Scroll % pill on right */
        const int pct_s = (psm > 1.0f) ? (int)std::lroundf(clampf(psy / psm, 0.0f, 1.0f) * 100.0f) : 100;
        char pbuf[16];
        std::snprintf(pbuf, sizeof(pbuf), "%d%%", pct_s);
        const ImVec2 pts = font->CalcTextSizeA(hint_sz, FLT_MAX, 0.0f, pbuf);
        dl->AddText(font, hint_sz, ImVec2(ix1 - pts.x, ly), u32(theme.text_muted), pbuf);

        const bool toast_visible = draw_theme_toast(dl, font, font_size, cmin, cmax,
                                                    theme, theme_idx, theme_toast_ms, now_ms, theme_toast_saved);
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
        if (toast_visible || settle_frames > 0) {
            const Uint64 el = SDL_GetTicks() - frame_start_ms;
            if (el < 16 && wait_for_input_ms((int)(16 - el), &pending_ev, nullptr, -1)) has_pending_ev = true;
        } else if (search_open) {
            const Uint64 bkt = SDL_GetTicks() / 530;
            while (!done) {
                const Uint64 cm = SDL_GetTicks();
                if ((cm / 530) != bkt) break;
                bool tw = false;
                if (wait_for_input_ms(std::min(80, std::max(15, 530 - (int)(cm % 530))), &pending_ev, &tw, -1)) {
                    has_pending_ev = true; break;
                }
                if (tw) { settle_frames = std::max(settle_frames, 8); break; }
            }
        } else {
            while (!done) {
                bool tw = false;
                if (wait_for_input_ms(120, &pending_ev, &tw, -1)) { has_pending_ev = true; break; }
                if (tw) { settle_frames = std::max(settle_frames, 8); break; }
            }
        }
    }

    SDL_StopTextInput(window);
    return 0;
}

/* -------------------------------------------------------------------------
 * 5. Inline Scrollback Retina Card (`gum format` / `style` / `join`)
 *    Renders one crisp glassmorphic card and exits cleanly (`LEAVE_IMAGES=1`).
 * ------------------------------------------------------------------------- */

/* Drain any late-arriving terminal probe replies (XTVERSION, DA1, XTWINOPS,
 * Kitty APC a=q/OK) while the TTY is still in raw no-echo mode so nothing
 * ever leaks onto the caller's shell prompt after a fast 1-frame render. */
static void drain_late_tty_replies(int idle_quiet_ms = 40, int max_total_ms = 140)
{
    if (!isatty(STDIN_FILENO)) return;
    const Uint64 start = SDL_GetTicks();
    Uint64 last_rx = start;
    char trash[512];
    for (;;) {
        const Uint64 now = SDL_GetTicks();
        if ((int)(now - start) >= max_total_ms) break;
        if ((int)(now - last_rx) >= idle_quiet_ms) break;
        const int remain = std::min(idle_quiet_ms - (int)(now - last_rx),
                                    max_total_ms - (int)(now - start));
        struct pollfd pfd;
        pfd.fd = STDIN_FILENO;
        pfd.events = POLLIN;
        pfd.revents = 0;
        const int r = poll(&pfd, 1, std::max(1, remain));
        if (r > 0 && (pfd.revents & POLLIN)) {
            const ssize_t n = read(STDIN_FILENO, trash, sizeof(trash));
            if (n > 0) {
                last_rx = SDL_GetTicks();
            } else {
                break;
            }
        } else if (r == 0) {
            break;
        } else {
            break;
        }
    }
    tcflush(STDIN_FILENO, TCIFLUSH);
}

static int run_render_mode(const AskConfig &cfg, const AskTheme &theme,
                           SDL_Window *window, SDL_Renderer *renderer,
                           ImFont *font, float font_size)
{
    (void)window;
    GlassFrameCache glass_cache;
    const int theme_idx = theme_index_for_name(cfg.theme);

    std::string raw = !cfg.input_path.empty() ? read_entire_file(cfg.input_path) : cfg.question;
    std::vector<std::string> lines;
    {
        size_t pos = 0;
        while (pos <= raw.size()) {
            size_t nl = raw.find('\n', pos);
            std::string seg = (nl == std::string::npos) ? raw.substr(pos) : raw.substr(pos, nl - pos);
            lines.push_back(sanitize_display_text(strip_ansi_sgr(seg)));
            if (nl == std::string::npos) break;
            pos = nl + 1;
        }
    }

    ImGui_ImplSDLRenderer3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();

    const ImGuiViewport *vp = ImGui::GetMainViewport();
    font_size = responsive_font_size(cfg, font_size, (int)vp->WorkSize.x, (int)vp->WorkSize.y);
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    ImGui::Begin("##render_canvas", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                 ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
                 ImGuiWindowFlags_NoBackground);

    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImVec2 cmin, cmax;
    compute_glass_card_bounds(vp->WorkPos, vp->WorkSize, cmin, cmax);
    const float cw = cmax.x - cmin.x, ch = cmax.y - cmin.y;
    const float pad_x = clampf(cw * 0.036f, 20.0f, 38.0f);
    const float pad_y = clampf(ch * 0.050f, 18.0f, 32.0f);
    const float ix0 = cmin.x + pad_x, ix1 = cmax.x - pad_x;
    const float iw = ix1 - ix0;

    if (cfg.render_kind == "style") {
        /* Styled Retina banner card */
        if (cfg.border_style == "double") {
            dl->AddRect(ImVec2(cmin.x + 6.0f, cmin.y + 6.0f), ImVec2(cmax.x - 6.0f, cmax.y - 6.0f),
                        u32(with_alpha(theme.accent, 0.55f)), 14.0f, 0, 1.5f);
        } else if (cfg.border_style == "thick") {
            dl->AddRect(cmin, cmax, u32(with_alpha(theme.accent, 0.78f)), 16.0f, 0, 3.2f);
        }
        const float sz = clampf(font_size * 1.10f, 20.0f, 56.0f);
        const float lh = sz * 1.42f;
        const float block_h = (float)lines.size() * lh;
        float y = cmin.y + std::max(pad_y, (ch - block_h) * 0.5f);
        for (size_t i = 0; i < lines.size() && y + sz <= cmax.y - pad_y; ++i) {
            const ImVec2 tsz = font->CalcTextSizeA(sz, FLT_MAX, 0.0f, lines[i].c_str());
            const float tx = ix0 + std::max(0.0f, (iw - tsz.x) * 0.5f);
            draw_text_ellipsis(dl, font, sz, ImVec2(tx, y), iw,
                               u32(i == 0 ? theme.heading : theme.text), lines[i]);
            y += lh;
        }
    } else if (cfg.render_kind == "code") {
        /* Syntax-tinted glass code card */
        const float hdr_sz = font_size * 0.70f;
        float y = cmin.y + pad_y;
        if (!cfg.question.empty()) {
            draw_pill_badge(dl, font, hdr_sz, ImVec2(ix0, y), cfg.question.c_str(),
                            with_alpha(theme.accent, 0.16f), with_alpha(theme.accent, 0.45f), theme.accent);
            y += hdr_sz * 1.48f + 12.0f;
        }
        const ImVec2 w0(ix0, y), w1(ix1, cmax.y - pad_y);
        draw_styled_well(dl, w0, w1, theme, false);
        const float csz = clampf(font_size * 0.86f, 15.0f, 44.0f);
        const float lh = csz * 1.44f;
        float cy = w0.y + 12.0f;
        for (size_t i = 0; i < lines.size() && cy + csz <= w1.y - 10.0f; ++i) {
            char lnb[16];
            std::snprintf(lnb, sizeof(lnb), "%2zu", i + 1);
            dl->AddText(font, csz * 0.80f, ImVec2(w0.x + 12.0f, cy + 2.0f),
                        u32(with_alpha(theme.text_muted, 0.52f)), lnb);
            draw_syntax_line(dl, font, csz, ImVec2(w0.x + 48.0f, cy), (w1.x - w0.x) - 60.0f, lines[i], theme);
            cy += lh;
        }
    } else {
        /* Rich Markdown Retina card (`gum format`) with inline `code` pills, **bold**, checkboxes & tables */
        float y = cmin.y + pad_y;
        bool in_code = false;
        const float body_sz = clampf(font_size * 0.90f, 16.0f, 46.0f);
        for (size_t i = 0; i < lines.size() && y + body_sz <= cmax.y - pad_y; ++i) {
            const std::string &ln = lines[i];
            if (ln.rfind("```", 0) == 0) {
                in_code = !in_code;
                y += 6.0f;
                continue;
            }
            if (in_code) {
                const float csz = body_sz * 0.88f;
                const float lh = csz * 1.44f;
                dl->AddRectFilled(ImVec2(ix0, y - 2.0f), ImVec2(ix1, y + lh - 1.0f), u32(theme.well_bg), 4.0f);
                draw_syntax_line(dl, font, csz, ImVec2(ix0 + 14.0f, y), iw - 28.0f, ln, theme);
                y += lh;
            } else if (ln.rfind("# ", 0) == 0) {
                const float h1 = body_sz * 1.48f;
                const float hmark_w = draw_styled_header_mark(dl, ix0, y, h1, theme);
                draw_text_ellipsis(dl, font, h1, ImVec2(ix0 + hmark_w, y), iw - hmark_w, u32(theme.heading), ln.substr(2));
                y += h1 + 10.0f;
            } else if (ln.rfind("## ", 0) == 0) {
                const float h2 = body_sz * 1.22f;
                draw_markdown_inline(dl, font, h2, ImVec2(ix0, y), iw, ln.substr(3), theme, theme.accent2);
                y += h2 + 8.0f;
            } else if (ln.rfind("### ", 0) == 0) {
                const float h3 = body_sz * 1.08f;
                draw_markdown_inline(dl, font, h3, ImVec2(ix0, y), iw, ln.substr(4), theme, theme.heading);
                y += h3 + 6.0f;
            } else if (ln.rfind("> ", 0) == 0) {
                const float lh = body_sz * 1.48f;
                dl->AddRectFilled(ImVec2(ix0, y), ImVec2(ix1, y + lh), u32(with_alpha(theme.accent, 0.10f)), 6.0f);
                dl->AddRectFilled(ImVec2(ix0, y), ImVec2(ix0 + 3.5f, y + lh), u32(theme.accent), 2.0f);
                draw_markdown_inline(dl, font, body_sz, ImVec2(ix0 + 14.0f, y + (lh - body_sz) * 0.5f),
                                     iw - 22.0f, ln.substr(2), theme, theme.text_muted);
                y += lh + 4.0f;
            } else if (ln.rfind("- [x] ", 0) == 0 || ln.rfind("- [X] ", 0) == 0 || ln.rfind("- [ ] ", 0) == 0) {
                const bool checked = (ln[3] == 'x' || ln[3] == 'X');
                const float lh = body_sz * 1.46f;
                const float bsz = body_sz * 0.78f;
                const ImVec2 b0(ix0 + 4.0f, y + (lh - bsz) * 0.5f - 1.0f);
                const ImVec2 b1(b0.x + bsz, b0.y + bsz);
                if (checked) {
                    dl->AddRectFilled(b0, b1, u32(theme.ok), 4.0f);
                    ImVec2 chk[3] = {
                        ImVec2(b0.x + bsz * 0.22f, b0.y + bsz * 0.52f),
                        ImVec2(b0.x + bsz * 0.44f, b0.y + bsz * 0.74f),
                        ImVec2(b0.x + bsz * 0.80f, b0.y + bsz * 0.28f)
                    };
                    dl->AddPolyline(chk, 3, u32(theme.accent_text), ImDrawFlags_None, 2.0f);
                } else {
                    dl->AddRectFilled(b0, b1, u32(theme.well_bg), 4.0f);
                    dl->AddRect(b0, b1, u32(theme.border), 4.0f, 0, 1.4f);
                }
                draw_markdown_inline(dl, font, body_sz, ImVec2(b1.x + 10.0f, y + (lh - body_sz) * 0.5f),
                                     iw - (b1.x - ix0 + 12.0f), ln.substr(6), theme,
                                     checked ? with_alpha(theme.text, 0.94f) : theme.text_muted);
                y += lh;
            } else if (ln.rfind("- ", 0) == 0 || ln.rfind("* ", 0) == 0) {
                const float lh = body_sz * 1.44f;
                dl->AddCircleFilled(ImVec2(ix0 + 10.0f, y + lh * 0.50f), 3.2f, u32(theme.accent2), 12);
                draw_markdown_inline(dl, font, body_sz, ImVec2(ix0 + 22.0f, y + (lh - body_sz) * 0.5f),
                                     iw - 24.0f, ln.substr(2), theme, theme.text);
                y += lh;
            } else if (ln.size() >= 3 && ln.front() == '|' && ln.back() == '|') {
                /* Markdown table row (`| A | B | C |`), skip separator rows (`|---|---|`) */
                bool is_sep = true;
                for (char c : ln) {
                    if (c != '|' && c != '-' && c != ':' && c != ' ') { is_sep = false; break; }
                }
                if (is_sep) continue;
                std::vector<std::string> cells;
                size_t cp = 1;
                while (cp < ln.size()) {
                    size_t bar = ln.find('|', cp);
                    if (bar == std::string::npos) break;
                    std::string cell = ln.substr(cp, bar - cp);
                    while (!cell.empty() && cell.front() == ' ') cell.erase(cell.begin());
                    while (!cell.empty() && cell.back() == ' ') cell.pop_back();
                    cells.push_back(cell);
                    cp = bar + 1;
                }
                if (!cells.empty()) {
                    const float lh = body_sz * 1.46f;
                    const bool is_hdr = (i + 1 < lines.size() && lines[i + 1].rfind("|---", 0) == 0);
                    dl->AddRectFilled(ImVec2(ix0, y), ImVec2(ix1, y + lh),
                                      u32(is_hdr ? theme.surface : with_alpha(theme.well_bg, 0.72f)), 5.0f);
                    dl->AddRect(ImVec2(ix0, y), ImVec2(ix1, y + lh), u32(with_alpha(theme.border, 0.55f)), 5.0f, 0, 1.0f);
                    const float cw_col = iw / (float)cells.size();
                    for (size_t ci = 0; ci < cells.size(); ++ci) {
                        draw_markdown_inline(dl, font, body_sz * 0.90f,
                                             ImVec2(ix0 + (float)ci * cw_col + 10.0f, y + (lh - body_sz * 0.90f) * 0.5f),
                                             cw_col - 16.0f, cells[ci], theme,
                                             is_hdr ? theme.heading : with_alpha(theme.text, 0.90f));
                    }
                    y += lh + 2.0f;
                }
            } else if (ln == "---" || ln == "***") {
                dl->AddLine(ImVec2(ix0, y + 6.0f), ImVec2(ix1, y + 6.0f), u32(theme.border), 1.2f);
                y += 14.0f;
            } else if (ln.empty()) {
                y += body_sz * 0.50f;
            } else {
                draw_markdown_inline(dl, font, body_sz, ImVec2(ix0, y), iw, ln, theme, with_alpha(theme.text, 0.92f));
                y += body_sz * 1.44f;
            }
        }
    }

    ImGui::End();
    ImGui::Render();

    int cur_w = 0, cur_h = 0;
    SDL_GetCurrentRenderOutputSize(renderer, &cur_w, &cur_h);
    if (!glass_cache.blit(renderer, theme, theme_idx, cur_w, cur_h)) {
        SDL_SetRenderDrawColorFloat(renderer, theme.bg_bot.x, theme.bg_bot.y, theme.bg_bot.z, 1.0f);
        SDL_RenderClear(renderer);
    }
    ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
    SDL_RenderPresent(renderer);
    return 0;
}
