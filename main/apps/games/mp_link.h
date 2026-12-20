#pragma once
// K85MP2: shared two-stick link layer for the games: ESP-NOW broadcast, every packet sealed with the group password (AES-128-GCM, like the chat
// and the remote), a lobby (host announces, guest joins) and a result panel. A game picks its own packet letter in ml_up().
// Both sticks must sit on one radio channel (Settings -> Remote -> Channel; in web mode the channel of the access point is used).
#include "game_kit.h"
#include "config.h"
#include "svc_cfg.h"
#include "headless.h"
#include "common.h"
#include "remote.h"
#include "esp_now.h"
#include "esp_wifi.h"
#include "esp_random.h"
#include "mbedtls/gcm.h"
#include "freertos/queue.h"
#include <cstdlib>

void k85_remote_pause(void);
void k85_remote_resume(void);

#define ML_PKT  24
#define ML_WIRE (2 + 12 + ML_PKT + 16)

enum { ML_HELLO = 1, ML_JOIN = 2, ML_START = 3, ML_STATE = 4, ML_BYE = 5 };

struct __attribute__((packed)) MlPkt {
    uint8_t m0, m1, type, flags;     // 'K', game letter, type, game flags
    uint16_t sid, seq;               // session id (chosen by the host), packet counter
    int16_t a[8];                    // payload of the game
};
static_assert(sizeof(MlPkt) == ML_PKT, "MlPkt must be 24 bytes");

struct MlItem { uint8_t data[ML_WIRE]; };

static const uint8_t ML_BC[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
static QueueHandle_t s_mlq = nullptr;
static uint8_t s_mlkey[16];
static uint16_t s_mlsid = 0, s_mltx = 0;
static bool s_mlnet = false, s_mlch = false;
static uint8_t s_mloch = 1, s_mlgame = 'F';

static inline int ml_hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static inline bool ml_load_key(void) {
    char kh[40];
    if (!k85_svc_get_str("msg_key", kh, sizeof(kh)) || strlen(kh) != 32) return false;
    uint8_t k[16];
    for (int i = 0; i < 16; i++) {
        const int hi = ml_hex(kh[2 * i]), lo = ml_hex(kh[2 * i + 1]);
        if (hi < 0 || lo < 0) return false;
        k[i] = (uint8_t)(hi * 16 + lo);
    }
    memcpy(s_mlkey, k, sizeof(s_mlkey));
    return true;
}

static inline void ml_apply_channel(void) {
    s_mlch = false;
    if (k85_headless_active()) return;           // the web page lives on the access point: keep its channel (both sticks must use the same one)
    int ch = 1;
    char v[8];
    if (k85_svc_get_str("rc_ch", v, sizeof(v))) { const int x = atoi(v); if (x >= 1 && x <= 13) ch = x; }
    uint8_t cur = 0;
    wifi_second_chan_t sc;
    if (esp_wifi_get_channel(&cur, &sc) != ESP_OK) return;
    s_mloch = cur;
    if ((int)cur == ch) return;
    esp_wifi_disconnect();                       // leave the router: both sticks must sit on one channel
    esp_wifi_set_channel((uint8_t)ch, WIFI_SECOND_CHAN_NONE);
    s_mlch = true;
}

static inline void ml_on_recv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
    if (!s_mlq || !info || len != ML_WIRE || data[0] != 'K' || data[1] != 'G') return;
    MlItem it;
    memcpy(it.data, data, (size_t)len);
    xQueueSend(s_mlq, &it, 0);
}

static inline bool ml_up(uint8_t game) {
    if (g_config.wifi_disabled || !ml_load_key()) return false;
    s_mlgame = game;
    s_mlq = xQueueCreate(8, sizeof(MlItem));
    if (!s_mlq) return false;
    k85_remote_pause();                          // the remote target and the games share the one ESP-NOW instance
    ml_apply_channel();
    if (esp_now_init() != ESP_OK) {
        vQueueDelete(s_mlq);
        s_mlq = nullptr;
        k85_remote_resume();
        return false;
    }
    esp_now_register_recv_cb(ml_on_recv);
    esp_now_peer_info_t p = {};
    memcpy(p.peer_addr, ML_BC, 6);
    p.channel = 0;
    p.ifidx = WIFI_IF_STA;
    p.encrypt = false;
    esp_now_add_peer(&p);
    s_mlnet = true;
    return true;
}

static inline void ml_down(void) {
    if (!s_mlnet) return;
    esp_now_unregister_recv_cb();
    esp_now_deinit();
    s_mlnet = false;
    if (s_mlq) { vQueueDelete(s_mlq); s_mlq = nullptr; }
    if (s_mlch) {
        esp_wifi_set_channel(s_mloch, WIFI_SECOND_CHAN_NONE);
        if (g_config.wifi_saved && !g_config.wifi_disabled) esp_wifi_connect();
        s_mlch = false;
    }
    k85_remote_resume();
}

static inline bool ml_send(MlPkt p) {
    p.m0 = 'K';
    p.m1 = s_mlgame;
    p.sid = s_mlsid;
    p.seq = ++s_mltx;
    uint8_t wire[ML_WIRE];
    wire[0] = 'K';
    wire[1] = 'G';
    esp_fill_random(wire + 2, 12);
    mbedtls_gcm_context g;
    mbedtls_gcm_init(&g);
    const bool ok = mbedtls_gcm_setkey(&g, MBEDTLS_CIPHER_ID_AES, s_mlkey, 128) == 0 &&
                    mbedtls_gcm_crypt_and_tag(&g, MBEDTLS_GCM_ENCRYPT, ML_PKT, wire + 2, 12, wire, 2, (const uint8_t *)&p, wire + 14, 16, wire + 14 + ML_PKT) == 0;
    mbedtls_gcm_free(&g);
    return ok && esp_now_send(ML_BC, wire, ML_WIRE) == ESP_OK;
}

// next valid packet of this game (false = none)
static inline bool ml_get(MlPkt *out) {
    MlItem it;
    while (s_mlq && xQueueReceive(s_mlq, &it, 0) == pdTRUE) {
        uint8_t pl[ML_PKT];
        mbedtls_gcm_context g;
        mbedtls_gcm_init(&g);
        const bool ok = mbedtls_gcm_setkey(&g, MBEDTLS_CIPHER_ID_AES, s_mlkey, 128) == 0 &&
                        mbedtls_gcm_auth_decrypt(&g, ML_PKT, it.data + 2, 12, it.data, 2, it.data + 14 + ML_PKT, 16, it.data + 14, pl) == 0;
        mbedtls_gcm_free(&g);
        if (!ok) continue;
        memcpy(out, pl, ML_PKT);
        if (out->m0 != 'K' || out->m1 != s_mlgame) continue;
        return true;
    }
    return false;
}

static inline void ml_note(const char *m) {
    k85_show_message(m);
    vTaskDelay(pdMS_TO_TICKS(1800));
}

static inline void ml_bye(void) {
    MlPkt b;
    memset(&b, 0, sizeof(b));
    b.type = ML_BYE;
    ml_send(b);
    vTaskDelay(pdMS_TO_TICKS(15));
    ml_send(b);
}

static inline void ml_status(gk::Canvas &c, const char *l1, const char *l2) {
    M5Canvas &cv = c.cv;
    for (int i = 0; i < 6; i++) cv.fillRect(0, c.H * i / 6, c.W, c.H / 6 + 1, gk::mix(0x0B3A4A, 0x06202C, i, 5));
    gk::text(cv, c.W / 2 - gk::text_w(l1, 2) / 2, 30, l1, 0xFFFFFF, 2);
    gk::text(cv, c.W / 2 - gk::text_w(l2) / 2, 62, l2, 0x9CCBFF);
    gk::text(cv, c.W / 2 - gk::text_w("A+B = cancel") / 2, c.H - 14, "A+B = cancel", 0x8FD3E8);
    c.push();
}

static inline void ml_chan_line(char *out, size_t cap) {
    uint8_t ch = 0;
    wifi_second_chan_t sc;
    if (esp_wifi_get_channel(&ch, &sc) != ESP_OK) ch = 0;
    snprintf(out, cap, "channel %d (same on both sticks)", (int)ch);
}

// host: wait for a guest. lobby = true also announces the game. 1 = a guest is ready, 0 = cancelled, 2 = the guest left
static inline int ml_host_wait(gk::Canvas &c, bool lobby) {
    int64_t last_tx = 0, last_draw = 0;
    while (true) {
        k85_input_update();
        if (k85_ab_held(500)) { k85_wait_ab_release(); return 0; }
        const int64_t now = esp_timer_get_time();
        MlPkt w;
        while (ml_get(&w)) {
            if (w.sid != s_mlsid) continue;
            if (w.type == ML_JOIN) return 1;
            if (w.type == ML_BYE && !lobby) return 2;
        }
        if (lobby && now - last_tx > 250000) {
            MlPkt h;
            memset(&h, 0, sizeof(h));
            h.type = ML_HELLO;
            ml_send(h);
            last_tx = now;
        }
        if (now - last_draw > 400000) {
            char l2[48];
            ml_chan_line(l2, sizeof(l2));
            ml_status(c, lobby ? "Waiting..." : "Rematch?", lobby ? l2 : "waiting for the other stick");
            last_draw = now;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

// guest: look for a host (rematch = the host is known) and wait for its START (the seed of the game is in *seed).
// 1 = the game starts, 0 = cancelled, 2 = the host left
static inline int ml_guest_join(gk::Canvas &c, bool rematch, uint32_t *seed) {
    bool joined = rematch;
    int64_t last_tx = 0, last_draw = 0, join_since = esp_timer_get_time();
    while (true) {
        k85_input_update();
        if (k85_ab_held(500)) { k85_wait_ab_release(); return 0; }
        const int64_t now = esp_timer_get_time();
        MlPkt w;
        while (ml_get(&w)) {
            if (!joined) {
                if (w.type == ML_HELLO) { s_mlsid = w.sid; joined = true; join_since = now; }
                continue;
            }
            if (w.sid != s_mlsid) continue;
            if (w.type == ML_BYE) return 2;
            if (w.type == ML_START) {
                *seed = (uint32_t)(uint16_t)w.a[0] | ((uint32_t)(uint16_t)w.a[1] << 16);
                return 1;
            }
        }
        if (joined && now - last_tx > 200000) {
            MlPkt j;
            memset(&j, 0, sizeof(j));
            j.type = ML_JOIN;
            ml_send(j);
            last_tx = now;
        }
        if (joined && !rematch && now - join_since > 3000000) joined = false;   // that host did not start a game: look again
        if (now - last_draw > 400000) {
            char l2[48];
            ml_chan_line(l2, sizeof(l2));
            ml_status(c, joined ? "Joining..." : "Looking...", rematch ? "waiting for the host" : l2);
            last_draw = now;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

// result panel over the last frame: true = B (host: rematch, guest: ready), false = A or A+B (exit)
static inline bool ml_panel(gk::Canvas &c, const char *title, uint32_t col, int mine, int theirs, bool host) {
    M5Canvas &cv = c.cv;
    const int W = c.W, H = c.H;
    int pw = W - 8;
    if (pw > 160) pw = 160;
    const int ph = 72, x0 = (W - pw) / 2, y0 = (H - ph) / 2;
    cv.fillRoundRect(x0, y0, pw, ph, 6, 0x101828);
    cv.drawRoundRect(x0, y0, pw, ph, 6, 0x66CCFF);
    gk::text(cv, W / 2 - gk::text_w(title, 2) / 2, y0 + 6, title, col, 2);
    char b[24];
    snprintf(b, sizeof(b), "%d - %d", mine, theirs);
    gk::text(cv, W / 2 - gk::text_w(b, 2) / 2, y0 + 28, b, 0xFFFFFF, 2);
    const char *hint = host ? "B rematch   A exit" : "B ready   A exit";
    gk::text(cv, W / 2 - gk::text_w(hint) / 2, y0 + 54, hint, 0x9CCBFF);
    c.push();
    while (true) {
        k85_input_update();
        if (k85_ab_held(500)) { k85_wait_ab_release(); return false; }
        if (k85_btn_b_pressed()) { k85_wake_screen(); return true; }
        if (k85_btn_a_pressed()) { k85_wake_screen(); return false; }
        vTaskDelay(pdMS_TO_TICKS(30));
    }
}
