#include <cctype>
#include <strings.h>
#include "esp_heap_caps.h"
#include "esp_attr.h"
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

#define K85_CUSTOM_THEME_MAX 16          // K85TH3: was 8 (files.cpp K85_CUSTOM_THEME_MAX_HINT must match)
#define K85_THEMES_DIR  "/littlefs"
#define K85_THEMES_DIR2 "/littlefs/themes"   // K85TH3: KStore saves .thm here
#define THM_MAX_BYTES   8192

static k85_theme_t s_custom_themes[K85_CUSTOM_THEME_MAX];
static char s_custom_names[K85_CUSTOM_THEME_MAX][24];
static char s_custom_icons[K85_CUSTOM_THEME_MAX][8];
static char s_custom_files[K85_CUSTOM_THEME_MAX][40];
static char s_custom_paths[K85_CUSTOM_THEME_MAX][64];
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

// the old one-line loader
static void k85_load_legacy_themes(void) {
    s_custom_count = 0;

    struct stat st;
    if (stat(K85_THEMES_DIR, &st) != 0) {
        mkdir(K85_THEMES_DIR, 0755);
        return;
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
                snprintf(s_custom_files[s_custom_count], sizeof(s_custom_files[0]), "%.39s", ent->d_name);
                snprintf(s_custom_paths[s_custom_count], sizeof(s_custom_paths[0]), "%.63s", full);
                s_custom_themes[s_custom_count] = theme;
                s_custom_count++;
            }
        }
        fclose(f);
    }
    closedir(d);
}

// ===== K85TH2/3: key=value themes =====
#define ROLE_MAX 64
struct ThemeOv {
    uint32_t val[ROLE_MAX];
    uint64_t set;
    char wall[3][48];
    uint8_t wall_dim[3];
    char banner[48];
    uint8_t banner_dim;
};
static EXT_RAM_BSS_ATTR ThemeOv s_ov[K85_CUSTOM_THEME_MAX];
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
    ROLE(sel_bg), ROLE(page_num), ROLE(lock_top), ROLE(lock_bot), ROLE(lock_snow1), ROLE(lock_snow2), ROLE(lock_snow3),
};
#define ROLE_N ((int)(sizeof(k_roles) / sizeof(k_roles[0])))
static_assert(ROLE_N <= ROLE_MAX, "too many theme roles (the mask is 64 bits)");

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

static uint8_t clamp_dim(int d) { return (uint8_t)(d < 0 ? 0 : (d > 90 ? 90 : d)); }

static bool safe_img(const char *s) {
    if (!s[0] || strlen(s) > 47) return false;
    if (strstr(s, "..") || strchr(s, '/') || strchr(s, '\\')) return false;
    return true;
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
    x->sel_bg = t->accent;
    x->page_num = 0xAAAAAA;
    x->lock_top = 0x000510;
    x->lock_bot = 0x103050;
    x->lock_snow1 = 0xFFFFFF;
    x->lock_snow2 = 0xCCE6FF;
    x->lock_snow3 = 0xE6F2FF;
    for (int i = 0; i < 3; i++) { x->wall[i][0] = 0; x->wall_dim[i] = 40; }
    x->banner[0] = 0;
    x->banner_dim = 40;
}

// whole small text file into PSRAM (nullptr = missing / empty / too big)
static char *thm_read(const char *path) {
    struct stat st;
    if (stat(path, &st) != 0 || st.st_size <= 0 || st.st_size > THM_MAX_BYTES) return nullptr;
    char *buf = (char *)heap_caps_malloc(THM_MAX_BYTES + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf) return nullptr;
    FILE *f = fopen(path, "r");
    const size_t n = f ? fread(buf, 1, THM_MAX_BYTES, f) : 0;
    if (f) fclose(f);
    buf[n] = 0;
    return buf;
}

// next meaningful line: key (lower-case) + value; val == nullptr for a line without "=" / ":"
static bool thm_next(char **pp, char **key, char **val) {
    char *p = *pp;
    while (*p) {
        char *e = strchr(p, '\n');
        char *next = e ? e + 1 : p + strlen(p);
        if (e) *e = 0;
        while (*p == ' ' || *p == '\t' || *p == '\r') p++;
        size_t l = strlen(p);
        while (l && (p[l - 1] == '\r' || p[l - 1] == ' ' || p[l - 1] == '\t')) p[--l] = 0;
        *pp = next;
        if (l && p[0] != '#' && !(p[0] == '/' && p[1] == '/')) {
            char *sep = strchr(p, '=');
            if (!sep) sep = strchr(p, ':');
            if (!sep) { *key = p; *val = nullptr; return true; }
            *sep = 0;
            char *k = p;
            char *v = sep + 1;
            size_t kl = strlen(k);
            while (kl && (k[kl - 1] == ' ' || k[kl - 1] == '\t')) k[--kl] = 0;
            while (*v == ' ' || *v == '\t') v++;
            for (char *q = k; *q; q++) *q = (char)tolower((unsigned char)*q);
            *key = k;
            *val = v;
            return true;
        }
        p = next;
    }
    *pp = p;
    return false;
}

// wall_lock / wall_main / wall_sys (+ _dim), banner, banner_dim
static void media_key(ThemeOv *ov, const char *key, const char *val) {
    static const char *const slot[3] = { "lock", "main", "sys" };
    char k[24];
    for (int i = 0; i < 3; i++) {
        snprintf(k, sizeof(k), "wall_%s", slot[i]);
        if (!strcmp(key, k)) { if (safe_img(val)) snprintf(ov->wall[i], sizeof(ov->wall[i]), "%s", val); return; }
        snprintf(k, sizeof(k), "wall_%s_dim", slot[i]);
        if (!strcmp(key, k)) { ov->wall_dim[i] = clamp_dim(atoi(val)); return; }
    }
    if (!strcmp(key, "banner")) { if (safe_img(val)) snprintf(ov->banner, sizeof(ov->banner), "%s", val); }
    else if (!strcmp(key, "banner_dim")) ov->banner_dim = clamp_dim(atoi(val));
}

// reads a key=value theme; false = not such a file (or a legacy one-line theme, which the old loader handles)
static bool kv_theme_file(const char *path, const char *fname, k85_theme_t *th, char *nm, char *ic, ThemeOv *ov) {
    char *buf = thm_read(path);
    if (!buf) return false;
    memset(ov, 0, sizeof(*ov));
    for (int i = 0; i < 3; i++) ov->wall_dim[i] = 40;
    ov->banner_dim = 40;
    snprintf(nm, 24, "%.23s", fname);
    snprintf(ic, 8, "bolt");
    th->name = nm;
    th->bg = 0x000000;
    th->fg = 0xFFFFFF;
    th->accent = 0xFFFF00;
    th->dark = true;
    th->batt_icon = ic;
    bool got_bg = false, got_fg = false, got_ac = false, legacy = false, first = true;
    char *p = buf, *key, *val;
    while (thm_next(&p, &key, &val)) {
        if (!val) {
            if (first && strchr(key, '|')) { legacy = true; break; }
            first = false;
            continue;
        }
        first = false;
        uint32_t col = 0;
        if (!strcmp(key, "name")) { if (val[0]) snprintf(nm, 24, "%.23s", val); }
        else if (!strcmp(key, "dark")) th->dark = (val[0] == '1' || val[0] == 't' || val[0] == 'T' || val[0] == 'y' || val[0] == 'Y');
        else if (!strcmp(key, "icon")) snprintf(ic, 8, "%s", !strncmp(val, "bar", 3) ? "bar" : "bolt");
        else if (!strcmp(key, "bg") && parse_col(val, &col)) { th->bg = col; got_bg = true; }
        else if (!strcmp(key, "fg") && parse_col(val, &col)) { th->fg = col; got_fg = true; }
        else if (!strcmp(key, "accent") && parse_col(val, &col)) { th->accent = col; got_ac = true; }
        else if (!strncmp(key, "wall_", 5) || !strncmp(key, "banner", 6)) media_key(ov, key, val);
        else {
            for (int i = 0; i < ROLE_N; i++) {
                if (!strcmp(key, k_roles[i].key) && parse_col(val, &col)) { ov->val[i] = col; ov->set |= (1ULL << i); break; }
            }
        }
    }
    heap_caps_free(buf);
    return !legacy && got_bg && got_fg && got_ac;
}

int k85_theme_find_by_file(const char *fname) {
    if (!fname) return -1;
    for (int i = 0; i < s_custom_count; i++) {
        if (!strcasecmp(s_custom_files[i], fname)) return K85_THEME_COUNT + i;
    }
    return -1;
}

static void load_kv_dir(const char *dir) {
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *ent;
    while ((ent = readdir(d)) != nullptr && s_custom_count < K85_CUSTOM_THEME_MAX) {
        const size_t l = strlen(ent->d_name);
        if (l < 5 || l >= sizeof(s_custom_files[0]) || strcasecmp(ent->d_name + l - 4, ".thm") != 0) continue;
        if (k85_theme_find_by_file(ent->d_name) >= 0) continue;   // already loaded (other folder / old format)
        char full[192];
        snprintf(full, sizeof(full), "%s/%s", dir, ent->d_name);
        const int i = s_custom_count;
        k85_theme_t th = {};
        if (kv_theme_file(full, ent->d_name, &th, s_custom_names[i], s_custom_icons[i], &s_ov[i])) {
            snprintf(s_custom_files[i], sizeof(s_custom_files[0]), "%s", ent->d_name);
            snprintf(s_custom_paths[i], sizeof(s_custom_paths[0]), "%.63s", full);
            s_custom_themes[i] = th;
            s_custom_count++;
        }
    }
    closedir(d);
}

// colours of one part of a theme file (BIOS / GRUB screens): "<part>.bg" etc. first, then bg / fg / accent
bool k85_thm_file_colors(const char *path, const char *part, uint32_t *bg, uint32_t *fg, uint32_t *ac) {
    char *buf = thm_read(path);
    if (!buf) return false;
    static const char *const nm[3] = { "bg", "fg", "accent" };
    char kk[3][20];
    for (int i = 0; i < 3; i++) snprintf(kk[i], sizeof(kk[i]), "%s.%s", part, nm[i]);
    uint32_t gen[3] = {0, 0, 0}, prt[3] = {0, 0, 0};
    bool hg[3] = {false, false, false}, hp[3] = {false, false, false};
    bool any = false, first = true;
    char *p = buf, *key, *val;
    while (thm_next(&p, &key, &val)) {
        if (!val) {
            if (first && strchr(key, '|')) {   // old one-line theme: name|BG|FG|ACCENT|...
                char *f[4] = { key, nullptr, nullptr, nullptr };
                int n = 1;
                char *t = key;
                while (n < 4) {
                    char *bar = strchr(t, '|');
                    if (!bar) break;
                    *bar = 0;
                    t = bar + 1;
                    f[n++] = t;
                }
                if (n >= 4) {
                    *bg = (uint32_t)strtoul(f[1], nullptr, 16);
                    *fg = (uint32_t)strtoul(f[2], nullptr, 16);
                    *ac = (uint32_t)strtoul(f[3], nullptr, 16);
                    any = true;
                }
                break;
            }
            first = false;
            continue;
        }
        first = false;
        uint32_t c = 0;
        if (!parse_col(val, &c)) continue;
        for (int i = 0; i < 3; i++) {
            if (!strcmp(key, nm[i])) { gen[i] = c; hg[i] = true; }
            else if (!strcmp(key, kk[i])) { prt[i] = c; hp[i] = true; }
        }
    }
    heap_caps_free(buf);
    uint32_t *out[3] = { bg, fg, ac };
    for (int i = 0; i < 3; i++) {
        if (hp[i]) { *out[i] = prt[i]; any = true; }
        else if (hg[i]) { *out[i] = gen[i]; any = true; }
    }
    return any;
}

void k85_themes_load_custom(void) {
    memset(s_ov, 0, sizeof(s_ov));
    s_theme_gen++;
    k85_load_legacy_themes();
    load_kv_dir(K85_THEMES_DIR);
    load_kv_dir(K85_THEMES_DIR2);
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
            for (int i = 0; i < 3; i++) {
                if (o.wall[i][0]) { snprintf(cur.wall[i], sizeof(cur.wall[i]), "%s", o.wall[i]); cur.wall_dim[i] = o.wall_dim[i]; }
            }
            if (o.banner[0]) { snprintf(cur.banner, sizeof(cur.banner), "%s", o.banner); cur.banner_dim = o.banner_dim; }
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
    return k85_get_theme_by_index(g_config.theme_idx);
}

uint32_t k85_get_bg(void)     { return k85_get_theme()->bg; }
uint32_t k85_get_fg(void)     { return k85_get_theme()->fg; }
uint32_t k85_get_accent(void) { return k85_get_theme()->accent; }

// K85TH4: the GRUB screen and the BIOS read their colours from /littlefs/grub/theme.thm and /littlefs/bios/theme.thm.
// Copies the active theme there (a built-in theme becomes a small generated file). Nothing is written when the file is already identical.
static bool thm_put(const char *dst, const char *data, size_t n) {
    char *old = (char *)heap_caps_malloc(THM_MAX_BYTES + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (old) {
        bool same = false;
        FILE *f = fopen(dst, "rb");
        if (f) {
            const size_t m = fread(old, 1, THM_MAX_BYTES + 1, f);
            fclose(f);
            same = (m == n && memcmp(old, data, n) == 0);
        }
        heap_caps_free(old);
        if (same) return true;
    }
    char tmp[72];
    snprintf(tmp, sizeof(tmp), "%s.tmp", dst);
    FILE *o = fopen(tmp, "wb");
    if (!o) return false;
    bool ok = (fwrite(data, 1, n, o) == n);
    if (fclose(o) != 0) ok = false;
    if (!ok) { remove(tmp); return false; }
    remove(dst);
    return rename(tmp, dst) == 0;
}

void k85_theme_sync_boot(void) {
    int idx = g_config.theme_idx;
    const int total = k85_theme_count();
    if (idx >= total) idx = total - 1;
    if (idx < 0) idx = 0;
    char *buf = (char *)heap_caps_malloc(THM_MAX_BYTES + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf) return;
    size_t n = 0;
    if (idx >= K85_THEME_COUNT) {
        FILE *f = fopen(s_custom_paths[idx - K85_THEME_COUNT], "rb");
        if (f) { n = fread(buf, 1, THM_MAX_BYTES, f); fclose(f); }
        if (n && !memchr(buf, '=', n)) n = 0;          // an old one-line theme: generate the file instead
    }
    if (n == 0) {
        const k85_theme_t *t = k85_get_theme_by_index(idx);
        const int w = snprintf(buf, 120, "bg=#%06X\nfg=#%06X\naccent=#%06X\n", (unsigned)(t->bg & 0xFFFFFF), (unsigned)(t->fg & 0xFFFFFF), (unsigned)(t->accent & 0xFFFFFF));
        n = w > 0 ? (size_t)w : 0;
    }
    if (n) {
        mkdir("/littlefs/grub", 0755);
        mkdir("/littlefs/bios", 0755);
        thm_put("/littlefs/grub/theme.thm", buf, n);
        thm_put("/littlefs/bios/theme.thm", buf, n);
    }
    heap_caps_free(buf);
}

#pragma GCC diagnostic pop