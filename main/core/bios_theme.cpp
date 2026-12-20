#include "k85_fun.h"   // K85NY5
#include "bios_theme.h"
#include "theme.h"

#include <cstdio>
#include <cstring>
#include <cstdlib>

K85BiosTheme k85_bios_theme_load(void) {
    K85BiosTheme t = { k85_festive() ? 0x0B2A1Eu : 0x000000u, 0xFFFFFF, k85_festive() ? 0xFF4040u : 0x00FFFFu }; /* K85NY8 */ /* K85NY5 */ // default
    // K85TH3: key=value (bios.bg / bios.fg / bios.accent, else bg / fg / accent) or the old one-line format
    k85_thm_file_colors(K85_BIOS_THEME_ACTIVE_FILE, "bios", &t.bg, &t.fg, &t.accent);
    return t;
}