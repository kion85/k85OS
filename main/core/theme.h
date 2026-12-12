#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    const char *name;
    uint32_t bg;
    uint32_t fg;
    uint32_t accent;
    bool dark;
    const char *batt_icon;  // "bar" | "bolt"
} k85_theme_t;

#define K85_THEME_COUNT 7   // K85NY13: + New Year, Red
#define K85_THEME_NY_IDX 5
#define K85_THEME_RED_IDX 6

extern const k85_theme_t k85_themes[K85_THEME_COUNT];

// Берёт индекс из g_config.theme_idx (с защитой от выхода за границы),
// охватывает и встроенные, и кастомные темы.
const k85_theme_t *k85_get_theme(void);

uint32_t k85_get_bg(void);
uint32_t k85_get_fg(void);
uint32_t k85_get_accent(void);

// ---------- Кастомные темы ----------
// Загружает темы из /littlefs/themes/*.thm (вызывать раз при старте).
// Формат файла (одна строка): name|BGHEX|FGHEX|ACCENTHEX|dark(0/1)|icon(bar/bolt)
// Например: MyTheme|001030|FFFFFF|00FFFF|0|bar
void k85_themes_load_custom(void);

// Общее число тем (встроенные + кастомные) — используй вместо K85_THEME_COUNT
// при переключении/переборе тем.
int k85_theme_count(void);

// Доступ по абсолютному индексу (0..k85_theme_count()-1)
const k85_theme_t *k85_get_theme_by_index(int idx);

// K85TH2: every colour of the interface as a "role". A .thm file (key=value lines) can set any of them;
// the roles it leaves out are derived from bg / fg / accent. See themes_examples/frost.thm.
typedef struct {
    uint32_t sel_fg, title, dim, border, icon;
    uint32_t sb_bg, sb_fg;
    uint32_t lock_clock, lock_text, lock_hint;
    uint32_t snow, snow2, drift;
    uint32_t tree1, tree2, tree3, trunk, star;
    uint32_t orn1, orn2, orn3, orn4, orn_off;
    uint32_t gar1, gar2, gar3, gar4, gar_off, gar_wire;
    uint32_t hat, hat_trim;
} k85_theme_ex_t;

// roles of the active theme (cached; rebuilt when the theme changes or the themes are reloaded)
const k85_theme_ex_t *k85_get_theme_ex(void);