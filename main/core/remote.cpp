// K85RC1: ESP-NOW remote control. A "target" stick takes the A / B buttons from a "controller" stick.
// Packets are sealed with the Messenger group key (AES-128-GCM, the same wire format as the chat: 'K' '9' | nonce 12 | data | tag 16).
// The target presses its own button pins like a finger does (the trick the web page uses) and lets go when the radio goes silent.
#include "remote.h"
#include "config.h"
#include "svc_cfg.h"
#include "common.h"
#include "input.h"
#include "power.h"
#include "list_menu.h"
#include "theme.h"
#include "headless.h"
#include <cstdlib>

#include "M5Unified.h"
#include "esp_now.h"
#include "esp_wifi.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_attr.h"
#include "driver/gpio.h"
#include "mbedtls/gcm.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"

#include <cstdio>
#include <cstring>

#define RC_GPIO_A 11   // StickS3 buttons, active low (the same pins as headless.cpp)
#define RC_GPIO_B 12
#define RC_T_BTN  20

struct RcItem { uint8_t mac[6]; uint8_t len; uint8_t data[64]; };
static QueueHandle_t s_q = nullptr;
static const uint8_t RC_BCAST[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
static bool s_net_up = false, s_target_on = false, s_paused = false, s_have_key = false;
static uint8_t s_key[16];
static EXT_RAM_BSS_ATTR uint8_t s_nonces[64][12];
static int s_np = 0;
static int s_state = 0;
static uint8_t s_src[6];
static uint32_t s_ctr = 0;
static int64_t s_last_rx = 0, s_check = 0;
static uint32_t s_tx_ctr = 0;
static uint32_t s_rx_ok = 0, s_rx_bad = 0, s_rx_seen = 0;   // K85RC2: counters shown in Settings -> Remote
static esp_timer_handle_t s_guard = nullptr;

bool k85_remote_target_on(void) { return s_target_on; }

static int rc_hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool load_key(void) {
    char kh[40];
    s_have_key = false;
    if (!k85_svc_get_str("msg_key", kh, sizeof(kh)) || strlen(kh) != 32) return false;
    uint8_t k[16];
    for (int i = 0; i < 16; i++) {
        const int hi = rc_hex(kh[2 * i]), lo = rc_hex(kh[2 * i + 1]);
        if (hi < 0 || lo < 0) return false;
        k[i] = (uint8_t)(hi * 16 + lo);
    }
    memcpy(s_key, k, sizeof(s_key));
    s_have_key = true;
    return true;
}

static void note(const char *m) {
    k85_show_message(m);
    vTaskDelay(pdMS_TO_TICKS(1800));
}

// ---------------- the button pins (target side) ----------------
static void pin_set(int idx, bool on) {
    const int g = idx ? RC_GPIO_B : RC_GPIO_A;
    if (on) {
        gpio_set_direction((gpio_num_t)g, GPIO_MODE_INPUT_OUTPUT_OD);
        gpio_set_level((gpio_num_t)g, 0);
    } else {
        gpio_set_level((gpio_num_t)g, 1);
        gpio_set_direction((gpio_num_t)g, GPIO_MODE_INPUT);
        gpio_set_pull_mode((gpio_num_t)g, GPIO_PULLUP_ONLY);
    }
}

static void apply_state(int st) {
    for (int i = 0; i < 2; i++) {
        const bool want = (st >> i) & 1, have = (s_state >> i) & 1;
        if (want != have) pin_set(i, want);
    }
    s_state = st;
}

// ---------------- radio ----------------
static void on_recv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
    s_rx_seen++;
    if (!s_q || !info || len < 40 || len > 64 || data[0] != 'K' || data[1] != '9') return;
    RcItem it;
    memcpy(it.mac, info->src_addr, 6);
    it.len = (uint8_t)len;
    memcpy(it.data, data, (size_t)len);
    xQueueSend(s_q, &it, 0);
}

static void guard_cb(void *) {   // K85RC2: the buttons never stay pressed when the radio goes silent, whatever the UI is doing
    if (s_state && esp_timer_get_time() - s_last_rx > 600000) apply_state(0);
}

static int rc_channel(void) {
    char v[8];
    int c = 1;
    if (k85_svc_get_str("rc_ch", v, sizeof(v))) { const int x = atoi(v); if (x >= 1 && x <= 13) c = x; }
    return c;
}

// both sticks must sit on one radio channel (the same idea as in Messenger); nothing happens when the channel is already right
static void apply_channel(void) {
    const int ch = rc_channel();
    uint8_t cur = 0;
    wifi_second_chan_t sc;
    if (esp_wifi_get_channel(&cur, &sc) != ESP_OK) return;
    if ((int)cur == ch) return;
    esp_wifi_disconnect();
    if (k85_headless_active()) {
        wifi_config_t c = {};
        if (esp_wifi_get_config(WIFI_IF_AP, &c) == ESP_OK) { c.ap.channel = (uint8_t)ch; esp_wifi_set_config(WIFI_IF_AP, &c); }
    }
    esp_wifi_set_channel((uint8_t)ch, WIFI_SECOND_CHAN_NONE);
}

static bool net_up(void) {
    if (s_net_up) return true;
    if (g_config.wifi_disabled) return false;
    if (!s_q) s_q = xQueueCreate(6, sizeof(RcItem));
    if (!s_q) return false;
    apply_channel();
    if (esp_now_init() != ESP_OK) return false;
    esp_now_register_recv_cb(on_recv);
    esp_now_peer_info_t p = {};
    memcpy(p.peer_addr, RC_BCAST, 6);
    p.channel = 0;
    p.ifidx = WIFI_IF_STA;
    p.encrypt = false;
    esp_now_add_peer(&p);
    s_net_up = true;
    if (!s_guard) { esp_timer_create_args_t ga = {}; ga.callback = guard_cb; ga.name = "rc_guard"; if (esp_timer_create(&ga, &s_guard) == ESP_OK) esp_timer_start_periodic(s_guard, 150000); }
    return true;
}

static void net_down(void) {
    if (!s_net_up) return;
    esp_now_unregister_recv_cb();
    esp_now_deinit();
    s_net_up = false;
    if (s_q) xQueueReset(s_q);
}

// ---------------- target: decrypt and apply ----------------
static bool unwrap(const RcItem &it, uint8_t *plain, int *pn) {
    if (!s_have_key) return false;
    const int n = (int)it.len - 14 - 16;
    if (n < 13 || n > 40) return false;
    const uint8_t *nonce = it.data + 2;
    for (int i = 0; i < 64; i++) if (!memcmp(s_nonces[i], nonce, 12)) return false;
    mbedtls_gcm_context g;
    mbedtls_gcm_init(&g);
    const bool ok = mbedtls_gcm_setkey(&g, MBEDTLS_CIPHER_ID_AES, s_key, 128) == 0 &&
                    mbedtls_gcm_auth_decrypt(&g, (size_t)n, nonce, 12, it.data, 2, it.data + 14 + n, 16, it.data + 14, plain) == 0;
    mbedtls_gcm_free(&g);
    if (!ok) return false;
    memcpy(s_nonces[s_np], nonce, 12);
    s_np = (s_np + 1) % 64;
    *pn = n;
    return true;
}

static void handle(const RcItem &it) {
    uint8_t pl[48];
    int n = 0;
    if (!unwrap(it, pl, &n)) { s_rx_bad++; return; }
    if (pl[0] != 'K' || pl[1] != '8' || pl[2] != RC_T_BTN) return;
    uint16_t plen = 0;
    memcpy(&plen, pl + 6, 2);
    if (plen != 5 || n < 13) return;
    const int st = pl[8] & 3;
    uint32_t ctr = 0;
    memcpy(&ctr, pl + 9, 4);
    const int64_t now = esp_timer_get_time();
    if (!memcmp(it.mac, s_src, 6) && now - s_last_rx < 5000000 && ctr <= s_ctr) return;   // old or repeated packet
    memcpy(s_src, it.mac, 6);
    s_ctr = ctr;
    s_last_rx = now;
    { const int prev_st = s_state; apply_state(st); s_rx_ok++; if (st != prev_st) ESP_LOGW("k85_rc", "buttons %d from %02x%02x", st, it.mac[4], it.mac[5]); }
}

void k85_remote_poll(void) {
    if (!s_target_on || s_paused) return;
    const int64_t now = esp_timer_get_time();
    if (now - s_check > 3000000) {
        s_check = now;
        wifi_mode_t m;
        if (esp_wifi_get_mode(&m) == ESP_OK) {
            if (!s_net_up || !esp_now_is_peer_exist(RC_BCAST)) { net_down(); net_up(); } else apply_channel();
        }
    }
    if (!s_net_up) return;
    RcItem it;
    while (xQueueReceive(s_q, &it, 0) == pdTRUE) handle(it);
    if (s_state && now - s_last_rx > 500000) apply_state(0);   // the controller went silent: let the buttons go
}

void k85_remote_start(void) {
    s_target_on = k85_svc_get_bool("rc_target", false) && load_key();
    if (s_target_on) net_up();
}

void k85_remote_pause(void) {
    s_paused = true;
    apply_state(0);
    net_down();
}

void k85_remote_resume(void) {
    s_paused = false;
    load_key();
    if (s_target_on) net_up();
}

// ---------------- controller ----------------
static bool send_state(uint8_t st) {
    uint8_t plain[16];
    plain[0] = 'K'; plain[1] = '8'; plain[2] = RC_T_BTN; plain[3] = 0;
    const uint16_t seq = (uint16_t)s_tx_ctr, plen = 5;
    memcpy(plain + 4, &seq, 2);
    memcpy(plain + 6, &plen, 2);
    plain[8] = st;
    s_tx_ctr++;
    memcpy(plain + 9, &s_tx_ctr, 4);
    const size_t n = 13;
    uint8_t wire[48];
    wire[0] = 'K'; wire[1] = '9';
    esp_fill_random(wire + 2, 12);
    mbedtls_gcm_context g;
    mbedtls_gcm_init(&g);
    const bool ok = mbedtls_gcm_setkey(&g, MBEDTLS_CIPHER_ID_AES, s_key, 128) == 0 &&
                    mbedtls_gcm_crypt_and_tag(&g, MBEDTLS_GCM_ENCRYPT, n, wire + 2, 12, wire, 2, plain, wire + 14, 16, wire + 14 + n) == 0;
    mbedtls_gcm_free(&g);
    return ok && esp_now_send(RC_BCAST, wire, 14 + n + 16) == ESP_OK;
}

static void draw_controller(int st, int ch, bool ok) {
    auto &d = M5.Display;
    const uint32_t bg = k85_get_bg(), fg = k85_get_fg(), ac = k85_get_accent();
    const int W = d.width(), H = d.height();
    d.fillScreen(bg);
    d.setTextSize(1);
    d.setTextColor(ac, bg);
    d.setCursor(4, 4);
    d.printf("REMOTE CONTROL   ch%d", ch);
    const int bw = (W - 30) / 2, bh = H / 3, by = H / 2 - bh / 2 - 4;
    d.fillRoundRect(10, by, bw, bh, 8, (st & 1) ? ac : (uint32_t)0x2A3040);
    d.fillRoundRect(20 + bw, by, bw, bh, 8, (st & 2) ? ac : (uint32_t)0x2A3040);
    d.setTextSize(3);
    d.setTextColor((st & 1) ? (uint32_t)0x000000 : fg);
    d.setCursor(10 + bw / 2 - 9, by + bh / 2 - 12);
    d.print("A");
    d.setTextColor((st & 2) ? (uint32_t)0x000000 : fg);
    d.setCursor(20 + bw + bw / 2 - 9, by + bh / 2 - 12);
    d.print("B");
    d.setTextSize(1);
    d.setTextColor(ok ? (uint32_t)0x7BD88F : (uint32_t)0xFF6B6B, bg);
    d.setCursor(4, H - 22);
    d.print(ok ? "sending" : "send error");
    d.setTextColor((uint32_t)0x888888, bg);
    d.setCursor(4, H - 11);
    d.print("A+B tap = Back there, hold 1.5 s = leave");
}

static void run_controller(void) {
    if (!load_key()) { note("Set the group\npassword first"); return; }
    k85_remote_pause();
    if (!net_up()) { note("Radio is not ready\n(WiFi is off?)"); k85_remote_resume(); return; }
    s_tx_ctr = (uint32_t)(esp_timer_get_time() / 1000);
    int sent = -1, drawn = -1;
    int64_t last_tx = 0, last_draw = 0, both_since = 0;
    bool ok = true;
    k85_wait_ab_release();
    while (true) {
        k85_input_update();
        const bool a = k85_btn_a_is_down(), b = k85_btn_b_is_down();
        const int st = (a ? 1 : 0) | (b ? 2 : 0);
        const int64_t now = esp_timer_get_time();
        if (a || b) k85_wake_screen();
        if (st == 3) {
            if (!both_since) both_since = now;
            else if (now - both_since > 1500000) break;
        } else {
            both_since = 0;
        }
        if (st != sent || now - last_tx > 120000) { ok = send_state((uint8_t)st); sent = st; last_tx = now; }
        if (st != drawn || now - last_draw > 1000000) {
            uint8_t ch = 0;
            wifi_second_chan_t sc;
            esp_wifi_get_channel(&ch, &sc);
            draw_controller(st, (int)ch, ok);
            drawn = st;
            last_draw = now;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    for (int i = 0; i < 3; i++) { send_state(0); vTaskDelay(pdMS_TO_TICKS(30)); }
    net_down();
    k85_wait_ab_release();
    k85_remote_resume();
}

// ---------------- Settings -> Remote ----------------
static void __attribute__((unused)) k85_remote_menu_old(void) {
    while (true) {
        uint8_t ch = 0;
        wifi_second_chan_t sc;
        if (esp_wifi_get_channel(&ch, &sc) != ESP_OK) ch = 0;
        char l0[40], l3[40];
        snprintf(l0, sizeof(l0), "Target: %s", s_target_on ? "ON" : "OFF");
        snprintf(l3, sizeof(l3), "Radio channel: %d", (int)ch);
        const char *items[] = { l0, "Control another stick", "Group password", l3, "Back" };
        const int i = k85_run_list_menu("REMOTE", items, 5, nullptr);
        if (i < 0 || i == 4) return;
        if (i == 0) {
            if (s_target_on) {
                s_target_on = false;
                net_down();
                apply_state(0);
                k85_svc_set_bool("rc_target", false);
            } else {
                if (!load_key()) {
                    note("Set the group\npassword first");
                    if (!k85_msg_set_password() || !load_key()) continue;
                }
                s_target_on = true;
                k85_svc_set_bool("rc_target", true);
                if (!net_up()) note("Radio is not ready\n(it retries by itself)");
                else note("Target ON: this stick\nobeys the controller\nwith the same password");
            }
        } else if (i == 1) {
            run_controller();
        } else if (i == 2) {
            if (k85_msg_set_password()) load_key();
        } else if (i == 3) {
            note("Both sticks must sit\non one channel: web mode\n= AP channel, or one router");
        }
    }
}

// K85RC2: Settings -> Remote with a channel and receive counters
void k85_remote_menu(void) {
    while (true) {
        uint8_t ch = 0;
        wifi_second_chan_t sc;
        if (esp_wifi_get_channel(&ch, &sc) != ESP_OK) ch = 0;
        char l0[40], l3[48], l4[56];
        snprintf(l0, sizeof(l0), "Target: %s", s_target_on ? "ON" : "OFF");
        snprintf(l3, sizeof(l3), "Channel: %d (now %d)", rc_channel(), (int)ch);
        snprintf(l4, sizeof(l4), "Rx ok %u bad %u all %u", (unsigned)s_rx_ok, (unsigned)s_rx_bad, (unsigned)s_rx_seen);
        const char *items[] = { l0, "Control another stick", "Group password", l3, l4, "Back" };
        const int i = k85_run_list_menu("REMOTE", items, 6, nullptr);
        if (i < 0 || i == 5) return;
        if (i == 0) {
            if (s_target_on) {
                s_target_on = false;
                net_down();
                apply_state(0);
                k85_svc_set_bool("rc_target", false);
            } else {
                if (!load_key()) {
                    note("Set the group\npassword first");
                    if (!k85_msg_set_password() || !load_key()) continue;
                }
                s_target_on = true;
                k85_svc_set_bool("rc_target", true);
                s_rx_ok = 0; s_rx_bad = 0; s_rx_seen = 0;
                if (!net_up()) note("Radio is not ready\n(it retries by itself)");
                else note("Target ON: this stick\nobeys the controller\nwith the same password");
            }
        } else if (i == 1) {
            run_controller();
        } else if (i == 2) {
            if (k85_msg_set_password()) load_key();
        } else if (i == 3) {
            const int nc = rc_channel() % 13 + 1;
            char cs[8];
            snprintf(cs, sizeof(cs), "%d", nc);
            k85_svc_set_str("rc_ch", cs);
            if (s_target_on) apply_channel();
        } else if (i == 4) {
            s_rx_ok = 0; s_rx_bad = 0; s_rx_seen = 0;
        }
    }
}
