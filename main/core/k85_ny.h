#pragma once
// K85NY8: New Year midnight show (fireworks, quiet music, credits, capybara) and the Settings -> New Year menu
#include "k85_fun.h"
#include "headless.h"   // K85NY9
#include "version.h"
#include "lang.h"
#include "input.h"
#include "power.h"
#include "sound.h"
#include "config.h"
#include "theme.h"
#include "mp3_decode.h"
#include "common.h"
#include "wifi.h"
#include "log.h"
#include "driver/gpio.h"
#include "heavy_lock.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include <sys/stat.h>

// K85NYPS: the song comes from the GitHub release straight into PSRAM; a /littlefs/ny.mp3 wins if it exists
inline volatile bool k85_ny_fetching = false;
inline bool k85_ny_file_ok(void) {
    struct stat st;
    return stat("/littlefs/ny.mp3", &st) == 0 && st.st_size >= 100000;
}
inline const char *k85_ny_song_path(void) { return k85_ny_file_ok() ? "/littlefs/ny.mp3" : "psram:"; }   // K85NYFS
inline bool k85_ny_song_missing(void) { return !k85_ny_file_ok() && !k85_mp3_has_mem(); }
inline bool k85_ny_song_fetch(void) {
    for (int i = 0; k85_ny_fetching && i < 300; i++) vTaskDelay(pdMS_TO_TICKS(100));   // K85NYVOL: wait for the background download
    if (k85_mp3_has_mem()) return true;
    if (k85_ny_fetching || !k85_wifi_is_connected()) return false;
    K85HeavyLockGuard lock(5000);
    if (!lock.held) return false;
    k85_ny_fetching = true;
    const long cap = 1500000;
    esp_http_client_config_t cfg = {};
    cfg.url = "https://github.com/kion85/apps_k85os/releases/download/music/ny.mp3";
    cfg.crt_bundle_attach = esp_crt_bundle_attach;
    cfg.buffer_size = 2048;
    cfg.buffer_size_tx = 2048;
    cfg.timeout_ms = 10000;
    cfg.user_agent = "k85OS-device";
    esp_http_client_handle_t h = esp_http_client_init(&cfg);
    uint8_t *buf = (uint8_t *)heap_caps_malloc(cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    bool ok = false;
    for (int hop = 0; h && buf && hop < 5; hop++) {
        if (esp_http_client_open(h, 0) != ESP_OK) break;
        const long len = (long)esp_http_client_fetch_headers(h);
        const int code = esp_http_client_get_status_code(h);
        if (code == 301 || code == 302 || code == 307 || code == 308) {
            esp_http_client_set_redirection(h);
            esp_http_client_close(h);
            continue;
        }
        if (code != 200 || len > cap) break;
        long got = 0;
        int r;
        while (got < cap && (r = esp_http_client_read(h, (char *)buf + got, (cap - got) > 2048 ? 2048 : (int)(cap - got))) > 0) got += r;
        const bool mp3 = got >= 100000 && (!memcmp(buf, "ID3", 3) || (buf[0] == 0xFF && (buf[1] & 0xE0) == 0xE0));
        if (mp3 && (len <= 0 || got == len)) {
            uint8_t *fit = (uint8_t *)heap_caps_realloc(buf, (size_t)got, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            k85_mp3_set_mem(fit ? fit : buf, (size_t)got);
            buf = nullptr;
            ok = true;
        }
        break;
    }
    if (h) esp_http_client_cleanup(h);
    if (buf) heap_caps_free(buf);
    k85_ny_fetching = false;
    return ok;
}
inline void k85_ny_fetch_task(void *) {
    const bool got = k85_ny_song_fetch(); k85_log("ny song: %s", got ? "downloaded" : "download failed");
    vTaskDelete(nullptr);
}
inline void k85_ny_fetch_bg(void) {   // festive season only, one try per 10 minutes
    static int64_t next = 0;
    const int64_t now = esp_timer_get_time();
    if (now < next || !k85_festive() || !k85_wifi_is_connected() || !k85_ny_song_missing()) return;
    next = now + 60000000LL;
    if (xTaskCreate(k85_ny_fetch_task, "k85_nyget", 8192, nullptr, 3, nullptr) != pdPASS) k85_log("ny song: no RAM for the task");
}

// dancing capybara: the move changes every 4 seconds
inline void k85_ny_dancer(lgfx::LovyanGFX &d, int cx, int by, float t) {
    const uint32_t brown = (uint32_t)0xA9743F, light = (uint32_t)0xCFA066, dark = (uint32_t)0x5A3A1E, red = (uint32_t)0xE63946, white = (uint32_t)0xFFFFFF;
    const int move = (int)(t / 4.0f) % 4;   // 0 = one leg, 1 = clap, 2 = jump, 3 = sway
    const int beat = (int)(t * 4.0f) & 1;
    const int side = (int)(t * 2.0f) & 1;
    int y = by - (beat ? 2 : 0), x = cx;
    if (move == 2) y = by - (int)(fabsf(sinf(t * 6.2832f)) * 10.0f);
    if (move == 3) x = cx + (int)(sinf(t * 6.2832f) * 5.0f);
    const int lu = (move == 0 && !side) ? 7 : 0, ru_ = (move == 0 && side) ? 7 : 0;
    d.fillRoundRect(x - 10 - lu / 2, y - 9 - lu, 7, 10, 3, dark);
    d.fillRoundRect(x + 3 + ru_ / 2, y - 9 - ru_, 7, 10, 3, dark);
    d.fillEllipse(x, y - 17, 13, 13, brown);
    d.fillEllipse(x, y - 15, 8, 8, light);
    if (move == 1) {
        const int gap = beat ? 8 : 2;
        d.fillRoundRect(x - gap - 6, y - 23, 7, 7, 3, dark);
        d.fillRoundRect(x + gap, y - 23, 7, 7, 3, dark);
    } else {
        const int up = side ? 10 : 0;
        d.fillRoundRect(x - 18, y - 20 - up, 8, 6, 3, dark);
        d.fillRoundRect(x + 10, y - 30 + up, 8, 6, 3, dark);
    }
    d.fillCircle(x - 10, y - 40, 3, brown);
    d.fillCircle(x + 10, y - 40, 3, brown);
    d.fillRoundRect(x - 12, y - 42, 25, 18, 7, brown);
    d.fillEllipse(x, y - 29, 8, 5, light);
    d.fillRect(x - 4, y - 31, 2, 1, dark);
    d.fillRect(x + 3, y - 31, 2, 1, dark);
    d.fillRect(x - 7, y - 37, 2, 3, (uint32_t)0x000000);
    d.fillRect(x + 6, y - 37, 2, 3, (uint32_t)0x000000);
    d.fillTriangle(x - 8, y - 42, x + 8, y - 42, x + 5, y - 52, red);
    d.fillRect(x - 9, y - 43, 19, 3, white);
    d.fillCircle(x + 6, y - 52, 2, white);
}

// K85NYSONG: /littlefs/ny.mp3 plays in its own task during the show
inline volatile bool k85_ny_song_on = false;
inline volatile bool k85_ny_song_stop_req = false;
inline void k85_ny_song_task(void *) {
    while (!k85_ny_song_stop_req && k85_mp3_decode_and_feed_next_frame(nullptr)) vTaskDelay(1);
    k85_ny_song_on = false;
    vTaskDelete(nullptr);
}
inline bool k85_ny_song_start(void) {
    K85Mp3Info info;
    if (g_config.sound_muted || !k85_mp3_open(k85_ny_song_path(), &info)) return false;
    k85_ny_song_stop_req = false;
    k85_ny_song_on = true;
    if (!k85_mp3_ring(true) || xTaskCreate(k85_ny_song_task, "k85_nysong", 6144, nullptr, 4, nullptr) != pdPASS) {
        k85_ny_song_on = false;
        k85_mp3_ring(false);
        k85_mp3_close();
        return false;
    }
    return true;
}
inline void k85_ny_song_stop(bool used) {
    if (!used) return;
    k85_ny_song_stop_req = true;
    while (k85_ny_song_on) vTaskDelay(pdMS_TO_TICKS(10));
    M5.Speaker.stop();
    vTaskDelay(pdMS_TO_TICKS(30));
    k85_mp3_ring(false);
    k85_mp3_close();
}
#include "../ui/list_menu.h"

#include "M5Unified.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <cstdio>
#include <cstring>
#include <cmath>
#include <ctime>
#include <unistd.h>

// K85NY15: automatic New Year theme: switched on once in the festive season, the old theme comes back afterwards
static inline void k85_ny_theme_tick(void) {
    k85_ny_fetch_bg();   // K85NYPS
    time_t n = time(nullptr);
    struct tm t;
    localtime_r(&n, &t);
    const bool clock_ok = (t.tm_year + 1900) >= 2025;
    if (k85_festive()) {
        if (clock_ok && !g_config.ny_theme_done && g_config.ny_mode != 2) {
            g_config.ny_prev_theme = g_config.theme_idx;
            g_config.theme_idx = K85_THEME_NY_IDX;
            g_config.ny_theme_done = true;
            k85_config_save();
        }
    } else if (clock_ok && g_config.ny_theme_done) {
        if (g_config.theme_idx == K85_THEME_NY_IDX) {
            const int p = g_config.ny_prev_theme;
            g_config.theme_idx = (p >= 0 && p != K85_THEME_NY_IDX && p < k85_theme_count()) ? p : 0;
        }
        g_config.ny_theme_done = false;
        g_config.ny_prev_theme = -1;
        k85_config_save();
    }
}
struct k85_ny_part_t { float x, y, vx, vy, life, max; uint32_t col; };
struct k85_ny_rocket_t { float x, y, ty; uint32_t col; bool on; };

static inline uint32_t k85_ny_shade(uint32_t c, int pct) {
    int r = (int)((c >> 16) & 255) * pct / 100;
    int g = (int)((c >> 8) & 255) * pct / 100;
    int b = (int)(c & 255) * pct / 100;
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

// true once, in the first 15 minutes of 1 January (clock must be set); shared between all files
inline bool k85_ny_midnight_due(void) {
    static int done_year = 0;
    if (g_config.ny_mode == 2) return false;
    time_t n = time(nullptr);
    struct tm t;
    localtime_r(&n, &t);
    const int y = t.tm_year + 1900;
    if (y < 2027 || done_year == y) return false;
    if (t.tm_mon != 0 || t.tm_mday != 1 || t.tm_hour != 0 || t.tm_min >= 15) return false;
    done_year = y;
    return true;
}

inline void k85_ny_show(void) {
    const int W = M5.Display.width(), H = M5.Display.height();
    M5Canvas cv(&M5.Display);
    cv.setColorDepth(16);
    cv.setPsram(true);
    if (!cv.createSprite(W, H)) return;
    const int NP = 110;
    k85_ny_part_t *ps = (k85_ny_part_t *)heap_caps_calloc(NP, sizeof(k85_ny_part_t), MALLOC_CAP_SPIRAM);
    char (*L)[56] = (char (*)[56])heap_caps_calloc(32, 56, MALLOC_CAP_SPIRAM);
    if (!ps || !L) {
        if (ps) heap_caps_free(ps);
        if (L) heap_caps_free(L);
        cv.deleteSprite();
        return;
    }
    cv.setFont(k85_ru_font());

    time_t n0 = time(nullptr);
    struct tm t0;
    localtime_r(&n0, &t0);
    int yr = t0.tm_year + 1900;
    if (yr < 2025) yr = 2027; else if (t0.tm_mon == 11) yr += 1;
    const bool ru = k85_lang_ru();

    int nl = 0;
    auto add = [&](const char *s) { if (nl < 32) snprintf(L[nl++], 56, "%s", s); };
    char ver[40], wh[48];
    snprintf(ver, sizeof(ver), "k85OS v%s", K85_FW_VERSION);
    snprintf(wh, sizeof(wh), ru ? "\u041f\u043e\u0436\u0435\u043b\u0430\u043d\u0438\u044f \u043d\u0430 %d \u0433\u043e\u0434:" : "Wishes for %d:", yr);
    add(ver);
    add("");
    add(ru ? "\u0421\u043e\u0437\u0434\u0430\u0442\u0435\u043b\u044c" : "Created by");
    add("kion85");
    add("");
    add(ru ? "\u0421 \u041d\u043e\u0432\u044b\u043c \u0433\u043e\u0434\u043e\u043c!" : "Happy New Year!");
    add(ru ? "\u0421\u043f\u0430\u0441\u0438\u0431\u043e, \u0447\u0442\u043e \u0442\u044b \u0441 k85OS" : "Thanks for using k85OS");
    add("");
    add(wh);
    add(ru ? "\u0417\u0434\u043e\u0440\u043e\u0432\u044c\u044f \u0438 \u0443\u0434\u0430\u0447\u0438" : "Health and good luck");
    add(ru ? "\u041d\u043e\u0432\u044b\u0445 \u0438\u0434\u0435\u0439 \u0438 \u043d\u043e\u0432\u043e\u0433\u043e \u043a\u043e\u0434\u0430" : "New ideas and new code");
    add(ru ? "\u041c\u0435\u043d\u044c\u0448\u0435 \u0431\u0430\u0433\u043e\u0432, \u0431\u043e\u043b\u044c\u0448\u0435 \u0437\u0430\u0440\u044f\u0434\u0430" : "Fewer bugs, fuller battery");
    add(ru ? "\u0427\u0442\u043e\u0431\u044b \u043c\u0435\u0447\u0442\u044b \u0441\u0431\u044b\u0432\u0430\u043b\u0438\u0441\u044c" : "May your dreams come true");
    add(ru ? "\u0422\u0435\u043f\u043b\u0430 \u0438 \u0445\u043e\u0440\u043e\u0448\u0438\u0445 \u0434\u0440\u0443\u0437\u0435\u0439" : "Warm days and good friends");
    add(ru ? "\u0421\u0442\u0430\u0431\u0438\u043b\u044c\u043d\u043e\u0439 \u043f\u0440\u043e\u0448\u0438\u0432\u043a\u0438 \u0432\u0435\u0441\u044c \u0433\u043e\u0434" : "Smooth firmware all year");
    add("");
    add(ru ? "Тикток-тестер:" : "TikTok tester:");
    add("@arduino1234364573");
    add(ru ? "спасибо, что испытал" : "thanks for trying");
    add(ru ? "прошивку и снял видео" : "it and making a video");
    add("");
    add(ru ? "Другу — спасибо" : "Thanks to a friend");
    add(ru ? "за песню!" : "for the song!");
    add("");
    add(ru ? "\u0414\u043e \u0432\u0441\u0442\u0440\u0435\u0447\u0438 \u0432 \u043d\u043e\u0432\u043e\u043c \u0433\u043e\u0434\u0443!" : "See you in the new year!");

    {   // quiet: the show never plays louder than 22 %
        int pct = k85_get_sound_volume();
        if (pct > 22) pct = 22;
        M5.Speaker.setVolume((uint8_t)(pct * 255 / 100));
    }

    const float song_len = (float)k85_mp3_duration(k85_ny_song_path());   // K85NYFIN
    const bool song = k85_ny_song_start();
    auto rnd = []() { return (float)(esp_random() & 0xFFFF) / 65535.0f; };
    static const uint32_t pal[6] = { (uint32_t)0xFF3030, (uint32_t)0xFFC83D, (uint32_t)0x4FC3F7, (uint32_t)0xFF80C0, (uint32_t)0x7BD88F, (uint32_t)0xFFFFFF };
    static const uint32_t tcol[3] = { (uint32_t)0xFFD54F, (uint32_t)0xFF6B6B, (uint32_t)0x7BD88F };
    static const uint16_t tune[][2] = {
        {330,210},{330,210},{330,420},{330,210},{330,210},{330,420},
        {330,210},{392,210},{262,315},{294,105},{330,840},
        {349,210},{349,210},{349,315},{349,105},{349,210},{330,210},{330,210},{330,105},{330,105},{330,210},{294,210},{294,210},{330,210},{294,420},{392,420},
        {0,420},
    };
    const int ntune = (int)(sizeof(tune) / sizeof(tune[0]));

    int pi = 0;
    auto burst = [&](float x, float y, int cnt, uint32_t col) {
        for (int i = 0; i < cnt; i++) {
            k85_ny_part_t &q = ps[pi];
            pi = (pi + 1) % NP;
            const float a = rnd() * 6.2832f, s = 25.0f + 65.0f * rnd();
            q.x = x; q.y = y; q.vx = cosf(a) * s; q.vy = sinf(a) * s;
            q.max = q.life = 0.8f + 0.7f * rnd();
            q.col = col;
        }
        if (!song) k85_play_tone(70 + (uint32_t)(rnd() * 70.0f), 45);   // a quiet pop
    };
    auto tx = [&](int x, int y, const char *s, uint32_t col, int sz) {
        cv.setTextSize(sz);
        cv.setTextColor((uint32_t)0x000000);
        cv.setCursor(x + 1, y + 1);
        cv.print(s);
        cv.setTextColor(col);
        cv.setCursor(x, y);
        cv.print(s);
    };
    auto title = [&](float t) {
        const int s1 = (W >= 14 * 12) ? 2 : 1;
        const int s2 = (W >= 5 * 18) ? 3 : 2;
        char yl[16];
        snprintf(yl, sizeof(yl), "%d!", yr);
        tx((W - 14 * 6 * s1) / 2, 12, "HAPPY NEW YEAR", tcol[(int)(t * 2.0f) % 3], s1);
        tx((W - (int)strlen(yl) * 6 * s2) / 2, 12 + 8 * s1 + 4, yl, (uint32_t)0xFFFFFF, s2);
    };
    auto ground = [&]() {
        cv.fillRect(0, H - 4, W, 4, (uint32_t)0xEAF2FF);
        k85_ny_tree(cv, W - 24, H - 6);
    };

    k85_ny_rocket_t rk[3];
    memset(rk, 0, sizeof(rk));
    const int LH = 14, ctop = 64, cbot = H - 7;
    const float CS = 12.0f, credit_start = 3.0f;
    const float t_end = credit_start + (float)(nl * LH + (cbot - ctop)) / CS;
    const int64_t t0us = esp_timer_get_time();
    int64_t last = t0us, next_note = 0;
    float next_launch = 0.2f;
    int ti = 0;
    bool aborted = false;
    int vol = k85_get_sound_volume(); if (vol > 22) vol = 22;   // K85NYVOL
    int64_t vol_held = 0, vol_next = 0, vol_show = 0;

    while (true) {
        k85_input_update();
        if (k85_ab_held(500)) { k85_wait_ab_release(); aborted = true; break; }
        const int64_t now = esp_timer_get_time();
        float dt = (float)(now - last) / 1000000.0f;
        last = now;
        if (dt > 0.05f) dt = 0.05f;
        const float t = (float)(now - t0us) / 1000000.0f;
        {   // K85NYVOL: hold B = louder, hold A = quieter (pins are low for the real and the web buttons)
            const bool a = gpio_get_level((gpio_num_t)11) == 0, b = gpio_get_level((gpio_num_t)12) == 0;
            if (a == b) vol_held = 0;
            else if (!vol_held) vol_held = now;
            else if (now - vol_held > 400000 && now >= vol_next) {
                vol += b ? 5 : -5;
                if (vol > 100) vol = 100;
                if (vol < 0) vol = 0;
                M5.Speaker.setVolume((uint8_t)(vol * 255 / 100));
                vol_next = now + 200000;
                vol_show = now + 1500000;
            }
        }
        const bool fin = song ? (song_len > 30.0f && t >= song_len - 15.0f) : (t >= t_end);   // K85NYFIN
        if ((song ? (!k85_ny_song_on && (fin || t >= t_end)) : (t >= t_end + 10.0f)) || t > 420.0f) break;

        const int64_t now_ms = now / 1000;
        if (!song && t < t_end - 1.0f && now_ms >= next_note) {
            if (tune[ti][0]) k85_play_tone(tune[ti][0], tune[ti][1]);
            next_note = now_ms + tune[ti][1] + 30;
            ti = (ti + 1) % ntune;
        }

        next_launch -= dt;
        if (!fin && next_launch <= 0.0f) {
            next_launch = (t < 3.0f) ? 0.35f + 0.4f * rnd() : 0.9f + 1.0f * rnd();
            for (int i = 0; i < 3; i++) {
                if (rk[i].on) continue;
                rk[i].on = true;
                rk[i].x = (float)W * (0.15f + 0.7f * rnd());
                rk[i].y = (float)H;
                rk[i].ty = (float)H * (0.15f + 0.3f * rnd());
                rk[i].col = pal[esp_random() % 6];
                break;
            }
        }
        for (int i = 0; i < 3; i++) {
            if (!rk[i].on) continue;
            rk[i].y -= 110.0f * dt;
            if (rk[i].y <= rk[i].ty) { rk[i].on = false; burst(rk[i].x, rk[i].y, (k85_headless_active() ? 12 : 26) + (int)(rnd() * 8.0f), rk[i].col); }
        }

        cv.fillScreen((uint32_t)0x050A1A);
        ground();
        for (int i = 0; i < 3; i++) {
            if (!rk[i].on) continue;
            cv.fillRect((int)rk[i].x, (int)rk[i].y, 2, 3, (uint32_t)0xFFFFFF);
            cv.drawFastVLine((int)rk[i].x, (int)rk[i].y + 3, 6, (uint32_t)0x907030);
        }
        for (int i = 0; i < NP; i++) {
            k85_ny_part_t &q = ps[i];
            if (q.life <= 0.0f) continue;
            q.life -= dt;
            q.vy += 45.0f * dt;
            q.vx *= (1.0f - 0.5f * dt);
            q.x += q.vx * dt;
            q.y += q.vy * dt;
            if (q.life <= 0.0f) continue;
            const int pct = (int)(100.0f * q.life / q.max);
            const int sz = (q.life > q.max * 0.5f) ? 2 : 1;
            cv.fillRect((int)q.x, (int)q.y, sz, sz, k85_ny_shade(q.col, pct));
        }
        if (song && k85_ny_song_on) k85_ny_dancer(cv, fin ? W / 2 : 26, H - 5, t);
        if (!fin) title(t);

        cv.setClipRect(0, ctop, W, cbot - ctop);
        if (!fin && t >= credit_start) {
            const int off = (int)((t - credit_start) * CS);
            for (int i = 0; i < nl; i++) {
                const int y = cbot - off + i * LH;
                if (!L[i][0] || y < ctop - 16 || y > cbot) continue;
                const int sz = (i == 3) ? 2 : 1;
                uint32_t col = (uint32_t)0xFFFFFF;
                if (i == 0) col = (uint32_t)0x9CCBFF;
                else if (i == 3 || i == 16) col = (uint32_t)0xFFD54F;
                else if (i == 5) col = (uint32_t)0xFF6B6B;
                else if (i == 8) col = (uint32_t)0x7BD88F;
                if (L[i][0] == '@') col = (uint32_t)0x4FC3F7;
                tx((W - k85_u8len(L[i]) * 6 * sz) / 2, y, L[i], col, sz);
            }
        }
        cv.clearClipRect();
        if (now < vol_show) {
            char vs[16];
            snprintf(vs, sizeof(vs), "VOL %d%%", vol);
            tx(W - (int)strlen(vs) * 6 - 4, 2, vs, (uint32_t)0xFFFFFF, 1);
        }
        if (fin) {   // K85NYFIN: only the wish is left
            char last_s[40];
            snprintf(last_s, sizeof(last_s), ru ? "Удачи в %d!" : "Good luck in %d!", yr);
            int sz = 3;
            while (sz > 1 && k85_u8len(last_s) * 6 * sz > W) sz--;
            tx((W - k85_u8len(last_s) * 6 * sz) / 2, H / 2 - 4 * sz, last_s, (uint32_t)0xFFD54F, sz);
        }
        cv.pushSprite(&M5.Display, 0, 0);
        vTaskDelay(pdMS_TO_TICKS(k85_headless_active() ? 70 : 20));   // K85NY9: lighter on the web
    }

    k85_speaker_stop();
    k85_ny_song_stop(song);
    if (!aborted) {   // finale: the capybara in the festive hat
        cv.fillScreen((uint32_t)0x050A1A);
        ground();
        title(1.0f);
        cv.pushSprite(&M5.Display, 0, 0);
        const int ox = W / 2 - 27, oy = ctop + 2;
        for (int k = 0; k < 14; k++) {
            M5.Display.fillRect(ox - 2, oy - 3, 62, 48, (uint32_t)0x050A1A);
            k85_draw_capybara(ox, oy, (k % 7) == 6);
            k85_input_update();
            if (k85_ab_held(500)) { k85_wait_ab_release(); break; }
            vTaskDelay(pdMS_TO_TICKS(300));
        }
    }
    heap_caps_free(ps);
    heap_caps_free(L);
    cv.deleteSprite();
    k85_speaker_stop();
    k85_apply_sound_volume();
    k85_wake_screen();
}

static inline void k85_ny_menu(void) {
    while (true) {
        char l0[32];
        snprintf(l0, sizeof(l0), "Mode: %s", g_config.ny_mode == 1 ? "ON" : (g_config.ny_mode == 2 ? "OFF" : "Auto"));
        struct stat nst; const bool dev = (stat("/littlefs/ny_test", &nst) == 0);   // K85NYPLAY: stat, access() did not work
        const char *items[3] = { l0, dev ? "Play now" : "Back", "Back" };
        const int cnt = dev ? 3 : 2;
        int i = k85_run_list_menu("NEW YEAR", items, cnt, nullptr);
        if (i < 0 || i == cnt - 1) return;
        if (i == 0) { g_config.ny_mode = (g_config.ny_mode + 1) % 3; k85_config_save(); }
        else { if (k85_ny_song_missing() && k85_wifi_is_connected()) { k85_show_message("Downloading song..."); k85_ny_song_fetch(); } k85_ny_show(); }
    }
}