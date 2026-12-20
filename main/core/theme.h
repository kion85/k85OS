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

const k85_theme_t *k85_get_theme(void);

uint32_t k85_get_bg(void);
uint32_t k85_get_fg(void);
uint32_t k85_get_accent(void);

// Custom themes: /littlefs/*.thm and /littlefs/themes/*.thm (K85TH3: both folders).
// Formats: key=value lines (see themes_examples/full_example.thm) or the old one-line
// name|BGHEX|FGHEX|ACCENTHEX|dark(0/1)|icon(bar/bolt)
void k85_themes_load_custom(void);

int k85_theme_count(void);
const k85_theme_t *k85_get_theme_by_index(int idx);

// K85TH3: absolute index of a custom theme by its FILE name (e.g. "frost.thm"), -1 if it is not loaded
int k85_theme_find_by_file(const char *fname);

// K85TH4: copies the active theme to /littlefs/grub/theme.thm and /littlefs/bios/theme.thm (GRUB screen and BIOS read their colours from there)
void k85_theme_sync_boot(void);

// K85TH3: colours of one part ("bios" or "boot") from a theme file: "<part>.bg/fg/accent" first,
// then the generic bg/fg/accent, also understands the old one-line format. The values you pass in are the defaults.
bool k85_thm_file_colors(const char *path, const char *part, uint32_t *bg, uint32_t *fg, uint32_t *accent);

// K85TH2/3: every colour of the interface as a "role" plus the media of a theme.
// A .thm file can set any of them; the roles it leaves out are derived from bg / fg / accent.
typedef struct {
    uint32_t sel_fg, title, dim, border, icon;
    uint32_t sb_bg, sb_fg;
    uint32_t lock_clock, lock_text, lock_hint;
    uint32_t snow, snow2, drift;
    uint32_t tree1, tree2, tree3, trunk, star;
    uint32_t orn1, orn2, orn3, orn4, orn_off;
    uint32_t gar1, gar2, gar3, gar4, gar_off, gar_wire;
    uint32_t hat, hat_trim;
    uint32_t sel_bg, page_num;
    uint32_t lock_top, lock_bot, lock_snow1, lock_snow2, lock_snow3;   // K85TH5: lock screen scene "Snow": background top / bottom, flake colours   // K85TH3
    char wall[3][48];            // wallpaper files in /littlefs/wall: lock, main, system ("" = none)
    uint8_t wall_dim[3];         // 0..90
    char banner[48];             // status bar banner image ("" = none)
    uint8_t banner_dim;
} k85_theme_ex_t;

const k85_theme_ex_t *k85_get_theme_ex(void);