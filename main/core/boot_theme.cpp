#include "k85_fun.h"   // K85NY5
#include "boot_theme.h"
#include "theme.h"

#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <sys/stat.h>

K85BootTheme k85_boot_theme_load(void) {
    K85BootTheme t = { k85_festive() ? 0x0B2A1Eu : 0x000000u, 0xFFFFFF, k85_festive() ? 0xFF4040u : 0x00FFFFu }; /* K85NY8 */ /* K85NY5 */ // default

    struct stat st;
    if (stat(K85_BOOT_THEME_DIR, &st) != 0) {
        mkdir(K85_BOOT_THEME_DIR, 0755);
        return t;
    }
    // K85TH3: key=value (boot.bg / boot.fg / boot.accent, else bg / fg / accent) or the old one-line format
    k85_thm_file_colors(K85_BOOT_THEME_ACTIVE_FILE, "boot", &t.bg, &t.fg, &t.accent);
    return t;
}