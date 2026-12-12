#pragma once
// K85FUN1: capybara drawing and the boot jingle (header only)
#include "M5Unified.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "sound.h"
#include "config.h"
#include "theme.h"   // K85TH2
#include <ctime>

static inline bool k85_festive(void) {
    if (g_config.ny_mode == 1) return true;   // K85NY5: Settings -> New Year
    if (g_config.ny_mode == 2) return false;
    time_t n = time(nullptr);
    struct tm t;
    localtime_r(&n, &t);
    if (t.tm_year + 1900 < 2024) return true;   // K85NY7: clock not set yet: assume the festive season
    return t.tm_mon == 11 || (t.tm_mon == 0 && t.tm_mday <= 10);
}

// K85TH2: festive decoration with colours from the theme roles
static inline void k85_ny_garland_row(lgfx::LovyanGFX &d, int w, int h) {
    if (!k85_festive()) return;
    const k85_theme_ex_t *t = k85_get_theme_ex();
    const uint32_t gc[4] = { t->gar1, t->gar2, t->gar3, t->gar4 };
    const int ph = (int)((esp_timer_get_time() / 500000) & 1);
    d.drawFastHLine(0, 0, w, t->gar_wire);
    for (int x = 4, i = 0; x < w; x += 12, i++) d.fillRect(x - 1, 0, 3, h, ((i + ph) & 1) ? gc[i & 3] : t->gar_off);
}
static inline void k85_ny_tree_t(lgfx::LovyanGFX &d, int cx, int by) {
    const k85_theme_ex_t *t = k85_get_theme_ex();
    const int ph = (int)((esp_timer_get_time() / 500000) & 1);
    d.fillRect(cx - 2, by - 5, 5, 6, t->trunk);
    d.fillTriangle(cx - 15, by - 5, cx + 15, by - 5, cx, by - 26, t->tree3);
    d.fillTriangle(cx - 12, by - 20, cx + 12, by - 20, cx, by - 38, t->tree2);
    d.fillTriangle(cx - 8, by - 33, cx + 8, by - 33, cx, by - 48, t->tree1);
    static const int8_t ob[7][2] = { {-8, -8}, {6, -10}, {-2, -15}, {10, -8}, {-7, -24}, {5, -27}, {-3, -36} };
    const uint32_t oc[4] = { t->orn1, t->orn2, t->orn3, t->orn4 };
    for (int i = 0; i < 7; i++) d.fillCircle(cx + ob[i][0], by + ob[i][1], 2, ((i + ph) & 1) ? oc[i & 3] : t->orn_off);
    d.fillCircle(cx, by - 51, 3, t->star);
}
static inline void k85_ny_scene_t(void) {
    if (!k85_festive()) return;
    auto &d = M5.Display;
    const k85_theme_ex_t *t = k85_get_theme_ex();
    const int w = d.width(), h = d.height();
    if (h < 60 || w < 100) return;
    for (int i = 0; i < 22; i++) {
        const int x = (i * 53 + 17) % w, y = (i * 29 + 13) % (h - 16) + 14;
        d.drawPixel(x, y, t->snow);
        if (i % 4 == 0) { d.drawPixel(x - 1, y, t->snow2); d.drawPixel(x + 1, y, t->snow2); d.drawPixel(x, y - 1, t->snow2); d.drawPixel(x, y + 1, t->snow2); }
    }
    d.fillRect(0, h - 3, w, 3, t->drift);
    for (int x = 6; x < w; x += 18) d.fillCircle(x, h, 6, t->drift);
    k85_ny_tree_t(d, w - 24, h - 6);
}
static inline void k85_ny_scene_lite_t(void) {
    if (!k85_festive()) return;
    auto &d = M5.Display;
    const k85_theme_ex_t *t = k85_get_theme_ex();
    const int w = d.width(), h = d.height();
    if (h < 60 || w < 100) return;
    for (int i = 0; i < 16; i++) {
        const int x = (i * 53 + 17) % w, y = (i * 29 + 13) % (h - 16) + 14;
        d.drawPixel(x, y, t->snow);
        if (i % 4 == 0) { d.drawPixel(x - 1, y, t->snow2); d.drawPixel(x + 1, y, t->snow2); d.drawPixel(x, y - 1, t->snow2); d.drawPixel(x, y + 1, t->snow2); }
    }
    d.fillRect(0, h - 3, w, 3, t->drift);
    for (int x = 8; x < w; x += 30) d.fillCircle(x, h, 5, t->drift);
}
static inline void k85_ny_hat_t(int cx, int cy, int r) {
    if (!k85_festive()) return;
    auto &d = M5.Display;
    const k85_theme_ex_t *t = k85_get_theme_ex();
    const int hw = (r < 6 ? 6 : r) * 2 / 3 + 2;
    const int by = cy - r + 2;
    const int bh = (r < 8) ? 2 : 3;
    d.fillTriangle(cx - hw, by, cx + hw, by, cx + hw / 2 + 2, by - hw, t->hat);
    d.fillRect(cx - hw - 1, by, 2 * hw + 3, bh, t->hat_trim);
    d.fillCircle(cx + hw / 2 + 2, by - hw, (r < 8) ? 1 : 2, t->hat_trim);
}
// K85NY8: festive scene (tree, snow, snow drift), drawn over the screen background; Dec 31 check
static inline void k85_ny_tree(lgfx::LovyanGFX &d, int cx, int by) {
    k85_ny_tree_t(d, cx, by); return;   // K85TH2
    const int ph = (int)((esp_timer_get_time() / 500000) & 1);
    d.fillRect(cx - 2, by - 5, 5, 6, (uint32_t)0x6B4423);
    d.fillTriangle(cx - 15, by - 5, cx + 15, by - 5, cx, by - 26, (uint32_t)0x1E7A3C);
    d.fillTriangle(cx - 12, by - 20, cx + 12, by - 20, cx, by - 38, (uint32_t)0x25994A);
    d.fillTriangle(cx - 8, by - 33, cx + 8, by - 33, cx, by - 48, (uint32_t)0x2FB85C);
    static const int8_t ob[7][2] = { {-8, -8}, {6, -10}, {-2, -15}, {10, -8}, {-7, -24}, {5, -27}, {-3, -36} };
    static const uint32_t oc[4] = { (uint32_t)0xFF3030, (uint32_t)0xFFC83D, (uint32_t)0x4FC3F7, (uint32_t)0xFF80C0 };
    for (int i = 0; i < 7; i++) d.fillCircle(cx + ob[i][0], by + ob[i][1], 2, ((i + ph) & 1) ? oc[i & 3] : (uint32_t)0xC8C8D8);
    d.fillCircle(cx, by - 51, 3, ph ? (uint32_t)0xFFE082 : (uint32_t)0xFFC107);
}
static inline void k85_ny_scene(void) {
    k85_ny_scene_t(); return;   // K85TH2
    if (!k85_festive()) return;
    auto &d = M5.Display;
    const int w = d.width(), h = d.height();
    if (h < 60 || w < 100) return;
    for (int i = 0; i < 22; i++) {
        int x = (i * 53 + 17) % w, y = (i * 29 + 13) % (h - 16) + 14;
        d.drawPixel(x, y, (uint32_t)0xFFFFFF);
        if (i % 4 == 0) { d.drawPixel(x - 1, y, (uint32_t)0xCCCCFF); d.drawPixel(x + 1, y, (uint32_t)0xCCCCFF); d.drawPixel(x, y - 1, (uint32_t)0xCCCCFF); d.drawPixel(x, y + 1, (uint32_t)0xCCCCFF); }
    }
    d.fillRect(0, h - 3, w, 3, (uint32_t)0xEAF2FF);
    for (int x = 6; x < w; x += 18) d.fillCircle(x, h, 6, (uint32_t)0xEAF2FF);
    k85_ny_tree(d, w - 24, h - 6);
}
// K85NY9: light festive scene for app screens (snow and a snow drift, no tree)
static inline void k85_ny_scene_lite(void) {
    k85_ny_scene_lite_t(); return;   // K85TH2
    if (!k85_festive()) return;
    auto &d = M5.Display;
    const int w = d.width(), h = d.height();
    if (h < 60 || w < 100) return;
    for (int i = 0; i < 16; i++) {
        const int x = (i * 53 + 17) % w, y = (i * 29 + 13) % (h - 16) + 14;
        d.drawPixel(x, y, (uint32_t)0xFFFFFF);
        if (i % 4 == 0) { d.drawPixel(x - 1, y, (uint32_t)0xCCCCFF); d.drawPixel(x + 1, y, (uint32_t)0xCCCCFF); d.drawPixel(x, y - 1, (uint32_t)0xCCCCFF); d.drawPixel(x, y + 1, (uint32_t)0xCCCCFF); }
    }
    d.fillRect(0, h - 3, w, 3, (uint32_t)0xEAF2FF);
    for (int x = 8; x < w; x += 30) d.fillCircle(x, h, 5, (uint32_t)0xEAF2FF);
}
// K85NY10: blinking garland along the top edge for any canvas or display (games)
static inline void k85_ny_lights_gfx(lgfx::LovyanGFX &d) {
    k85_ny_garland_row(d, d.width(), 3); return;   // K85TH2
    if (!k85_festive()) return;
    static const uint32_t gc[4] = {(uint32_t)0xFF3030, (uint32_t)0xFFC83D, (uint32_t)0x2EC4B6, (uint32_t)0x7BD88F};
    const int ph = (int)((esp_timer_get_time() / 500000) & 1);
    const int w = d.width();
    for (int x = 4, i = 0; x < w; x += 12, i++) d.fillRect(x - 1, 0, 3, 3, ((i + ph) & 1) ? gc[i & 3] : (uint32_t)0x1B3B24);
}
// K85NY11: Santa hat on top of a menu icon (cx, cy = icon centre, r = icon radius)
static inline void k85_ny_hat(int cx, int cy, int r) {
    k85_ny_hat_t(cx, cy, r); return;   // K85TH2
    if (!k85_festive()) return;
    auto &d = M5.Display;
    const int hw = (r < 6 ? 6 : r) * 2 / 3 + 2;
    const int by = cy - r + 2;
    const int bh = (r < 8) ? 2 : 3;
    d.fillTriangle(cx - hw, by, cx + hw, by, cx + hw / 2 + 2, by - hw, (uint32_t)0xE63946);
    d.fillRect(cx - hw - 1, by, 2 * hw + 3, bh, (uint32_t)0xFFFFFF);
    d.fillCircle(cx + hw / 2 + 2, by - hw, (r < 8) ? 1 : 2, (uint32_t)0xFFFFFF);
}
// K85NY15: New Year night (31 Dec and 1 Jan): the greeting in the status bar
static inline bool k85_ny_night(void) {
    if (!k85_festive()) return false;
    time_t n = time(nullptr);
    struct tm t;
    localtime_r(&n, &t);
    return t.tm_year + 1900 >= 2024 && ((t.tm_mon == 11 && t.tm_mday == 31) || (t.tm_mon == 0 && t.tm_mday == 1));
}
static inline bool k85_ny_eve(void) {
    if (!k85_festive()) return false;
    time_t n = time(nullptr);
    struct tm t;
    localtime_r(&n, &t);
    return t.tm_year + 1900 >= 2024 && t.tm_mon == 11 && t.tm_mday == 31;
}
// K85NY5: sparse snow for list screens
static inline void k85_ny_snow(void) { k85_ny_scene(); }   // K85NY8: full festive scene
static inline void k85_ny_snow_old(void) {
    if (!k85_festive()) return;
    auto &d = M5.Display;
    int w = d.width(), h = d.height();
    if (h < 40) return;
    for (int i = 0; i < 16; i++) {
        int x = (i * 53 + 17) % w, y = (i * 29 + 13) % (h - 16) + 14;
        d.drawPixel(x, y, (uint32_t)0xFFFFFF);
        if (i % 4 == 0) { d.drawPixel(x - 1, y, (uint32_t)0xCCCCFF); d.drawPixel(x + 1, y, (uint32_t)0xCCCCFF); d.drawPixel(x, y - 1, (uint32_t)0xCCCCFF); d.drawPixel(x, y + 1, (uint32_t)0xCCCCFF); }
    }
}
static inline void k85_draw_capybara(int ox, int oy, bool blink) {
    auto &d = M5.Display;
    const uint32_t brown = (uint32_t)0xA9743F, light = (uint32_t)0xCFA066, dark = (uint32_t)0x5A3A1E;
    d.drawFastHLine(ox, oy + 40, 54, (uint32_t)0x3CB043);
    d.fillEllipse(ox + 31, oy + 24, 19, 11, brown);
    d.fillEllipse(ox + 31, oy + 30, 14, 5, light);
    d.fillRoundRect(ox + 16, oy + 31, 4, 9, 2, dark);
    d.fillRoundRect(ox + 23, oy + 31, 4, 9, 2, dark);
    d.fillRoundRect(ox + 38, oy + 31, 4, 9, 2, dark);
    d.fillRoundRect(ox + 45, oy + 31, 4, 9, 2, dark);
    d.fillRoundRect(ox + 4, oy + 11, 22, 17, 7, brown);
    d.fillEllipse(ox + 6, oy + 17, 2, 3, dark);
    if (blink) d.drawFastHLine(ox + 13, oy + 16, 4, dark); else d.fillCircle(ox + 15, oy + 16, 1, (uint32_t)0x000000);
    d.fillCircle(ox + 22, oy + 12, 3, brown);
    d.fillCircle(ox + 22, oy + 12, 1, dark);
    if (k85_festive()) {
        d.fillTriangle(ox + 6, oy + 11, ox + 24, oy + 11, ox + 20, oy + 1, (uint32_t)0xE63946);
        d.fillRect(ox + 5, oy + 10, 20, 3, (uint32_t)0xFFFFFF);
        d.fillCircle(ox + 21, oy + 1, 2, (uint32_t)0xFFFFFF);
    } else d.fillCircle(ox + 14, oy + 9, 3, (uint32_t)0xFF9A1F);
    if (!k85_festive()) d.fillRect(ox + 14, oy + 5, 2, 3, (uint32_t)0x3CB043);
}

static inline void k85_draw_heart(int x, int y, uint32_t col) {
    auto &d = M5.Display;
    d.fillCircle(x + 3, y + 3, 3, col);
    d.fillCircle(x + 9, y + 3, 3, col);
    d.fillTriangle(x, y + 5, x + 12, y + 5, x + 6, y + 12, col);
}
struct K85JNote { uint16_t f, d; };

static inline void k85_jingle_task(void *) {
    static const K85JNote song_x[] = {
        {659,150},{659,150},{659,300},{0,50},{659,150},{659,150},{659,300},{0,50},
        {659,150},{784,150},{523,225},{587,75},{659,450},{0,100},
        {698,150},{698,150},{698,225},{698,75},{698,150},{659,150},{659,150},{659,75},{659,75},{659,150},{587,150},{587,150},{659,150},{587,300},{784,300},
    };
    static const K85JNote song_n[] = {
        {523,110},{659,110},{784,110},{1047,220},{0,60},
        {988,110},{880,110},{784,110},{880,220},{0,60},
        {659,110},{784,110},{1047,110},{1319,220},{0,60},
        {1175,110},{1047,110},{988,110},{1047,110},{784,110},{1047,330},
    };
    const bool k85_fx = k85_festive();
    const K85JNote *song = k85_fx ? song_x : song_n;
    const size_t k85_cnt = k85_fx ? sizeof(song_x) / sizeof(song_x[0]) : sizeof(song_n) / sizeof(song_n[0]);
    for (size_t i = 0; i < k85_cnt; i++) {
        if (song[i].f) {
            k85_play_tone(song[i].f, song[i].d);
            vTaskDelay(pdMS_TO_TICKS(song[i].d));
            k85_speaker_stop();
            vTaskDelay(pdMS_TO_TICKS(15));
        } else {
            vTaskDelay(pdMS_TO_TICKS(song[i].d));
        }
    }
    vTaskDelete(nullptr);
}

static inline void k85_boot_jingle_start(void) {
    if (!g_config.post_beep_enabled || g_config.sound_muted) return;
    xTaskCreate(k85_jingle_task, "k85jingle", 4096, nullptr, 2, nullptr);
}