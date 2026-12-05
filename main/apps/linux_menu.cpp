#include "../core/k85_fun.h"   // K85NY10
#include "linux_menu.h"
#include "list_menu.h"
#include "theme.h"
#include "input.h"
#include "common.h"
#include "battery.h"
#include "wifi.h"
#include "config.h"
#include "device.h"
#include "rtc_ntp.h"
#include "version.h"
#include "M5Unified.h"
#include "esp_timer.h"
#include "esp_random.h"
#include "esp_heap_caps.h"
#include "esp_flash.h"
#include "esp_system.h"
#include "esp_chip_info.h"
#include "esp_ota_ops.h"
#include "esp_wifi.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <ctime>
#include <cstdarg>

void k85_run_task_manager(void);   // apps/tools/task_manager.cpp  ("top")

static void wait_exit(void) {
    while (true) {
        k85_input_update();
        if (k85_ab_held(500)) { k85_wait_ab_release(); return; }
        vTaskDelay(pdMS_TO_TICKS(40));
    }
}

// ============================ kfetch ============================
// K85KF1: kfetch = fastfetch for a microcontroller. Capybara on the left (or on top), hardware lines next to it.
// B = next page, A = previous page, hold A+B = exit.
struct KfLine { char k[10]; char v[44]; };
#define KF_MAX 20
static KfLine s_kf[KF_MAX];
static int s_kf_n = 0;

static void kf_add(const char *k, const char *fmt, ...) {
    if (s_kf_n >= KF_MAX) return;
    KfLine &l = s_kf[s_kf_n++];
    snprintf(l.k, sizeof(l.k), "%s", k);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(l.v, sizeof(l.v), fmt, ap);
    va_end(ap);
}

static void draw_capybara(int ox, int oy) {
    auto &d = M5.Display;
    const uint32_t brown = 0xA9743F, light = 0xCFA066, dark = 0x5A3A1E;
    d.drawFastHLine(ox, oy + 40, 54, 0x3CB043);                       // grass
    d.fillEllipse(ox + 31, oy + 24, 19, 11, brown);                   // body
    d.fillEllipse(ox + 31, oy + 30, 14, 5, light);                    // belly
    d.fillRoundRect(ox + 16, oy + 31, 4, 9, 2, dark);                 // legs
    d.fillRoundRect(ox + 23, oy + 31, 4, 9, 2, dark);
    d.fillRoundRect(ox + 38, oy + 31, 4, 9, 2, dark);
    d.fillRoundRect(ox + 45, oy + 31, 4, 9, 2, dark);
    d.fillRoundRect(ox + 4, oy + 11, 22, 17, 7, brown);               // head with a blunt snout
    d.fillEllipse(ox + 6, oy + 17, 2, 3, dark);                       // nose
    d.fillCircle(ox + 15, oy + 16, 1, 0x000000);                      // eye
    d.fillCircle(ox + 22, oy + 12, 3, brown);                         // ear
    d.fillCircle(ox + 22, oy + 12, 1, dark);
    if (k85_festive()) {   // K85NY15: Santa hat instead of the yuzu
        d.fillTriangle(ox + 6, oy + 11, ox + 24, oy + 11, ox + 20, oy + 1, 0xE63946);
        d.fillRect(ox + 5, oy + 10, 20, 3, 0xFFFFFF);
        d.fillCircle(ox + 21, oy + 1, 2, 0xFFFFFF);
    } else d.fillCircle(ox + 14, oy + 9, 3, 0xFF9A1F);                       // yuzu on the head
    if (!k85_festive()) d.fillRect(ox + 14, oy + 5, 2, 3, 0x3CB043);                      // leaf
}

static void kf_build(void) {
    s_kf_n = 0;
    esp_chip_info_t ci;
    esp_chip_info(&ci);
    const char *model = (ci.model == CHIP_ESP32S3) ? "ESP32-S3" : "ESP32";

    kf_add("OS", "k85OS v%s", K85_FW_VERSION);
    kf_add("Kernel", "FreeRTOS");
    kf_add("IDF", "%s", esp_get_idf_version());

    uint32_t sec = (uint32_t)(esp_timer_get_time() / 1000000);
    if (sec >= 3600) kf_add("Uptime", "%uh %02um %02us", (unsigned)(sec / 3600), (unsigned)((sec / 60) % 60), (unsigned)(sec % 60));
    else             kf_add("Uptime", "%um %02us", (unsigned)(sec / 60), (unsigned)(sec % 60));

    kf_add("CPU", "%s %dc @%uMHz", model, (int)ci.cores, (unsigned)esp_rom_get_cpu_ticks_per_us());
    kf_add("Chip", "r%u.%u %s%s", (unsigned)(ci.revision / 100), (unsigned)(ci.revision % 100),
           (ci.features & CHIP_FEATURE_WIFI_BGN) ? "WiFi " : "", (ci.features & CHIP_FEATURE_BLE) ? "BLE" : "");

    size_t it = heap_caps_get_total_size(MALLOC_CAP_INTERNAL), ifr = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    kf_add("RAM", "%uK/%uK", (unsigned)((it - ifr) / 1024), (unsigned)(it / 1024));
    size_t pt = heap_caps_get_total_size(MALLOC_CAP_SPIRAM), pf = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    if (pt) kf_add("PSRAM", "%uK/%uK", (unsigned)((pt - pf) / 1024), (unsigned)(pt / 1024));
    else    kf_add("PSRAM", "none");

    uint32_t flash = 0;
    esp_flash_get_physical_size(nullptr, &flash);
    kf_add("Flash", "%u MB", (unsigned)(flash / (1024 * 1024)));

    size_t tot = 0, usd = 0;
    if (k85_fs_info(&tot, &usd)) kf_add("Disk", "%uK/%uK", (unsigned)(usd / 1024), (unsigned)(tot / 1024));
    else                         kf_add("Disk", "n/a");

    const esp_partition_t *rp = esp_ota_get_running_partition();
    kf_add("Slot", "%s", rp ? rp->label : "?");
    kf_add("Display", "%dx%d", (int)M5.Display.width(), (int)M5.Display.height());

    bool wifi = k85_wifi_is_connected();
    kf_add("WiFi", "%s", wifi ? g_config.wifi_ssid : "off");
    kf_add("IP", "%s", wifi ? k85_wifi_get_ip_str() : "-");
    wifi_ap_record_t ap;
    if (wifi && esp_wifi_sta_get_ap_info(&ap) == ESP_OK) kf_add("Signal", "%d dBm", (int)ap.rssi);
    else                                                  kf_add("Signal", "-");
    kf_add("BT", "BLE %s", g_config.bt_disabled ? "off" : "on");

    int b = k85_get_battery();
    if (b >= 0) kf_add("Battery", "%d%%", b); else kf_add("Battery", "n/a");
    kf_add("Time", "%s", k85_get_time_str());
}

// draws one page, returns the number of pages
static int kf_draw(int &page) {
    auto &d = M5.Display;
    uint32_t bg = k85_get_bg(), fg = k85_get_fg(), accent = k85_get_accent();
    int w = d.width(), h = d.height();
    bool wide = w >= 200;
    d.fillScreen(bg); k85_ny_scene_lite(); /* K85NY10 */
    d.setTextSize(1);

    int tx, ty, py, px;
    if (wide) { draw_capybara(4, 8); tx = 64; ty = 6; px = 4; py = 56; }
    else      { draw_capybara((w - 54) / 2, 2); tx = 4; ty = 54; px = (w - 48) / 2; py = 46; }

    static const uint32_t pal[8] = {0x000000, 0xFF0000, 0x00FF00, 0xFFFF00, 0x0000FF, 0xFF00FF, 0x00FFFF, 0xFFFFFF};
    for (int i = 0; i < 8; i++) d.fillRect(px + i * 6, py, 6, 5, pal[i]);
    d.drawRect(px, py, 6, 5, fg);

    char head[40], sep[40];
    snprintf(head, sizeof(head), "%.12s@k85os", k85_get_device_name());
    size_t hl = strlen(head);
    memset(sep, '-', hl);
    sep[hl] = 0;
    d.setCursor(tx, ty);     d.setTextColor(accent, bg); d.print(head);
    d.setCursor(tx, ty + 9); d.setTextColor(fg, bg);     d.print(sep);

    int y0 = ty + 20;
    int per = (h - y0 - 11) / 9;
    if (per < 1) per = 1;
    int pages = (s_kf_n + per - 1) / per;
    if (pages < 1) pages = 1;
    if (page >= pages) page = pages - 1;
    if (page < 0) page = 0;

    int y = y0;
    for (int i = page * per; i < s_kf_n && i < (page + 1) * per; i++) {
        char key[16], val[48];
        snprintf(key, sizeof(key), "%s: ", s_kf[i].k);
        int vmax = (w - tx) / 6 - (int)strlen(key);
        snprintf(val, sizeof(val), "%.*s", vmax > 0 ? vmax : 1, s_kf[i].v);
        d.setCursor(tx, y); d.setTextColor(accent, bg); d.print(key);
        d.setTextColor(fg, bg); d.print(val);
        y += 9;
    }

    char foot[32];
    if (pages > 1) snprintf(foot, sizeof(foot), "A/B %d/%d  A+B=exit", page + 1, pages);
    else           snprintf(foot, sizeof(foot), "A+B=exit");
    d.setCursor(tx, h - 9);
    d.setTextColor(0x888888, bg);
    d.print(foot);
    return pages;
}

static void run_kfetch(void) {
    k85_wait_ab_release();
    int page = 0, pages = 1;
    bool redraw = true;
    uint32_t last = 0;
    while (true) {
        k85_input_update();
        if (k85_ab_held(500)) { k85_wait_ab_release(); return; }
        bool both = k85_btn_a_is_down() && k85_btn_b_is_down();
        if (!both) {
            if (k85_btn_b_pressed()) { page++; if (page >= pages) page = 0; redraw = true; }
            if (k85_btn_a_pressed()) { page--; if (page < 0) page = pages - 1; redraw = true; }
        }
        uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
        if (redraw || now - last >= 1000) {
            redraw = false;
            last = now;
            kf_build();
            pages = kf_draw(page);
        }
        vTaskDelay(pdMS_TO_TICKS(40));
    }
}
// ============================ cmatrix ============================
static void run_matrix(void) {
    auto &d = M5.Display;
    const int cw = 6, ch = 8;
    int w = d.width(), h = d.height();
    int cols = w / cw;
    if (cols > 48) cols = 48;
    int rows = h / ch;
    if (rows < 1) rows = 1;
    static int head[48], trail[48], speed[48], tick[48];

    d.fillScreen(0x000000);
    d.setTextSize(1);
    for (int c = 0; c < cols; c++) {
        head[c] = -(int)(esp_random() % (uint32_t)rows);
        trail[c] = 5 + (int)(esp_random() % 10);
        speed[c] = 1 + (int)(esp_random() % 3);
        tick[c] = 0;
    }
    k85_wait_ab_release();
    char s[2] = {0, 0};
    while (true) {
        k85_input_update();
        if (k85_ab_held(500)) { k85_wait_ab_release(); return; }
        for (int c = 0; c < cols; c++) {
            if (++tick[c] < speed[c]) continue;
            tick[c] = 0;
            head[c]++;
            int x = c * cw;
            if (head[c] >= 0 && head[c] < rows) {
                s[0] = (char)(33 + esp_random() % 94);
                d.setTextColor(0xCCFFCC, 0x000000);
                d.setCursor(x, head[c] * ch);
                d.print(s);
            }
            int p = head[c] - 1;
            if (p >= 0 && p < rows) {
                s[0] = (char)(33 + esp_random() % 94);
                d.setTextColor(0x00C040, 0x000000);
                d.setCursor(x, p * ch);
                d.print(s);
            }
            int e = head[c] - trail[c];
            if (e >= 0 && e < rows) d.fillRect(x, e * ch, cw, ch, 0x000000);
            if (e >= rows) {
                head[c] = -(int)(esp_random() % 8);
                trail[c] = 5 + (int)(esp_random() % 10);
                speed[c] = 1 + (int)(esp_random() % 3);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(35));
    }
}

// ============================ fortune | cowsay ============================
static const char *const FORTUNES[] = {
    "There is no place like 127.0.0.1.",
    "sudo make me a sandwich.",
    "It works on my machine.",
    "Keep it simple, stupid.",
    "rm -rf is forever.",
    "Have you tried turning it off and on again?",
    "Talk is cheap. Show me the code.",
    "Premature optimization is the root of all evil.",
    "Real programmers use butterflies.",
    "Don't panic.",
    "A watched build never finishes.",
    "Everything is a file.",
    "Release early, release often.",
    "Make it work, make it right, make it fast.",
};
#define FORTUNE_COUNT (int)(sizeof(FORTUNES) / sizeof(FORTUNES[0]))

static void draw_cowsay(const char *text) {
    auto &d = M5.Display;
    uint32_t bg = k85_get_bg(), fg = k85_get_fg(), accent = k85_get_accent();
    int w = d.width();
    int max_chars = (w - 12) / 6 - 4;
    if (max_chars > 28) max_chars = 28;
    if (max_chars < 10) max_chars = 10;

    char lines[5][32];
    int n = 0, widest = 0;
    int len = (int)strlen(text), pos = 0;
    while (pos < len && n < 5) {
        int take = len - pos;
        if (take > max_chars) {
            take = max_chars;
            int sp = take;
            while (sp > 0 && text[pos + sp] != ' ') sp--;
            if (sp > 0) take = sp;
        }
        if (take > 31) take = 31;
        memcpy(lines[n], text + pos, (size_t)take);
        lines[n][take] = 0;
        if (take > widest) widest = take;
        pos += take;
        while (pos < len && text[pos] == ' ') pos++;
        n++;
    }

    d.fillScreen(bg); k85_ny_scene_lite(); /* K85NY10 */
    d.setTextSize(1);
    d.setTextColor(fg, bg);
    int y = 6, x = 4;
    char bar[40], row[48];

    memset(bar, '_', (size_t)widest + 2); bar[widest + 2] = 0;
    snprintf(row, sizeof(row), " %s", bar);
    d.setCursor(x, y); d.print(row); y += 10;
    for (int i = 0; i < n; i++) {
        char l = '|', r = '|';
        if (n == 1) { l = '<'; r = '>'; }
        else if (i == 0) { l = '/'; r = '\\'; }
        else if (i == n - 1) { l = '\\'; r = '/'; }
        snprintf(row, sizeof(row), "%c %-*s %c", l, widest, lines[i], r);
        d.setCursor(x, y); d.print(row); y += 10;
    }
    memset(bar, '-', (size_t)widest + 2); bar[widest + 2] = 0;
    snprintf(row, sizeof(row), " %s", bar);
    d.setCursor(x, y); d.print(row); y += 10;

    d.setTextColor(accent, bg);
    static const char *const cow[5] = {
        "  \\  ^__^",
        "   \\ (oo)\\___",
        "     (__)\\   )\\/\\",
        "         ||--w |",
        "         ||    ||",
    };
    for (int i = 0; i < 5; i++) { d.setCursor(x, y); d.print(cow[i]); y += 10; }
}

static void run_fortune(void) {
    int idx = (int)(esp_random() % (uint32_t)FORTUNE_COUNT);
    bool redraw = true;
    k85_wait_ab_release();
    while (true) {
        k85_input_update();
        if (k85_ab_held(500)) { k85_wait_ab_release(); return; }
        if (k85_btn_a_pressed() || k85_btn_b_pressed()) {
            idx = (idx + 1 + (int)(esp_random() % (uint32_t)(FORTUNE_COUNT - 1))) % FORTUNE_COUNT;
            redraw = true;
        }
        if (redraw) { redraw = false; draw_cowsay(FORTUNES[idx]); }
        vTaskDelay(pdMS_TO_TICKS(40));
    }
}

// ============================ cal ============================
static void run_cal(void) {
    time_t now = time(nullptr);
    struct tm t;
    localtime_r(&now, &t);
    if (t.tm_year + 1900 < 2024) {
        k85_show_message("Time not set\nConnect WiFi (NTP)\nA+B=back");
        wait_exit();
        return;
    }
    static const char *const months[12] = {"January", "February", "March", "April", "May", "June",
                                           "July", "August", "September", "October", "November", "December"};
    static const int dim[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int y = t.tm_year + 1900, m = t.tm_mon;
    int days = dim[m];
    if (m == 1 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) days = 29;
    int first = ((t.tm_wday - (t.tm_mday - 1)) % 7 + 7) % 7;      // weekday of the 1st, 0 = Sunday

    auto &d = M5.Display;
    uint32_t bg = k85_get_bg(), fg = k85_get_fg(), accent = k85_get_accent();
    int w = d.width();
    d.fillScreen(bg); k85_ny_scene_lite(); /* K85NY10 */
    d.setTextSize(1);

    char title[32];
    snprintf(title, sizeof(title), "%s %d", months[m], y);
    d.setTextColor(accent, bg);
    d.setCursor((w - (int)strlen(title) * 6) / 2, 6);
    d.print(title);

    int x0 = (w - 120) / 2;
    static const char *const wd[7] = {"Su", "Mo", "Tu", "We", "Th", "Fr", "Sa"};
    d.setTextColor(0x888888, bg);
    for (int i = 0; i < 7; i++) { d.setCursor(x0 + i * 18, 24); d.print(wd[i]); }

    for (int day = 1; day <= days; day++) {
        int col = (first + day - 1) % 7, row = (first + day - 1) / 7;
        int x = x0 + col * 18, yy = 38 + row * 12;
        char num[16];
        snprintf(num, sizeof(num), "%2d", day);
        if (day == t.tm_mday) {
            d.fillRect(x - 2, yy - 2, 16, 11, accent);
            d.setTextColor(bg, accent);
        } else {
            d.setTextColor(fg, bg);
        }
        d.setCursor(x, yy);
        d.print(num);
    }
    k85_wait_ab_release();
    wait_exit();
}

// ============================ menu ============================
void k85_run_linux_menu(void) {
    static const char *const items[] = {"kfetch", "cmatrix", "fortune | cowsay", "cal", "top", "Back"};
    const int count = (int)(sizeof(items) / sizeof(items[0]));
    while (true) {
        int idx = k85_run_list_menu("CAPY", items, count, nullptr);
        if (idx < 0 || idx == count - 1) return;
        switch (idx) {
            case 0: run_kfetch(); break;
            case 1: run_matrix(); break;
            case 2: run_fortune(); break;
            case 3: run_cal(); break;
            case 4: k85_run_task_manager(); break;
            default: break;
        }
    }
}