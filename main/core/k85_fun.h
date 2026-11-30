#pragma once
// K85FUN1: capybara drawing and the boot jingle (header only)
#include "M5Unified.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sound.h"
#include "config.h"

static inline void k85_draw_capybara(int ox, int oy, bool blink) {
    auto &d = M5.Display;
    const uint32_t brown = 0xA9743F, light = 0xCFA066, dark = 0x5A3A1E;
    d.drawFastHLine(ox, oy + 40, 54, 0x3CB043);
    d.fillEllipse(ox + 31, oy + 24, 19, 11, brown);
    d.fillEllipse(ox + 31, oy + 30, 14, 5, light);
    d.fillRoundRect(ox + 16, oy + 31, 4, 9, 2, dark);
    d.fillRoundRect(ox + 23, oy + 31, 4, 9, 2, dark);
    d.fillRoundRect(ox + 38, oy + 31, 4, 9, 2, dark);
    d.fillRoundRect(ox + 45, oy + 31, 4, 9, 2, dark);
    d.fillRoundRect(ox + 4, oy + 11, 22, 17, 7, brown);
    d.fillEllipse(ox + 6, oy + 17, 2, 3, dark);
    if (blink) d.drawFastHLine(ox + 13, oy + 16, 4, dark); else d.fillCircle(ox + 15, oy + 16, 1, 0x000000);
    d.fillCircle(ox + 22, oy + 12, 3, brown);
    d.fillCircle(ox + 22, oy + 12, 1, dark);
    d.fillCircle(ox + 14, oy + 9, 3, 0xFF9A1F);
    d.fillRect(ox + 14, oy + 5, 2, 3, 0x3CB043);
}

static inline void k85_draw_heart(int x, int y, uint32_t col) {
    auto &d = M5.Display;
    d.fillCircle(x + 3, y + 3, 3, col);
    d.fillCircle(x + 9, y + 3, 3, col);
    d.fillTriangle(x, y + 5, x + 12, y + 5, x + 6, y + 12, col);
}
struct K85JNote { uint16_t f, d; };

static inline void k85_jingle_task(void *) {
    static const K85JNote song[] = {
        {523,110},{659,110},{784,110},{1047,220},{0,60},
        {988,110},{880,110},{784,110},{880,220},{0,60},
        {659,110},{784,110},{1047,110},{1319,220},{0,60},
        {1175,110},{1047,110},{988,110},{1047,110},{784,110},{1047,330},
    };
    for (size_t i = 0; i < sizeof(song) / sizeof(song[0]); i++) {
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