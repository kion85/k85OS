#include <cctype>
#include <strings.h>
#include "esp_heap_caps.h"
#include "k85_fun.h"   // K85NY5
#include "theme.h"
#include "config.h"

#include <dirent.h>
#include <sys/stat.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-truncation"

const k85_theme_t k85_themes[K85_THEME_COUNT] = {
    {"Navy",        0x001030, 0xFFFFFF, 0x00FFFF, false, "bar"},
    {"Dark Mode",   0x000000, 0xCCCCCC, 0x00FF00, true,  "bolt"},
    {"Retro Green", 0x001100, 0x00FF00, 0xFFFF00, true,  "bolt"},
    {"Light",       0xFFFFFF, 0x000000, 0x0000FF, false, "bar"},
    {"Sunset",      0x220011, 0xFFCC88, 0xFF6600, true,  "bolt"},
    {"New Year",    0x0B2A1E, 0xFFFFFF, 0xFF4040, true,  "bolt"},
    {"Red",         0x6B0A14, 0xFFFFFF, 0xFFD54F, true,  "bolt"},
};

#define K85_CUSTOM_THEME_MAX 8
#define K85_THEMES_DIR "/littlefs"
/* K85NY13: the New Year theme is now a normal entry of k85_themes[] */   // K85NY5

static k85_theme_t s_custom_themes[K85_CUSTOM_THEME_MAX];
static char s_custom_names[K85_CUSTOM_THEME_MAX][24];
static char s_custom_icons[K85_CUSTOM_THEME_MAX][8];
static int s_custom_count = 0;

static bool parse_theme_line(const char *line, k85_theme_t *out, char *name_buf, char *icon_buf) {
    char buf[160];
    snprintf(buf, sizeof(buf), "%s", line);

    char *fields[6] = {0};
    int n = 0;
    char *tok = buf;
    fields[n++] = tok;
    while (n < 6) {
        char *bar = strchr(tok, '|');
        if (!bar) break;
        *bar = 0;
        tok = bar + 1;
        fields[n++] = tok;
    }
    if (n < 6) return false;

    snprintf(name_buf, 24, "%.23s", fields[0]);
    out->name = name_buf;
    out->bg = (uint32_t)strtoul(fields[1], nullptr, 16);
    out->fg = (uint32_t)strtoul(fields[2], nullptr, 16);
    out->accent = (uint32_t)strtoul(fields[3], nullptr, 16);
    out->dark = (fields[4][0] == '1');
    snprintf(icon_buf, 8, "%.7s", fields[5]);
    out->batt_icon = icon_buf;
    return true;
}

static void k85_load_legacy_themes(void) {   // K85TH2: the old one-line loader
    s_custom_count = 0;

    struct stat st;
    if (stat(K85_THEMES_DIR, &st) != 0) {
        mkdir(K85_THEMES_DIR, 0755);
        return; // РїР°РїРєР° С‚РѕР»СЊРєРѕ С‡С‚Рѕ СЃРѕР·РґР°РЅР°, С„Р°Р№Р»РѕРІ С‚Р°Рј РµС‰С‘ РЅРµС‚
    }

    DIR *d = opendir(K85_THEMES_DIR);
    if (!d) return;

    struct dirent *ent;
    while ((ent = readdir(d)) != nullptr && s_custom_count < K85_CUSTOM_THEME_MAX) {
        if (!strcmp(ent->d_name, ".") || !strcmp(ent->d_name, "..")) continue;

        char full[192];
        snprintf(full, sizeof(full), "%s/%s", K85_THEMES_DIR, ent->d_name);

        FILE *f = fopen(full, "r");
        if (!f) continue;

        char line[160];
        if (fgets(line, sizeof(line), f)) {
            char *nl = strchr(line, '\n'); if (nl) *nl = 0;
            char *cr = strchr(line, '\r'); if (cr) *cr = 0;

            k85_theme_t theme = {};
            if (parse_theme_line(line, &theme,
                                  s_custom_names[s_custom_count],
                                  s_custom_icons[s_custom_count])) {
                s_custom_themes[s_custom_count] = theme;
                s_custom_count++;
            }
        }
        fclose(f);
    }
    closedir(d);
}

// ===== K85TH2: key=value themes =====
struct ThemeOv { uint32_t val[32]; uint64_t set; };
static ThemeOv s_ov[K85_CUSTOM_THEME_MAX];
static int s_theme_gen = 1;

#define ROLE(n) { #n, &k85_theme_ex_t::n }
static const struct { const char *key; uint32_t k85_theme_ex_t::*m; } k_roles[] = {
    ROLE(sel_fg), ROLE(title), ROLE(dim), ROLE(border), ROLE(icon), ROLE(sb_bg), ROLE(sb_fg),
    ROLE(lock_clock), ROLE(lock_text), ROLE(lock_hint),
    ROLE(snow), ROLE(snow2), ROLE(drift),
    ROLE(tree1), ROLE(tree2), ROLE(tree3), ROLE(trunk), ROLE(star),
    ROLE(orn1), ROLE(orn2), ROLE(orn3), ROLE(orn4), ROLE(orn_off),
    ROLE(gar1), ROLE(gar2), ROLE(gar3), ROLE(gar4), ROLE(gar_off), ROLE(gar_wire),
    ROLE(hat), ROLE(hat_trim),
};
#define ROLE_N ((int)(sizeof(k_roles) / sizeof(k_roles[0])))

static int hexd(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    c = (char)(c | 32);
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

static bool parse_col(const char *s, uint32_t *out) {
    while (*s == ' ' || *s == '\t') s++;
    if (*s == '#') s++;
    else if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    uint32_t v = 0;
    int n = 0;
    while (hexd(*s) >= 0 && n < 8) { v = v * 16 + (uint32_t)hexd(*s); s++; n++; }
    if (n == 3) v = ((((v >> 8) & 15) * 17u) << 16) | ((((v >> 4) & 15) * 17u) << 8) | ((v & 15) * 17u);
    else if (n != 6) return false;
    *out = v & 0xFFFFFF;
    return true;
}

static uint32_t mixc(uint32_t a, uint32_t b, int pb) {
    const int pa = 100 - pb;
    const uint32_t r = (((a >> 16) & 255) * pa + ((b >> 16) & 255) * pb) / 100;
    const uint32_t g = (((a >> 8) & 255) * pa + ((b >> 8) & 255) * pb) / 100;
    const uint32_t bl = ((a & 255) * pa + (b & 255) * pb) / 100;
    return (r << 16) | (g << 8) | bl;
}

static void ex_defaults(k85_theme_ex_t *x, const k85_theme_t *t) {
    x->sel_fg = 0x000000;
    x->title = t->accent;
    x->dim = mixc(t->fg, t->bg, 45);
    x->border = mixc(t->fg, t->bg, 65);
    x->icon = t->fg;
    x->sb_bg = t->bg;
    x->sb_fg = t->fg;
    x->lock_clock = 0xFFFFFF;
    x->lock_text = 0xBBBBBB;
    x->lock_hint = 0x909090;
    x->snow = 0xFFFFFF;
    x->snow2 = 0xCCCCFF;
    x->drift = 0xEAF2FF;
    x->tree1 = 0x2FB85C;
    x->tree2 = 0x25994A;
    x->tree3 = 0x1E7A3C;
    x->trunk = 0x6B4423;
    x->star = 0xFFC107;
    x->orn1 = 0xFF3030;
    x->orn2 = 0xFFC83D;
    x->orn3 = 0x4FC3F7;
    x->orn4 = 0xFF80C0;
    x->orn_off = 0xC8C8D8;
    x->gar1 = 0xFF3030;
    x->gar2 = 0xFFC83D;
    x->gar3 = 0x2EC4B6;
    x->gar4 = 0x7BD88F;
    x->gar_off = 0x1B3B24;
    x->gar_wire = 0x2A6B3A;
    x->hat = 0xE63946;
    x->hat_trim = 0xFFFFFF;
}

// reads a key=value theme; false = not such a file (or a legacy one-line theme, which the old loader handles)
static bool kv_theme_file(const char *path, const char *fname, k85_theme_t *th, char *nm, char *ic, ThemeOv *ov) {
    struct stat st;
    if (stat(path, &st) != 0 || st.st_size <= 0 || st.st_size > 4096) return false;
    char *buf = (char *)heap_caps_malloc(4097, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf) return false;
    FILE *f = fopen(path, "r");
    const size_t n = f ? fread(buf, 1, 4096, f) : 0;
    if (f) fclose(f);
    buf[n] = 0;
    ov->set = 0;
    snprintf(nm, 24, "%.23s", fname);
    snprintf(ic, 8, "bolt");
    th->name = nm;
    th->bg = 0x000000;
    th->fg = 0xFFFFFF;
    th->accent = 0xFFFF00;
    th->dark = true;
    th->batt_icon = ic;
    bool got_bg = false, got_fg = false, got_ac = false, legacy = false, first = true;
    char *p = buf;
    while (*p && !legacy) {
        char *e = strchr(p, '\n');
        char *next = e ? e + 1 : p + strlen(p);
        if (e) *e = 0;
        while (*p == ' ' || *p == '\t' || *p == '\r') p++;
        size_t l = strlen(p);
        while (l && (p[l - 1] == '\r' || p[l - 1] == ' ' || p[l - 1] == '\t')) p[--l] = 0;
        if (l && p[0] != '#' && !(p[0] == '/' && p[1] == '/')) {
            char *sep = strchr(p, '=');
            if (!sep) sep = strchr(p, ':');
            if (!sep) {
                if (first && strchr(p, '|')) legacy = true;
            } else {
                *sep = 0;
                char *key = p;
                char *val = sep + 1;
                size_t kl = strlen(key);
                while (kl && (key[kl - 1] == ' ' || key[kl - 1] == '\t')) key[--kl] = 0;
                while (*val == ' ' || *val == '\t') val++;
                for (char *c = key; *c; c++) *c = (char)tolower((unsigned char)*c);
                uint32_t col = 0;
                if (!strcmp(key, "name")) snprintf(nm, 24, "%.23s", val);
                else if (!strcmp(key, "dark")) th->dark = (val[0] == '1' || val[0] == 't' || val[0] == 'T' || val[0] == 'y' || val[0] == 'Y');
                else if (!strcmp(key, "icon")) snprintf(ic, 8, "%s", !strncmp(val, "bar", 3) ? "bar" : "bolt");
                else if (!strcmp(key, "bg") && parse_col(val, &col)) { th->bg = col; got_bg = true; }
                else if (!strcmp(key, "fg") && parse_col(val, &col)) { th->fg = col; got_fg = true; }
                else if (!strcmp(key, "accent") && parse_col(val, &col)) { th->accent = col; got_ac = true; }
                else {
                    for (int i = 0; i < ROLE_N; i++) {
                        if (!strcmp(key, k_roles[i].key) && parse_col(val, &col)) { ov->val[i] = col; ov->set |= (1ULL << i); break; }
                    }
                }
            }
            first = false;
        }
        p = next;
    }
    heap_caps_free(buf);
    return !legacy && got_bg && got_fg && got_ac;
}

static void load_kv_themes(void) {
    DIR *d = opendir(K85_THEMES_DIR);
    if (!d) return;
    struct dirent *ent;
    while ((ent = readdir(d)) != nullptr && s_custom_count < K85_CUSTOM_THEME_MAX) {
        const size_t l = strlen(ent->d_name);
        if (l < 5 || strcasecmp(ent->d_name + l - 4, ".thm") != 0) continue;
        char full[192];
        snprintf(full, sizeof(full), "%s/%s", K85_THEMES_DIR, ent->d_name);
        const int i = s_custom_count;
        k85_theme_t th = {};
        if (kv_theme_file(full, ent->d_name, &th, s_custom_names[i], s_custom_icons[i], &s_ov[i])) {
            s_custom_themes[i] = th;
            s_custom_count++;
        }
    }
    closedir(d);
}

void k85_themes_load_custom(void) {
    memset(s_ov, 0, sizeof(s_ov));
    s_theme_gen++;
    k85_load_legacy_themes();
    load_kv_themes();
    s_theme_gen++;
}

const k85_theme_ex_t *k85_get_theme_ex(void) {
    static k85_theme_ex_t cur;
    static int cur_idx = -1, cur_gen = 0;
    int idx = g_config.theme_idx;
    const int total = k85_theme_count();
    if (idx >= total) idx = total - 1;
    if (idx < 0) idx = 0;
    if (idx != cur_idx || cur_gen != s_theme_gen) {
        ex_defaults(&cur, k85_get_theme_by_index(idx));
        if (idx >= K85_THEME_COUNT) {
            const ThemeOv &o = s_ov[idx - K85_THEME_COUNT];
            for (int i = 0; i < ROLE_N; i++) {
                if (o.set & (1ULL << i)) cur.*(k_roles[i].m) = o.val[i];
            }
        }
        cur_idx = idx;
        cur_gen = s_theme_gen;
    }
    return &cur;
}
int k85_theme_count(void) {
    return K85_THEME_COUNT + s_custom_count;
}

const k85_theme_t *k85_get_theme_by_index(int idx) {
    if (idx < 0) idx = 0;
    int total = k85_theme_count();
    if (idx >= total) idx = total - 1;

    if (idx < K85_THEME_COUNT) {
        return &k85_themes[idx];
    }
    return &s_custom_themes[idx - K85_THEME_COUNT];
}

const k85_theme_t *k85_get_theme(void) {
    /* K85NY13: no forced theme any more */   // K85NY5
    return k85_get_theme_by_index(g_config.theme_idx);
}

uint32_t k85_get_bg(void)     { return k85_get_theme()->bg; }
uint32_t k85_get_fg(void)     { return k85_get_theme()->fg; }
uint32_t k85_get_accent(void) { return k85_get_theme()->accent; }

#pragma GCC diagnostic pop


