// K85GAMES1: Pong with real physics: paddles have inertia, the bounce angle depends on where the ball hits the paddle,
// the ball speeds up, the AI predicts the ball with a reaction delay and an aiming error. Hold A = up, hold B = down.
#include "pong.h"
#include "game_kit.h"
#include "config.h"
#include "theme.h"

#include <cstdio>
#include <cstring>
#include <cmath>

#include "list_menu.h"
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

#define PONG_WIN 5

static bool pong_match(gk::Canvas &c) {
    M5Canvas &cv = c.cv;
    const int W = c.W, H = c.H;
    const float pw = 5.0f, ph = 26.0f;
    const float px = 8.0f, ax = (float)W - 8.0f - pw;
    float py = ((float)H - ph) * 0.5f, pv = 0.0f;
    float ay = py, av = 0.0f;
    float bx = W * 0.5f, by = H * 0.5f, bvx = 0.0f, bvy = 0.0f, speed = 125.0f;
    int ps = 0, as = 0;
    float serve_t = 0.0f, think = 0.0f, ai_y = (float)H * 0.5f, glow_l = 0.0f, glow_r = 0.0f, hint_t = 3.0f, tacc = 0.0f;
    float tx[8], ty[8];
    for (int i = 0; i < 8; i++) { tx[i] = bx; ty[i] = by; }
    int tn = 0;
    gk::Parts<40> parts;
    gk::Clock clk;

    auto serve = [&](int dir) {
        bx = W * 0.5f;
        by = H * 0.5f + (gk::frand() - 0.5f) * 30.0f;
        speed = 125.0f;
        const float a = (gk::frand() - 0.5f) * 0.7f;
        bvx = (float)dir * speed * cosf(a);
        bvy = speed * sinf(a);
        serve_t = 0.9f;
    };
    // keep the speed constant after a hit and never let the ball go almost vertical
    auto norm = [&](float dirx) {
        const float m = sqrtf(bvx * bvx + bvy * bvy);
        if (m < 1.0f) { bvx = dirx * speed; bvy = 0.0f; return; }
        bvx *= speed / m;
        bvy *= speed / m;
        const float minx = speed * 0.35f;
        if (fabsf(bvx) < minx) {
            bvx = dirx * minx;
            const float r2 = speed * speed - minx * minx;
            bvy = (bvy < 0.0f ? -1.0f : 1.0f) * sqrtf(r2 > 0.0f ? r2 : 0.0f);
        }
    };
    serve(gk::irand(0, 1) ? 1 : -1);

    while (true) {
        k85_input_update();
        const float dt = clk.tick();
        if (k85_ab_held(500)) { k85_wait_ab_release(); return false; }
        tacc += dt;
        hint_t -= dt;
        if (glow_l > 0.0f) glow_l -= dt * 3.0f;
        if (glow_r > 0.0f) glow_r -= dt * 3.0f;

        const bool up = k85_btn_a_is_down(), dn = k85_btn_b_is_down();
        const float target = (up == dn) ? 0.0f : (up ? -150.0f : 150.0f);
        pv += (target - pv) * gk::clampf(14.0f * dt, 0.0f, 1.0f);
        py += pv * dt;
        if (py < 0.0f) { py = 0.0f; pv = 0.0f; }
        if (py > H - ph) { py = H - ph; pv = 0.0f; }

        think -= dt;
        if (think <= 0.0f) {
            think = 0.10f + 0.08f * gk::frand();
            if (bvx > 0.0f && serve_t <= 0.0f) {
                const float tt = (ax - bx) / bvx;
                const float yy = by + bvy * tt;
                float m = fmodf(yy, 2.0f * H);
                if (m < 0.0f) m += 2.0f * H;
                if (m > H) m = 2.0f * H - m;
                float amp = 16.0f - 3.0f * (float)ps;
                if (amp < 3.0f) amp = 3.0f;
                ai_y = m + (gk::frand() * 2.0f - 1.0f) * amp;
            } else {
                ai_y = H * 0.5f + sinf(tacc * 1.3f) * 12.0f;
            }
        }
        const float amax = 105.0f + 10.0f * (float)ps;
        const float want = gk::clampf((ai_y - ph * 0.5f - ay) * 8.0f, -amax, amax);
        av += (want - av) * gk::clampf(10.0f * dt, 0.0f, 1.0f);
        ay += av * dt;
        if (ay < 0.0f) { ay = 0.0f; av = 0.0f; }
        if (ay > H - ph) { ay = H - ph; av = 0.0f; }

        if (serve_t > 0.0f) {
            serve_t -= dt;
        } else {
            const int n = (int)(speed * dt / 2.5f) + 1;
            const float sdt = dt / (float)n;
            for (int s = 0; s < n; s++) {
                bx += bvx * sdt;
                by += bvy * sdt;
                if (by < 3.0f) { by = 3.0f; bvy = fabsf(bvy); k85_play_tone(330, 15); }
                if (by > H - 3.0f) { by = H - 3.0f; bvy = -fabsf(bvy); k85_play_tone(330, 15); }
                if (bvx < 0.0f && bx - 3.0f <= px + pw && bx + 3.0f >= px && by + 3.0f >= py && by - 3.0f <= py + ph) {
                    bx = px + pw + 3.0f;
                    const float rel = gk::clampf((by - (py + ph * 0.5f)) / (ph * 0.5f + 3.0f), -1.0f, 1.0f);
                    speed = gk::clampf(speed * 1.045f, 0.0f, 270.0f);
                    const float a = rel * 0.95f;
                    bvx = speed * cosf(a);
                    bvy = speed * sinf(a) + pv * 0.22f;
                    norm(1.0f);
                    glow_l = 1.0f;
                    k85_play_tone((uint32_t)(640 + gk::irand(-30, 30)), 35);
                    parts.burst(bx, by, 8, 0xFFFFFF, 70.0f, 0.35f);
                } else if (bvx > 0.0f && bx + 3.0f >= ax && bx - 3.0f <= ax + pw && by + 3.0f >= ay && by - 3.0f <= ay + ph) {
                    bx = ax - 3.0f;
                    const float rel = gk::clampf((by - (ay + ph * 0.5f)) / (ph * 0.5f + 3.0f), -1.0f, 1.0f);
                    speed = gk::clampf(speed * 1.045f, 0.0f, 270.0f);
                    const float a = rel * 0.95f;
                    bvx = -speed * cosf(a);
                    bvy = speed * sinf(a) + av * 0.22f;
                    norm(-1.0f);
                    glow_r = 1.0f;
                    k85_play_tone((uint32_t)(420 + gk::irand(-30, 30)), 35);
                    parts.burst(bx, by, 8, 0xFFCC80, 70.0f, 0.35f);
                }
            }
        }
        if (bx < -6.0f) {
            as++;
            k85_play_tone(200, 150);
            parts.burst(0.0f, by, 14, 0xFF5555, 90.0f, 0.6f);
            serve(-1);
        } else if (bx > (float)W + 6.0f) {
            ps++;
            k85_play_tone(900, 150);
            parts.burst((float)W, by, 14, 0x66FF88, 90.0f, 0.6f);
            serve(1);
        }
        tx[tn & 7] = bx;
        ty[tn & 7] = by;
        tn++;
        parts.update(dt, 0.0f);

        // ---- draw ----
        for (int i = 0; i < 6; i++) cv.fillRect(0, H * i / 6, W, H / 6 + 1, gk::mix(0x0B3A4A, 0x06202C, i, 5));
        cv.drawRect(0, 0, W, H, 0x2B6F88);
        for (int y = 4; y < H; y += 10) cv.fillRect(W / 2 - 1, y, 2, 5, 0x3E8AA3);
        cv.drawCircle(W / 2, H / 2, 16, 0x2F6F86);
        char sb[8];
        snprintf(sb, sizeof(sb), "%d", ps);
        gk::text(cv, W / 4 - 6, 6, sb, 0x8FD3E8, 2);
        snprintf(sb, sizeof(sb), "%d", as);
        gk::text(cv, 3 * W / 4 - 6, 6, sb, 0x8FD3E8, 2);
        for (int i = 1; i < 8; i++) {
            const int k = (tn - 1 - i) & 7;
            const int r = 3 - i / 3;
            cv.fillCircle((int)tx[k], (int)ty[k], r > 0 ? r : 1, gk::mix(0xFFFFFF, 0x0B3A4A, i, 8));
        }
        auto paddle = [&](float x, float y, float glow, uint32_t col) {
            if (glow > 0.0f) cv.fillRoundRect((int)x - 2, (int)y - 2, (int)pw + 4, (int)ph + 4, 3, gk::mix(0x0B3A4A, 0xFFFFFF, (int)(glow * 60.0f), 100));
            cv.fillRoundRect((int)x, (int)y, (int)pw, (int)ph, 2, col);
            cv.fillRect((int)x + 1, (int)y + 2, 1, (int)ph - 4, gk::shade(col, 150));
        };
        paddle(px, py, glow_l, 0x66CCFF);
        paddle(ax, ay, glow_r, 0xFF9E80);
        cv.fillCircle((int)bx, (int)by, 3, 0xFFFFFF);
        parts.draw(cv);
        if (hint_t > 0.0f) gk::text(cv, W / 2 - gk::text_w("hold A up   hold B down") / 2, H - 12, "hold A up   hold B down", 0x9CCBFF);
        c.push();

        if (ps >= PONG_WIN || as >= PONG_WIN) {
            const bool won = ps > as;
            const bool newrec = ps > k85_get_high_score("pong");
            k85_set_high_score_if_better("pong", ps);
            char ex[16];
            snprintf(ex, sizeof(ex), "%d - %d", ps, as);
            return gk::end_screen(c, won ? "YOU WIN" : "AI WINS", won ? 0x66FF88 : 0xFF5555, ps, k85_get_high_score("pong"), newrec, ex);
        }
        vTaskDelay(pdMS_TO_TICKS(8));
    }
}

static void pong_vs_ai(void) {
    gk::Canvas c;
    if (!gk::need(c)) return;
    while (pong_match(c)) {
    }
}
// ======== K85MP1: Pong for two sticks over ESP-NOW. The host plays on the left and runs the physics, the guest plays on the right.
// Packets are sealed with the group password (Settings -> Remote -> Group password), the same AES-128-GCM as the chat and the remote.
// Both sticks must sit on one radio channel (Settings -> Remote -> Channel; in web mode the channel of the access point is used).
#define MP_PKT  24
#define MP_WIRE (2 + 12 + MP_PKT + 16)

enum { MP_HELLO = 1, MP_JOIN = 2, MP_STATE = 3, MP_INPUT = 4, MP_BYE = 5 };

struct __attribute__((packed)) MpWire {
    uint8_t m0, m1, type, flags;     // 'K' 'P', type, flags: bit0 = the ball waits for the serve, bit1 = game over
    uint16_t sid, seq;               // session id (chosen by the host), packet counter
    int16_t bx, by, vx, vy;          // ball position x16, ball speed x8 (INPUT: vy = speed of the guest paddle x8)
    int16_t hy, gy;                  // paddles x16 (INPUT: gy = guest paddle)
    uint8_t ps, as, ev, evt;         // scores, event counter, last event
};
static_assert(sizeof(MpWire) == MP_PKT, "MpWire must be 24 bytes");

struct MpItem { uint8_t len; uint8_t data[MP_WIRE]; };

static const uint8_t MP_BC[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
static QueueHandle_t s_mpq = nullptr;
static uint8_t s_mpkey[16];
static uint16_t s_mpsid = 0, s_mptx = 0;
static bool s_mpnet = false, s_mpch = false;
static uint8_t s_mpoch = 1;

static int mp_hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool mp_load_key(void) {
    char kh[40];
    if (!k85_svc_get_str("msg_key", kh, sizeof(kh)) || strlen(kh) != 32) return false;
    uint8_t k[16];
    for (int i = 0; i < 16; i++) {
        const int hi = mp_hex(kh[2 * i]), lo = mp_hex(kh[2 * i + 1]);
        if (hi < 0 || lo < 0) return false;
        k[i] = (uint8_t)(hi * 16 + lo);
    }
    memcpy(s_mpkey, k, sizeof(s_mpkey));
    return true;
}

static void mp_apply_channel(void) {
    s_mpch = false;
    if (k85_headless_active()) return;           // the web page lives on the access point: keep its channel (both sticks must use the same one)
    int ch = 1;
    char v[8];
    if (k85_svc_get_str("rc_ch", v, sizeof(v))) { const int x = atoi(v); if (x >= 1 && x <= 13) ch = x; }
    uint8_t cur = 0;
    wifi_second_chan_t sc;
    if (esp_wifi_get_channel(&cur, &sc) != ESP_OK) return;
    s_mpoch = cur;
    if ((int)cur == ch) return;
    esp_wifi_disconnect();                       // leave the router: both sticks must sit on one channel
    esp_wifi_set_channel((uint8_t)ch, WIFI_SECOND_CHAN_NONE);
    s_mpch = true;
}

static void mp_on_recv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
    if (!s_mpq || !info || len != MP_WIRE || data[0] != 'K' || data[1] != 'G') return;
    MpItem it;
    it.len = (uint8_t)len;
    memcpy(it.data, data, (size_t)len);
    xQueueSend(s_mpq, &it, 0);
}

static bool mp_up(void) {
    if (g_config.wifi_disabled || !mp_load_key()) return false;
    s_mpq = xQueueCreate(8, sizeof(MpItem));
    if (!s_mpq) return false;
    k85_remote_pause();                          // the remote target and the games share the one ESP-NOW instance
    mp_apply_channel();
    if (esp_now_init() != ESP_OK) {
        vQueueDelete(s_mpq);
        s_mpq = nullptr;
        k85_remote_resume();
        return false;
    }
    esp_now_register_recv_cb(mp_on_recv);
    esp_now_peer_info_t p = {};
    memcpy(p.peer_addr, MP_BC, 6);
    p.channel = 0;
    p.ifidx = WIFI_IF_STA;
    p.encrypt = false;
    esp_now_add_peer(&p);
    s_mpnet = true;
    return true;
}

static void mp_down(void) {
    if (!s_mpnet) return;
    esp_now_unregister_recv_cb();
    esp_now_deinit();
    s_mpnet = false;
    if (s_mpq) { vQueueDelete(s_mpq); s_mpq = nullptr; }
    if (s_mpch) {
        esp_wifi_set_channel(s_mpoch, WIFI_SECOND_CHAN_NONE);
        if (g_config.wifi_saved && !g_config.wifi_disabled) esp_wifi_connect();
        s_mpch = false;
    }
    k85_remote_resume();
}

static bool mp_send(MpWire w) {
    w.m0 = 'K';
    w.m1 = 'P';
    w.sid = s_mpsid;
    w.seq = ++s_mptx;
    uint8_t wire[MP_WIRE];
    wire[0] = 'K';
    wire[1] = 'G';
    esp_fill_random(wire + 2, 12);
    mbedtls_gcm_context g;
    mbedtls_gcm_init(&g);
    const bool ok = mbedtls_gcm_setkey(&g, MBEDTLS_CIPHER_ID_AES, s_mpkey, 128) == 0 &&
                    mbedtls_gcm_crypt_and_tag(&g, MBEDTLS_GCM_ENCRYPT, MP_PKT, wire + 2, 12, wire, 2, (const uint8_t *)&w, wire + 14, 16, wire + 14 + MP_PKT) == 0;
    mbedtls_gcm_free(&g);
    return ok && esp_now_send(MP_BC, wire, MP_WIRE) == ESP_OK;
}

// next valid packet of the queue (false = none)
static bool mp_get(MpWire *out) {
    MpItem it;
    while (s_mpq && xQueueReceive(s_mpq, &it, 0) == pdTRUE) {
        uint8_t pl[MP_PKT];
        mbedtls_gcm_context g;
        mbedtls_gcm_init(&g);
        const bool ok = mbedtls_gcm_setkey(&g, MBEDTLS_CIPHER_ID_AES, s_mpkey, 128) == 0 &&
                        mbedtls_gcm_auth_decrypt(&g, MP_PKT, it.data + 2, 12, it.data, 2, it.data + 14 + MP_PKT, 16, it.data + 14, pl) == 0;
        mbedtls_gcm_free(&g);
        if (!ok) continue;
        memcpy(out, pl, MP_PKT);
        if (out->m0 != 'K' || out->m1 != 'P') continue;
        return true;
    }
    return false;
}

static void mp_note(const char *m) {
    k85_show_message(m);
    vTaskDelay(pdMS_TO_TICKS(1800));
}

static void mp_bye(void) {
    MpWire b;
    memset(&b, 0, sizeof(b));
    b.type = MP_BYE;
    mp_send(b);
    vTaskDelay(pdMS_TO_TICKS(15));
    mp_send(b);
}

static void mp_status(gk::Canvas &c, const char *l1, const char *l2) {
    M5Canvas &cv = c.cv;
    for (int i = 0; i < 6; i++) cv.fillRect(0, c.H * i / 6, c.W, c.H / 6 + 1, gk::mix(0x0B3A4A, 0x06202C, i, 5));
    gk::text(cv, c.W / 2 - gk::text_w(l1, 2) / 2, 30, l1, 0xFFFFFF, 2);
    gk::text(cv, c.W / 2 - gk::text_w(l2) / 2, 62, l2, 0x9CCBFF);
    gk::text(cv, c.W / 2 - gk::text_w("A+B = cancel") / 2, c.H - 14, "A+B = cancel", 0x8FD3E8);
    c.push();
}

static void mp_chan_line(char *out, size_t cap) {
    uint8_t ch = 0;
    wifi_second_chan_t sc;
    if (esp_wifi_get_channel(&ch, &sc) != ESP_OK) ch = 0;
    snprintf(out, cap, "channel %d (same on both sticks)", (int)ch);
}

// host: wait for a guest. lobby = true also announces the game. 1 = a guest is ready, 0 = cancelled, 2 = the guest left
static int mp_host_wait(gk::Canvas &c, bool lobby) {
    int64_t last_tx = 0, last_draw = 0;
    while (true) {
        k85_input_update();
        if (k85_ab_held(500)) { k85_wait_ab_release(); return 0; }
        const int64_t now = esp_timer_get_time();
        MpWire w;
        while (mp_get(&w)) {
            if (w.sid != s_mpsid) continue;
            if (w.type == MP_JOIN) return 1;
            if (w.type == MP_BYE && !lobby) return 2;
        }
        if (lobby && now - last_tx > 250000) {
            MpWire h;
            memset(&h, 0, sizeof(h));
            h.type = MP_HELLO;
            mp_send(h);
            last_tx = now;
        }
        if (now - last_draw > 400000) {
            char l2[48];
            mp_chan_line(l2, sizeof(l2));
            mp_status(c, lobby ? "Waiting..." : "Rematch?", lobby ? l2 : "waiting for the other stick");
            last_draw = now;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

// guest: look for a host (rematch = the host is known) and wait until its game starts. 1 = starts, 0 = cancelled, 2 = the host left
static int mp_guest_join(gk::Canvas &c, bool rematch) {
    bool joined = rematch;
    int64_t last_tx = 0, last_draw = 0, join_since = esp_timer_get_time();
    while (true) {
        k85_input_update();
        if (k85_ab_held(500)) { k85_wait_ab_release(); return 0; }
        const int64_t now = esp_timer_get_time();
        MpWire w;
        while (mp_get(&w)) {
            if (!joined) {
                if (w.type == MP_HELLO) { s_mpsid = w.sid; joined = true; join_since = now; }
                continue;
            }
            if (w.sid != s_mpsid) continue;
            if (w.type == MP_BYE) return 2;
            if (w.type == MP_STATE && !(w.flags & 2)) return 1;
        }
        if (joined && now - last_tx > 200000) {
            MpWire j;
            memset(&j, 0, sizeof(j));
            j.type = MP_JOIN;
            mp_send(j);
            last_tx = now;
        }
        if (joined && !rematch && now - join_since > 3000000) joined = false;   // that host did not start a game: look again
        if (now - last_draw > 400000) {
            char l2[48];
            mp_chan_line(l2, sizeof(l2));
            mp_status(c, joined ? "Joining..." : "Looking...", rematch ? "waiting for the host" : l2);
            last_draw = now;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

static bool mp_panel(gk::Canvas &c, const char *title, uint32_t col, int mine, int theirs, bool host) {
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

// one game. 0 = left by the player, 1 = game over (scores in *out_ps / *out_as), 2 = the other stick left or went silent
static int mp_match(gk::Canvas &c, bool host, int *out_ps, int *out_as) {
    M5Canvas &cv = c.cv;
    const int W = c.W, H = c.H;
    const float pw = 5.0f, ph = 26.0f;
    const float lx = 8.0f, rx = (float)W - 8.0f - pw;       // x of the left (host) and of the right (guest) paddle
    float my = ((float)H - ph) * 0.5f, mv = 0.0f;           // my paddle: hold A = up, hold B = down
    float op = my, opv = 0.0f;                              // the other paddle
    float bx = W * 0.5f, by = H * 0.5f, bvx = 0.0f, bvy = 0.0f, speed = 125.0f;
    int ps = 0, as = 0;
    float serve_t = 0.9f, glow_l = 0.0f, glow_r = 0.0f, hint_t = 3.0f;
    bool serving = true, first_state = true, have_seq = false;
    uint8_t ev = 0, evt = 0, seen_ev = 0;
    uint16_t last_seq = 0;
    int64_t last_rx = esp_timer_get_time(), last_tx = 0, last_state = last_rx;
    float tx[8], ty[8];
    for (int i = 0; i < 8; i++) { tx[i] = bx; ty[i] = by; }
    int tn = 0;
    gk::Parts<40> parts;
    gk::Clock clk;

    auto serve = [&](int dir) {
        bx = W * 0.5f;
        by = H * 0.5f + (gk::frand() - 0.5f) * 30.0f;
        speed = 125.0f;
        const float a = (gk::frand() - 0.5f) * 0.7f;
        bvx = (float)dir * speed * cosf(a);
        bvy = speed * sinf(a);
        serve_t = 0.9f;
    };
    auto norm = [&](float dirx) {                           // constant speed after a hit, never an almost vertical ball
        const float m = sqrtf(bvx * bvx + bvy * bvy);
        if (m < 1.0f) { bvx = dirx * speed; bvy = 0.0f; return; }
        bvx *= speed / m;
        bvy *= speed / m;
        const float minx = speed * 0.35f;
        if (fabsf(bvx) < minx) {
            bvx = dirx * minx;
            const float r2 = speed * speed - minx * minx;
            bvy = (bvy < 0.0f ? -1.0f : 1.0f) * sqrtf(r2 > 0.0f ? r2 : 0.0f);
        }
    };
    // events: 1 left paddle hit, 2 right paddle hit, 3 wall, 4 the host scored, 5 the guest scored
    auto fire = [&](int e) {
        switch (e) {
            case 1:
                glow_l = 1.0f;
                k85_play_tone((uint32_t)(640 + gk::irand(-30, 30)), 35);
                parts.burst(bx, by, 8, 0xFFFFFF, 70.0f, 0.35f);
                break;
            case 2:
                glow_r = 1.0f;
                k85_play_tone((uint32_t)(420 + gk::irand(-30, 30)), 35);
                parts.burst(bx, by, 8, 0xFFCC80, 70.0f, 0.35f);
                break;
            case 3:
                k85_play_tone(330, 15);
                break;
            case 4:
            case 5: {
                const bool mine = ((e == 4) == host);
                k85_play_tone(mine ? 900 : 200, 150);
                parts.burst(e == 4 ? (float)W : 0.0f, by, 14, mine ? 0x66FF88 : 0xFF5555, 90.0f, 0.6f);
            } break;
            default:
                break;
        }
    };
    auto emit = [&](int e) { ev++; evt = (uint8_t)e; fire(e); };

    if (host) serve(gk::irand(0, 1) ? 1 : -1);

    while (true) {
        k85_input_update();
        const float dt = clk.tick();
        const int64_t now = esp_timer_get_time();
        if (k85_ab_held(500)) { k85_wait_ab_release(); mp_bye(); return 0; }
        hint_t -= dt;
        if (glow_l > 0.0f) glow_l -= dt * 3.0f;
        if (glow_r > 0.0f) glow_r -= dt * 3.0f;

        const bool up = k85_btn_a_is_down(), dn = k85_btn_b_is_down();
        const float target = (up == dn) ? 0.0f : (up ? -150.0f : 150.0f);
        mv += (target - mv) * gk::clampf(14.0f * dt, 0.0f, 1.0f);
        my += mv * dt;
        if (my < 0.0f) { my = 0.0f; mv = 0.0f; }
        if (my > H - ph) { my = H - ph; mv = 0.0f; }

        MpWire w;
        while (mp_get(&w)) {
            if (w.sid != s_mpsid) continue;
            last_rx = now;
            if (w.type == MP_BYE) return 2;
            const bool newer = !have_seq || (int16_t)(w.seq - last_seq) > 0;
            if (!newer) continue;
            if (host && w.type == MP_INPUT) {
                have_seq = true;
                last_seq = w.seq;
                op = gk::clampf((float)w.gy / 16.0f, 0.0f, (float)H - ph);
                opv = (float)w.vy / 8.0f;
            } else if (!host && w.type == MP_STATE) {
                have_seq = true;
                last_seq = w.seq;
                bx = (float)w.bx / 16.0f;
                by = (float)w.by / 16.0f;
                bvx = (float)w.vx / 8.0f;
                bvy = (float)w.vy / 8.0f;
                op = gk::clampf((float)w.hy / 16.0f, 0.0f, (float)H - ph);
                ps = w.ps;
                as = w.as;
                serving = (w.flags & 1) != 0;
                last_state = now;
                if (first_state) { seen_ev = w.ev; first_state = false; }
                else if (w.ev != seen_ev) { seen_ev = w.ev; fire((int)w.evt); }
                if (w.flags & 2) { *out_ps = ps; *out_as = as; return 1; }
            }
        }

        if (host) {
            if (serve_t > 0.0f) {
                serve_t -= dt;
            } else {
                const int n = (int)(speed * dt / 2.5f) + 1;
                const float sdt = dt / (float)n;
                for (int s = 0; s < n; s++) {
                    bx += bvx * sdt;
                    by += bvy * sdt;
                    if (by < 3.0f) { by = 3.0f; bvy = fabsf(bvy); emit(3); }
                    if (by > H - 3.0f) { by = H - 3.0f; bvy = -fabsf(bvy); emit(3); }
                    if (bvx < 0.0f && bx - 3.0f <= lx + pw && bx + 3.0f >= lx && by + 3.0f >= my && by - 3.0f <= my + ph) {
                        bx = lx + pw + 3.0f;
                        const float rel = gk::clampf((by - (my + ph * 0.5f)) / (ph * 0.5f + 3.0f), -1.0f, 1.0f);
                        speed = gk::clampf(speed * 1.045f, 0.0f, 270.0f);
                        const float a = rel * 0.95f;
                        bvx = speed * cosf(a);
                        bvy = speed * sinf(a) + mv * 0.22f;
                        norm(1.0f);
                        emit(1);
                    } else if (bvx > 0.0f && bx + 3.0f >= rx && bx - 3.0f <= rx + pw && by + 3.0f >= op && by - 3.0f <= op + ph) {
                        bx = rx - 3.0f;
                        const float rel = gk::clampf((by - (op + ph * 0.5f)) / (ph * 0.5f + 3.0f), -1.0f, 1.0f);
                        speed = gk::clampf(speed * 1.045f, 0.0f, 270.0f);
                        const float a = rel * 0.95f;
                        bvx = -speed * cosf(a);
                        bvy = speed * sinf(a) + opv * 0.22f;
                        norm(-1.0f);
                        emit(2);
                    }
                }
            }
            serving = serve_t > 0.0f;
            if (bx < -6.0f) { as++; emit(5); serve(-1); }
            else if (bx > (float)W + 6.0f) { ps++; emit(4); serve(1); }
            if (now - last_tx > 33000) {
                MpWire s;
                memset(&s, 0, sizeof(s));
                s.type = MP_STATE;
                s.flags = serving ? 1 : 0;
                s.bx = (int16_t)(bx * 16.0f);
                s.by = (int16_t)(by * 16.0f);
                s.vx = (int16_t)(bvx * 8.0f);
                s.vy = (int16_t)(bvy * 8.0f);
                s.hy = (int16_t)(my * 16.0f);
                s.gy = (int16_t)(op * 16.0f);
                s.ps = (uint8_t)ps;
                s.as = (uint8_t)as;
                s.ev = ev;
                s.evt = evt;
                mp_send(s);
                last_tx = now;
            }
        } else if (now - last_tx > 33000) {
            MpWire i;
            memset(&i, 0, sizeof(i));
            i.type = MP_INPUT;
            i.gy = (int16_t)(my * 16.0f);
            i.vy = (int16_t)(mv * 8.0f);
            mp_send(i);
            last_tx = now;
        }
        if (now - last_rx > 2500000) return 2;

        // ---- draw ----
        float dbx = bx, dby = by;
        if (!host && !serving) {                            // the guest moves the ball on between two packets
            float since = (float)(now - last_state) / 1000000.0f;
            if (since > 0.12f) since = 0.12f;
            dbx += bvx * since;
            dby = gk::clampf(by + bvy * since, 3.0f, (float)H - 3.0f);
        }
        const float ly = host ? my : op, ry = host ? op : my;
        tx[tn & 7] = dbx;
        ty[tn & 7] = dby;
        tn++;
        parts.update(dt, 0.0f);
        for (int i = 0; i < 6; i++) cv.fillRect(0, H * i / 6, W, H / 6 + 1, gk::mix(0x0B3A4A, 0x06202C, i, 5));
        cv.drawRect(0, 0, W, H, 0x2B6F88);
        for (int y = 4; y < H; y += 10) cv.fillRect(W / 2 - 1, y, 2, 5, 0x3E8AA3);
        cv.drawCircle(W / 2, H / 2, 16, 0x2F6F86);
        char sb[8];
        snprintf(sb, sizeof(sb), "%d", ps);
        gk::text(cv, W / 4 - 6, 6, sb, 0x8FD3E8, 2);
        snprintf(sb, sizeof(sb), "%d", as);
        gk::text(cv, 3 * W / 4 - 6, 6, sb, 0x8FD3E8, 2);
        for (int i = 1; i < 8; i++) {
            const int k = (tn - 1 - i) & 7;
            const int r = 3 - i / 3;
            cv.fillCircle((int)tx[k], (int)ty[k], r > 0 ? r : 1, gk::mix(0xFFFFFF, 0x0B3A4A, i, 8));
        }
        auto paddle = [&](float x, float y, float glow, uint32_t col) {
            if (glow > 0.0f) cv.fillRoundRect((int)x - 2, (int)y - 2, (int)pw + 4, (int)ph + 4, 3, gk::mix(0x0B3A4A, 0xFFFFFF, (int)(glow * 60.0f), 100));
            cv.fillRoundRect((int)x, (int)y, (int)pw, (int)ph, 2, col);
            cv.fillRect((int)x + 1, (int)y + 2, 1, (int)ph - 4, gk::shade(col, 150));
        };
        paddle(lx, ly, glow_l, 0x66CCFF);
        paddle(rx, ry, glow_r, 0xFF9E80);
        cv.fillCircle((int)dbx, (int)dby, 3, 0xFFFFFF);
        parts.draw(cv);
        if (hint_t > 0.0f) {
            const char *hm = host ? "you: LEFT   A up  B down" : "you: RIGHT  A up  B down";
            gk::text(cv, W / 2 - gk::text_w(hm) / 2, H - 12, hm, 0x9CCBFF);
        }
        c.push();

        if (host && (ps >= PONG_WIN || as >= PONG_WIN)) {
            MpWire o;
            memset(&o, 0, sizeof(o));
            o.type = MP_STATE;
            o.flags = 2;
            o.ps = (uint8_t)ps;
            o.as = (uint8_t)as;
            for (int i = 0; i < 3; i++) { mp_send(o); vTaskDelay(pdMS_TO_TICKS(20)); }
            *out_ps = ps;
            *out_as = as;
            return 1;
        }
        vTaskDelay(pdMS_TO_TICKS(8));
    }
}

static void mp_run(bool host) {
    if (g_config.wifi_disabled) { mp_note("WiFi is off\nTurn it on first"); return; }
    if (!mp_load_key()) { mp_note("Set the group password\nSettings -> Remote\n-> Group password"); return; }
    gk::Canvas c;
    if (!gk::need(c)) return;
    if (!mp_up()) { mp_note("Radio is not ready"); return; }
    k85_wait_ab_release();
    if (host) s_mpsid = (uint16_t)((esp_random() & 0xFFFF) | 1);
    int r = host ? mp_host_wait(c, true) : mp_guest_join(c, false);
    while (r == 1) {
        int ps = 0, as = 0;
        const int m = mp_match(c, host, &ps, &as);
        if (m != 1) {
            if (m == 2) mp_note("Connection lost\nor the other stick left");
            break;
        }
        const int mine = host ? ps : as, theirs = host ? as : ps;
        const bool won = mine > theirs;
        if (!mp_panel(c, won ? "YOU WIN" : "YOU LOSE", won ? 0x66FF88 : 0xFF5555, mine, theirs, host)) { mp_bye(); break; }
        r = host ? mp_host_wait(c, false) : mp_guest_join(c, true);
        if (r == 2) mp_note("The other stick left");
    }
    mp_down();
}

void k85_run_pong(void) {
    static const char *const items[] = { "Vs computer", "2 players: host", "2 players: join", "Back" };
    while (true) {
        const int i = k85_run_list_menu("PONG", items, 4, nullptr);
        if (i < 0 || i == 3) return;
        if (i == 0) pong_vs_ai();
        else mp_run(i == 1);
    }
}
