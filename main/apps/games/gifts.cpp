// K85GIFT1: "Gifts": Santa's sleigh catches the falling gifts. Hold A = left, B = right, or tilt the stick.
// A gift = 1 point, a golden gift = 3, coal = lose a life; 5 missed gifts also cost a life. Best score key: "gifts".
#include "gifts.h"
#include "game_kit.h"
#include "config.h"
#include "list_menu.h"
#include "mp_link.h"

#define GF_N 16
#define GFC(x) ((uint32_t)(x))

struct GfItem { float x, y, vy; uint8_t kind; bool on; };   // kind: 0 red gift, 1 green gift, 2 golden gift, 3 coal

static void gf_heart(M5Canvas &cv, int x, int y, uint32_t col) {
    cv.fillCircle(x + 3, y + 3, 3, col);
    cv.fillCircle(x + 9, y + 3, 3, col);
    cv.fillTriangle(x, y + 5, x + 12, y + 5, x + 6, y + 12, col);
}

static void gf_item(M5Canvas &cv, const GfItem &it, int frame) {
    const int x = (int)it.x, y = (int)it.y;
    if (it.kind == 3) {
        cv.fillRoundRect(x - 5, y - 4, 10, 9, 4, GFC(0x2B2B2B));
        cv.fillRect(x - 3, y - 2, 2, 2, GFC(0x666666));
        cv.fillRect(x + 1, y + 1, 2, 2, GFC(0x555555));
        return;
    }
    uint32_t box = GFC(0xE53935), rib = GFC(0xFFD54F);
    if (it.kind == 1) { box = GFC(0x2E9E4F); rib = GFC(0xFFFFFF); }
    if (it.kind == 2) { box = ((frame >> 2) & 1) ? GFC(0xFFD54F) : GFC(0xFFB300); rib = GFC(0xFFFFFF); }
    cv.fillRect(x - 5, y - 4, 10, 9, box);
    cv.fillRect(x - 1, y - 4, 2, 9, rib);
    cv.fillRect(x - 5, y - 1, 10, 2, rib);
    cv.fillRect(x - 3, y - 6, 3, 2, rib);
    cv.fillRect(x + 1, y - 6, 3, 2, rib);
}

static void gf_sleigh(M5Canvas &cv, int sx, int gy, int dir) {
    cv.drawFastHLine(sx - 19, gy, 39, GFC(0xFFD54F));
    cv.drawLine(sx + 19, gy, sx + 23, gy - 5, GFC(0xFFD54F));
    cv.fillRoundRect(sx - 16, gy - 11, 32, 9, 3, GFC(0xC62828));
    cv.fillRect(sx - 16, gy - 5, 32, 2, GFC(0xFFD54F));
    cv.fillCircle(sx - 10, gy - 15, 5, GFC(0x6D4C41));
    cv.fillCircle(sx + 2, gy - 15, 5, GFC(0xD32F2F));
    cv.fillCircle(sx + 2, gy - 22, 3, GFC(0xFFCCBC));
    cv.fillRect(sx - 1, gy - 20, 6, 3, GFC(0xFFFFFF));
    cv.fillTriangle(sx - 1, gy - 24, sx + 5, gy - 24, sx + 2 + dir * 3, gy - 31, GFC(0xD32F2F));
    cv.fillCircle(sx + 2 + dir * 3, gy - 31, 2, GFC(0xFFFFFF));
}

static void gf_backdrop(M5Canvas &cv, int W, int H, int frame) {
    for (int y = 0; y < H; y++) cv.drawFastHLine(0, y, W, gk::mix(GFC(0x070D24), GFC(0x1F3B63), y, H - 1));
    for (int i = 0; i < 26; i++) {
        const int x = (i * 53 + 11) % W, y = (i * 29 + 5) % (H / 2);
        if (((frame >> 4) + i) % 5 == 0) continue;
        cv.drawPixel(x, y, GFC(0xFFFFFF));
    }
    cv.fillCircle(W - 26, 24, 8, GFC(0xFFF3C4));
    for (int i = 0; i < 30; i++) {
        const int x = (i * 37 + (int)(sinf((float)i + (float)frame * 0.03f) * 6.0f) + W * 2) % W;
        const int y = (i * 23 + frame * (1 + i % 3) / 2) % H;
        cv.drawPixel(x, y, GFC(0xFFFFFF));
        if (i % 5 == 0) cv.drawPixel(x + 1, y, GFC(0xBBD6FF));
    }
    cv.fillRect(0, H - 5, W, 5, GFC(0xEAF2FF));
    for (int x = 4; x < W; x += 20) cv.fillCircle(x, H - 4, 4, GFC(0xEAF2FF));
}

static bool gf_round(gk::Canvas &c) {
    M5Canvas &cv = c.cv;
    const int W = c.W, H = c.H;
    const int gy = H - 6;
    float sx = (float)W * 0.5f, vel = 0.0f;
    int lives = 3, score = 0, caught = 0, miss = 0, combo = 0, frame = 0, dir = 0;
    bool dead = false, newrec = false;
    float spawn = 0.6f, dead_t = 0.0f, hint = 6.0f, flash = 0.0f;
    GfItem items[GF_N];
    memset(items, 0, sizeof(items));
    gk::Parts<48> parts;
    gk::Clock clk;
    const int best0 = k85_get_high_score("gifts");

    while (true) {
        k85_input_update();
        const float dt = clk.tick();
        frame++;
        if (k85_ab_held(500)) {
            k85_wait_ab_release();
            if (score > best0) k85_set_high_score_if_better("gifts", score);
            return false;
        }
        if (hint > 0.0f) hint -= dt;
        if (flash > 0.0f) flash -= dt;

        if (!dead) {
            const bool a = k85_btn_a_is_down(), b = k85_btn_b_is_down();
            if (a || b) k85_wake_screen();
            float target = 0.0f;
            if (a && !b) target = -190.0f;
            else if (b && !a) target = 190.0f;
            else if (!a && !b) {
                float tax = 0.0f, tay = 0.0f, taz = 0.0f;
                M5.Imu.getAccel(&tax, &tay, &taz);
                if (fabsf(tax) > 0.12f) target = gk::clampf(tax, -0.8f, 0.8f) * 300.0f;
            }
            vel += (target - vel) * gk::clampf(dt * 10.0f, 0.0f, 1.0f);
            sx = gk::clampf(sx + vel * dt, 20.0f, (float)W - 20.0f);
            dir = vel > 25.0f ? 1 : (vel < -25.0f ? -1 : 0);

            const int level = score / 10;
            spawn -= dt;
            if (spawn <= 0.0f) {
                spawn = gk::clampf(0.95f - (float)level * 0.06f, 0.38f, 0.95f) * (0.7f + 0.6f * gk::frand());
                for (int i = 0; i < GF_N; i++) {
                    if (items[i].on) continue;
                    GfItem &it = items[i];
                    it.on = true;
                    it.x = 8.0f + gk::frand() * (float)(W - 16);
                    it.y = -6.0f;
                    it.vy = 50.0f + (float)level * 7.0f + gk::frand() * 25.0f;
                    const int r = gk::irand(0, 99);
                    const int coal = 16 + (level < 10 ? level * 2 : 20);
                    it.kind = (uint8_t)(r < coal ? 3 : (r < coal + 7 ? 2 : gk::irand(0, 1)));
                    break;
                }
            }
            for (int i = 0; i < GF_N; i++) {
                GfItem &it = items[i];
                if (!it.on) continue;
                it.y += it.vy * dt;
                if (it.y + 5.0f >= (float)(gy - 12) && it.y < (float)gy && fabsf(it.x - sx) < 20.0f) {
                    it.on = false;
                    if (it.kind == 3) {
                        lives--;
                        combo = 0;
                        flash = 0.12f;
                        parts.burst(it.x, it.y, 14, GFC(0x888888), 80.0f, 0.6f);
                        k85_play_tone(140, 160);
                    } else {
                        combo++;
                        score += (it.kind == 2 ? 3 : 1) + (combo >= 10 ? 1 : 0);
                        caught++;
                        parts.burst(it.x, it.y, it.kind == 2 ? 14 : 8, it.kind == 1 ? GFC(0x66BB6A) : GFC(0xFFD54F), 70.0f, 0.5f);
                        k85_play_tone(it.kind == 2 ? 1319 : (uint32_t)(660 + (combo % 6) * 60), 40);
                    }
                } else if (it.y > (float)(H + 6)) {
                    it.on = false;
                    if (it.kind != 3) {
                        combo = 0;
                        if (++miss >= 5) { miss = 0; lives--; flash = 0.12f; k85_play_tone(180, 200); }
                    }
                }
            }
            if (lives <= 0) {
                lives = 0;
                dead = true;
                newrec = score > best0;
                if (newrec) k85_set_high_score_if_better("gifts", score);
                k85_play_tone(110, 300);
            }
        } else {
            dead_t += dt;
        }
        parts.update(dt, 120.0f);

        gf_backdrop(cv, W, H, frame);
        for (int i = 0; i < GF_N; i++) {
            if (items[i].on) gf_item(cv, items[i], frame);
        }
        gf_sleigh(cv, (int)(sx + 0.5f), gy, dir);
        parts.draw(cv);
        char sb[24];
        snprintf(sb, sizeof(sb), "GIFTS %d", score);
        gk::text(cv, 4, 4, sb, GFC(0xFFFFFF));
        for (int k = 0; k < 5; k++) cv.fillRect(4 + k * 6, 15, 4, 3, k < miss ? GFC(0xFFAB40) : GFC(0x37474F));
        snprintf(sb, sizeof(sb), "LV %d", score / 10 + 1);
        gk::text(cv, W / 2 - gk::text_w(sb) / 2, 4, sb, GFC(0x9CCBFF));
        for (int k = 0; k < 3; k++) gf_heart(cv, W - 16 - k * 15, 3, k < lives ? GFC(0xFF4060) : GFC(0x553344));
        if (hint > 0.0f) gk::text(cv, W / 2 - gk::text_w("A left   B right   or tilt") / 2, H / 2 - 4, "A left   B right   or tilt", GFC(0x9CCBFF));
        if (flash > 0.0f) cv.fillRect(0, 0, W, H, GFC(0xFFFFFF));
        c.push();

        if (dead && dead_t > 0.8f) {
            char ex[24];
            snprintf(ex, sizeof(ex), "Caught %d", caught);
            return gk::end_screen(c, "GAME OVER", GFC(0xFF5555), score, k85_get_high_score("gifts"), newrec, ex);
        }
        vTaskDelay(pdMS_TO_TICKS(8));
    }
}

static void gifts_solo(void) {
    gk::Canvas c;
    if (!gk::need(c)) return;
    while (gf_round(c)) {
    }
}
// ======== K85MP3: Gifts for two sticks. Both sticks play the same stream of gifts (the host picks a seed, every gift is derived from the seed and
// the clock) and everybody catches on his own stick; the other score is shown live. The game ends when both sticks are out of lives.
static float gm_rnd(uint32_t seed, uint32_t n, uint32_t salt) {
    uint32_t h = (seed ^ (salt * 0x9E3779B1u)) * 374761393u + n * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return (float)(h & 0xFFFFu) / 65535.0f;
}

// 0 = left by the player, 1 = both sticks finished (scores in *out_my / *out_opp), 2 = the other stick left or went silent
static int gm_round(gk::Canvas &c, bool host, uint32_t seed, int *out_my, int *out_opp) {
    M5Canvas &cv = c.cv;
    const int W = c.W, H = c.H;
    const int gy = H - 6;
    float sx = (float)W * 0.5f, vel = 0.0f;
    int lives = 3, score = 0, miss = 0, combo = 0, frame = 0, dir = 0;
    bool dead = false;
    float el = 0.0f, next_at = 0.8f, hint = 6.0f, flash = 0.0f;
    uint32_t n_spawn = 0;
    int o_score = 0, o_lives = 3;
    bool o_dead = false, have_seq = false;
    float o_sx = -1.0f;
    uint16_t last_seq = 0;
    int64_t last_rx = esp_timer_get_time(), last_tx = 0, last_start = 0;
    GfItem items[GF_N];
    memset(items, 0, sizeof(items));
    gk::Parts<48> parts;
    gk::Clock clk;

    while (true) {
        k85_input_update();
        const float dt = clk.tick();
        const int64_t now = esp_timer_get_time();
        frame++;
        if (k85_ab_held(500)) { k85_wait_ab_release(); ml_bye(); return 0; }
        if (hint > 0.0f) hint -= dt;
        if (flash > 0.0f) flash -= dt;
        el += dt;

        MlPkt w;
        while (ml_get(&w)) {
            if (w.sid != s_mlsid) continue;
            last_rx = now;
            if (w.type == ML_BYE) return 2;
            if (w.type != ML_STATE || w.a[3] != (int16_t)(seed & 0x7FFFu)) continue;      // packets of an older round are ignored
            if (have_seq && (int16_t)(w.seq - last_seq) <= 0) continue;
            have_seq = true;
            last_seq = w.seq;
            o_score = w.a[0];
            o_lives = w.a[1];
            o_sx = (float)w.a[2] / 16.0f;
            o_dead = (w.flags & 1) != 0;
        }
        if (host && el < 1.0f && now - last_start > 100000) {      // the guest starts with the first START it hears: repeat it for a second
            MlPkt s;
            memset(&s, 0, sizeof(s));
            s.type = ML_START;
            s.a[0] = (int16_t)(seed & 0xFFFFu);
            s.a[1] = (int16_t)(seed >> 16);
            ml_send(s);
            last_start = now;
        }

        if (!dead) {
            const bool a = k85_btn_a_is_down(), b = k85_btn_b_is_down();
            if (a || b) k85_wake_screen();
            float target = 0.0f;
            if (a && !b) target = -190.0f;
            else if (b && !a) target = 190.0f;
            else if (!a && !b) {
                float tax = 0.0f, tay = 0.0f, taz = 0.0f;
                M5.Imu.getAccel(&tax, &tay, &taz);
                if (fabsf(tax) > 0.12f) target = gk::clampf(tax, -0.8f, 0.8f) * 300.0f;
            }
            vel += (target - vel) * gk::clampf(dt * 10.0f, 0.0f, 1.0f);
            sx = gk::clampf(sx + vel * dt, 20.0f, (float)W - 20.0f);
            dir = vel > 25.0f ? 1 : (vel < -25.0f ? -1 : 0);

            const int level = (int)(el / 12.0f);                    // the level depends on the time, so it is the same on both sticks
            while (el >= next_at) {
                const uint32_t n = n_spawn++;
                const float vy = 50.0f + (float)level * 7.0f + gm_rnd(seed, n, 3) * 25.0f;
                for (int i = 0; i < GF_N; i++) {
                    if (items[i].on) continue;
                    GfItem &it = items[i];
                    it.on = true;
                    it.x = 8.0f + gm_rnd(seed, n, 2) * (float)(W - 16);
                    it.y = -6.0f + (el - next_at) * vy;
                    it.vy = vy;
                    const int r = (int)(gm_rnd(seed, n, 4) * 99.0f);
                    const int coal = 16 + (level < 10 ? level * 2 : 20);
                    it.kind = (uint8_t)(r < coal ? 3 : (r < coal + 7 ? 2 : (gm_rnd(seed, n, 5) < 0.5f ? 0 : 1)));
                    break;
                }
                next_at += gk::clampf(0.95f - (float)level * 0.06f, 0.38f, 0.95f) * (0.7f + 0.6f * gm_rnd(seed, n, 1));
            }
            for (int i = 0; i < GF_N; i++) {
                GfItem &it = items[i];
                if (!it.on) continue;
                it.y += it.vy * dt;
                if (it.y + 5.0f >= (float)(gy - 12) && it.y < (float)gy && fabsf(it.x - sx) < 20.0f) {
                    it.on = false;
                    if (it.kind == 3) {
                        lives--;
                        combo = 0;
                        flash = 0.12f;
                        parts.burst(it.x, it.y, 14, GFC(0x888888), 80.0f, 0.6f);
                        k85_play_tone(140, 160);
                    } else {
                        combo++;
                        score += (it.kind == 2 ? 3 : 1) + (combo >= 10 ? 1 : 0);
                        parts.burst(it.x, it.y, it.kind == 2 ? 14 : 8, it.kind == 1 ? GFC(0x66BB6A) : GFC(0xFFD54F), 70.0f, 0.5f);
                        k85_play_tone(it.kind == 2 ? 1319 : (uint32_t)(660 + (combo % 6) * 60), 40);
                    }
                } else if (it.y > (float)(H + 6)) {
                    it.on = false;
                    if (it.kind != 3) {
                        combo = 0;
                        if (++miss >= 5) { miss = 0; lives--; flash = 0.12f; k85_play_tone(180, 200); }
                    }
                }
            }
            if (lives <= 0) {
                lives = 0;
                dead = true;
                k85_play_tone(110, 300);
            }
        }
        parts.update(dt, 120.0f);

        if (now - last_tx > 100000) {
            MlPkt s;
            memset(&s, 0, sizeof(s));
            s.type = ML_STATE;
            s.flags = dead ? 1 : 0;
            s.a[0] = (int16_t)score;
            s.a[1] = (int16_t)lives;
            s.a[2] = (int16_t)(sx * 16.0f);
            s.a[3] = (int16_t)(seed & 0x7FFFu);
            ml_send(s);
            last_tx = now;
        }
        if (now - last_rx > 3000000) return 2;

        gf_backdrop(cv, W, H, frame);
        for (int i = 0; i < GF_N; i++) {
            if (items[i].on) gf_item(cv, items[i], frame);
        }
        gf_sleigh(cv, (int)(sx + 0.5f), gy, dir);
        if (o_sx >= 0.0f && !o_dead) {
            const int ox = (int)o_sx;
            cv.fillTriangle(ox - 4, H - 1, ox + 4, H - 1, ox, H - 7, GFC(0x66CCFF));
        }
        parts.draw(cv);
        char sb[32];
        snprintf(sb, sizeof(sb), "GIFTS %d", score);
        gk::text(cv, 4, 4, sb, GFC(0xFFFFFF));
        for (int k = 0; k < 5; k++) cv.fillRect(4 + k * 6, 15, 4, 3, k < miss ? GFC(0xFFAB40) : GFC(0x37474F));
        snprintf(sb, sizeof(sb), "LV %d", (int)(el / 12.0f) + 1);
        gk::text(cv, W / 2 - gk::text_w(sb) / 2, 4, sb, GFC(0x9CCBFF));
        for (int k = 0; k < 3; k++) gf_heart(cv, W - 16 - k * 15, 3, k < lives ? GFC(0xFF4060) : GFC(0x553344));
        if (o_dead) snprintf(sb, sizeof(sb), "OPP %d  out", o_score);
        else snprintf(sb, sizeof(sb), "OPP %d  L%d", o_score, o_lives);
        gk::text(cv, 4, 22, sb, GFC(0x66CCFF));
        if (dead) gk::text(cv, W / 2 - gk::text_w("out - the other stick plays on") / 2, H / 2 - 4, "out - the other stick plays on", GFC(0xFFD54F));
        else if (hint > 0.0f) gk::text(cv, W / 2 - gk::text_w("A left   B right   or tilt") / 2, H / 2 - 4, "A left   B right   or tilt", GFC(0x9CCBFF));
        if (flash > 0.0f) cv.fillRect(0, 0, W, H, GFC(0xFFFFFF));
        c.push();

        if (dead && o_dead) {                                       // both are out: a last packet with the final score, then the result
            MlPkt f;
            memset(&f, 0, sizeof(f));
            f.type = ML_STATE;
            f.flags = 1;
            f.a[0] = (int16_t)score;
            f.a[3] = (int16_t)(seed & 0x7FFFu);
            for (int i = 0; i < 3; i++) { ml_send(f); vTaskDelay(pdMS_TO_TICKS(20)); }
            *out_my = score;
            *out_opp = o_score;
            return 1;
        }
        vTaskDelay(pdMS_TO_TICKS(8));
    }
}

static void gifts_mp_run(bool host) {
    if (g_config.wifi_disabled) { ml_note("WiFi is off\nTurn it on first"); return; }
    if (!ml_load_key()) { ml_note("Set the group password\nSettings -> Remote\n-> Group password"); return; }
    gk::Canvas c;
    if (!gk::need(c)) return;
    if (!ml_up('F')) { ml_note("Radio is not ready"); return; }
    k85_wait_ab_release();
    if (host) s_mlsid = (uint16_t)((esp_random() & 0xFFFF) | 1);
    uint32_t seed = 0;
    int r = host ? ml_host_wait(c, true) : ml_guest_join(c, false, &seed);
    while (r == 1) {
        if (host) seed = esp_random();
        int my = 0, opp = 0;
        const int m = gm_round(c, host, seed, &my, &opp);
        if (m != 1) {
            if (m == 2) ml_note("Connection lost\nor the other stick left");
            break;
        }
        const bool won = my > opp, draw = my == opp;
        if (!ml_panel(c, draw ? "DRAW" : (won ? "YOU WIN" : "YOU LOSE"), draw ? 0xFFD54F : (won ? 0x66FF88 : 0xFF5555), my, opp, host)) { ml_bye(); break; }
        r = host ? ml_host_wait(c, false) : ml_guest_join(c, true, &seed);
        if (r == 2) ml_note("The other stick left");
    }
    ml_down();
}

void k85_run_gifts(void) {
    static const char *const items[] = { "Solo", "2 players: host", "2 players: join", "Back" };
    while (true) {
        const int i = k85_run_list_menu("GIFTS", items, 4, nullptr);
        if (i < 0 || i == 3) return;
        if (i == 0) gifts_solo();
        else gifts_mp_run(i == 1);
    }
}
