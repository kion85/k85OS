#include "../core/remote.h"   // K85RC1
#include "../core/k85_fun.h"   // K85NY9
#include "../core/k85_ny.h"   // K85NY8
#include "settings_menu.h"
#include "list_menu.h"
#include "../system/voice.h"   // K85VOICE2
#include "look.h"
#include "config.h"
#include "theme.h"
#include "power.h"
#include "power_menu.h"
#include "core/fonts.h"
#include "sound.h"
#include "lang.h" // K85SYSLANG1
#include "input.h"
#include "device.h"
#include "step_counter.h"
#include "wifi.h"
#include "common.h"
#include "boot_screen.h"
#include "../net/ota.h"
#include "../core/version.h"
#include "text_input.h"
#include "status_bar_settings.h"
#include "lock_screen_settings.h"
#include "../core/lock_auth.h"
#include "../net/ssh_server.h"
#include "../net/firmware_flash.h"
#include "cpu_freq.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "../core/cursor.h"
#include "esp_timer.h"

#include "M5Unified.h"
#include "backup.h"
#include "usb_drive.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <cstdio>
#include <cstddef>
#include <cstring>
#include <cmath>

#define K85_SETTINGS_ITEM_COUNT 28   // K85RC1
#define K85_SETTINGS_BACK_IDX   (K85_SETTINGS_ITEM_COUNT - 1)

static const char *k85_settings_labels[K85_SETTINGS_ITEM_COUNT] = {
    "Theme", "Brightness", "Battery mode", "Boot style",
    "Device name", "Sound volume", "WiFi", "Reset steps",
    "Check for updates", "Screen lock", "Status bar", "BG gradient", "Lock screen", "Menu UI style", "CPU freq", "Power", "Font", "Keyboard nav", "Cursor", "Desktop", "Look", "Voice pack", "Backup", "USB drive", "System language", "New Year", "Remote", "Back",
};

static int s_selected = 0;
static int s_scroll_top = 0;
#define K85_SETTINGS_VISIBLE_ROWS 6

static void settings_value_str(char *out, size_t out_size, int idx) {
    switch (idx) {
        case 0: snprintf(out, out_size, "%s", k85_get_theme()->name); break;
        case 1: snprintf(out, out_size, "%d%%", g_config.brightness_active); break;
        case 2: snprintf(out, out_size, "%s", k85_battery_modes[g_config.battery_mode_idx]); break;
        case 3: {
            int bi = g_config.bootstyle_idx;
            if (bi < 0 || bi >= K85_BOOT_STYLE_COUNT) bi = 0;
            snprintf(out, out_size, "%s", k85_boot_style_names[bi]);
            break;
        }
        case 4: snprintf(out, out_size, "%s", k85_get_device_name()); break;
        case 5: snprintf(out, out_size, "%d%%", k85_get_sound_volume()); break;
        case 6:
            if (g_config.wifi_disabled) {
                out[0] = 0;
                break;
            }
            if (g_config.wifi_saved) {
                snprintf(out, out_size, "%s%s", g_config.wifi_ssid,
                         k85_wifi_is_connected() ? " (on)" : " (off)");
            } else {
                snprintf(out, out_size, "not set");
            }
            break;
        case 7: snprintf(out, out_size, "%d", g_config.step_count); break;
        case 8: snprintf(out, out_size, "v%s", K85_FW_VERSION); break;
        case 9: snprintf(out, out_size, "%s", g_config.lock_enabled ? "ON" : "OFF"); break;
        case 10: out[0] = 0; break;
        case 11: snprintf(out, out_size, "%s", g_config.bg_gradient_enabled ? "ON" : "OFF"); break;
        case 12: out[0] = 0; break;
        case 13: {
            static const char *ui_style_names[3] = {"List", "Grid", "List+Icons"};
            int s = g_config.menu_ui_style;
            if (s < 0 || s > 2) s = 0;
            snprintf(out, out_size, "%s", ui_style_names[s]);
            break;
        }
        case 14: {
            int mhz = g_config.cpu_freq_mhz;
            if (mhz != 240 && mhz != 160 && mhz != 80) mhz = 160;
            snprintf(out, out_size, "%d MHz", mhz);
            break;
        }
        case 15: out[0] = 0; break; // Power (подменю, значение не показываем)
        case 16: snprintf(out, out_size, "%s", k85_font_names[g_config.font_idx >= 0 && g_config.font_idx < K85_FONT_COUNT ? g_config.font_idx : 0]); break;
        case 17: snprintf(out, out_size, "%s", g_config.kbd_nav_mode == 1 ? "IMU (tilt)" : "Classic"); break;
        case 18: {
            static const char *cursor_names[4] = {"Off", "Receiving", "Sending", "IMU"};
            int c = g_config.cursor_mode;
            if (c < 0 || c > 3) c = 0;
            snprintf(out, out_size, "%s", cursor_names[c]);
            break;
        }
        case 19: snprintf(out, out_size, "%s", g_config.desktop_mode ? "OS" : "Firmware"); break;
        case 20: out[0] = 0; break; // Look
        case 23: out[0] = 0; break; // USB drive
        case 22: out[0] = 0; break; // Backup (submenu)
        case 21: snprintf(out, out_size, "%s", g_config.voice_dl_block ? "blocked" : (g_config.voice_auto_dl ? "auto" : "manual")); break; // Voice pack
        case 24: snprintf(out, out_size, "%s", k85_lang_ru() ? "Russian" : "English"); break; // System language
        case 25: snprintf(out, out_size, "%s", g_config.ny_mode == 1 ? "ON" : (g_config.ny_mode == 2 ? "OFF" : "Auto")); break;   // New Year
        case 26: snprintf(out, out_size, "%s", k85_remote_target_on() ? "target" : ""); break;   // K85RC1
        default: out[0] = 0;
    }
}

// Иконки для Grid / List+Icons режимов Settings.
static void draw_settings_icon_base(int cx, int cy, int r, const char *name, uint32_t col, uint32_t bg_col);
static void draw_settings_icon(int cx, int cy, int r, const char *name, uint32_t col, uint32_t bg_col) { draw_settings_icon_base(cx, cy, r, name, col, bg_col); k85_ny_hat(cx, cy, r); }   // K85NY11
static void draw_settings_icon_base(int cx, int cy, int r, const char *name, uint32_t col, uint32_t bg_col) {
    auto &d = M5.Display;
    if (!strcmp(name, "Theme")) {
        d.fillCircle(cx, cy, r, col);
        d.fillArc(cx, cy, 0, r, 0, 180, bg_col);
    } else if (!strcmp(name, "Brightness")) {
        d.fillCircle(cx, cy, r/2, col);
        for (int a = 0; a < 360; a += 45) {
            float rad = a * 3.14159f / 180.0f;
            int x1 = cx + (int)(cosf(rad) * (r/2 + 2));
            int y1 = cy + (int)(sinf(rad) * (r/2 + 2));
            int x2 = cx + (int)(cosf(rad) * r);
            int y2 = cy + (int)(sinf(rad) * r);
            d.drawLine(x1, y1, x2, y2, col);
        }
    } else if (!strcmp(name, "Battery mode")) {
        d.drawRect(cx - r, cy - r/2, r * 2 - 2, r, col);
        d.fillRect(cx + r - 2, cy - r/4, 2, r/2, col);
        d.fillRect(cx - r + 2, cy - r/2 + 2, r, r - 4, col);
    } else if (!strcmp(name, "Boot style")) {
        d.drawRoundRect(cx - r, cy - r/2, r * 2, r * 3 / 2, r/6, col);
        d.drawFastHLine(cx - r + 2, cy - r/4, r * 2 - 4, col);
    } else if (!strcmp(name, "Device name")) {
        d.drawRoundRect(cx - r, cy - r/2, r * 2 - r/3, r, r/4, col);
        d.fillCircle(cx + r - r/3, cy, 2, col);
    } else if (!strcmp(name, "Sound volume")) {
        d.fillRect(cx - r, cy - r/4, r/2, r/2, col);
        d.fillTriangle(cx - r/2, cy - r/4, cx - r/2, cy + r/4, cx, cy + r/2, col);
        d.fillTriangle(cx - r/2, cy - r/4, cx, cy - r/2, cx, cy + r/2, col);
        d.drawArc(cx + r/4, cy, r/3, r/3 + 2, 300, 60, col);
    } else if (!strcmp(name, "WiFi")) {
        d.fillRect(cx - r/2, cy + r/2 - 2, 3, 3, col);
        d.fillRect(cx - r/6, cy + r/4 - 2, 3, r/2, col);
        d.fillRect(cx + r/6, cy - 2, 3, r - 2, col);
    } else if (!strcmp(name, "Reset steps")) {
        d.drawArc(cx, cy, r/2, r, 30, 300, col);
        d.fillTriangle(cx + r - 2, cy - r/3, cx + r + 3, cy - r/3, cx + r, cy - r/3 - 5, col);
    } else if (!strcmp(name, "Check for updates")) {
        d.drawRoundRect(cx - r, cy - r/3, r * 2, r, r/3, col);
        d.drawLine(cx, cy - r, cx, cy - r/4, col);
        d.drawLine(cx - r/3, cy - r/2, cx, cy - r, col);
        d.drawLine(cx + r/3, cy - r/2, cx, cy - r, col);
    } else if (!strcmp(name, "Screen lock") || !strcmp(name, "Lock screen")) {
        d.drawRoundRect(cx - r/2, cy - r/6, r, r * 2 / 3, r/6, col);
        d.drawArc(cx, cy - r/3, r/3, r/3 + 2, 180, 360, col);
    } else if (!strcmp(name, "Status bar")) {
        d.drawRoundRect(cx - r, cy - r/4, r * 2, r/2, r/4, col);
        d.fillCircle(cx - r/2, cy, 2, col);
        d.fillCircle(cx, cy, 2, col);
    } else if (!strcmp(name, "BG gradient")) {
        for (int i = 0; i < 4; i++) {
            uint8_t shade = 60 + i * 50;
            uint32_t c = ((uint32_t)shade << 16) | ((uint32_t)shade << 8) | shade;
            d.fillRect(cx - r + i * (r/2), cy - r/2, r/2, r, c);
        }
    } else if (!strcmp(name, "SSH Server")) {
        d.drawRect(cx - r, cy - r/2, r * 2, r, col);
        d.drawLine(cx - r + 4, cy - r/4, cx - r/2, cy, col);
        d.drawLine(cx - r/2, cy, cx - r + 4, cy + r/4, col);
        d.drawLine(cx - r/3, cy + r/4, cx, cy + r/4, col);
    } else if (!strcmp(name, "Menu UI style")) {
        int s = r / 2;
        d.fillRect(cx - s, cy - s, s - 2, s - 2, col);
        d.fillRect(cx, cy - s, s - 2, s - 2, col);
        d.fillRect(cx - s, cy, s - 2, s - 2, col);
        d.fillRect(cx, cy, s - 2, s - 2, col);
    } else if (!strcmp(name, "CPU freq")) {
        d.drawRect(cx - r/2, cy - r/2, r, r, col);
        for (int i = -1; i <= 1; i++) {
            d.drawLine(cx + i * r/3, cy - r/2, cx + i * r/3, cy - r, col);
            d.drawLine(cx + i * r/3, cy + r/2, cx + i * r/3, cy + r, col);
        }
    } else if (!strcmp(name, "Power")) {
        d.drawCircle(cx, cy, r, col);
        d.drawLine(cx, cy - r, cx, cy - r/3, col);
        d.drawFastHLine(cx - 2, cy - r, 4, bg_col);
    } else if (!strcmp(name, "Font")) {
        d.setTextSize(1);
        d.setCursor(cx - r/2, cy - r/3);
        d.setTextColor(col, bg_col);
        d.print("Aa");
    } else if (!strcmp(name, "Keyboard nav")) {
        d.drawRoundRect(cx - r, cy - r/2, r * 2, r, r/6, col);
        d.drawFastHLine(cx - r + 3, cy - r/6, r * 2 - 6, col);
        d.drawFastHLine(cx - r + 3, cy + r/6, r * 2 - 6, col);
    } else if (!strcmp(name, "Cursor")) {
        d.fillTriangle(cx - r/2, cy - r/2, cx - r/2, cy + r/3, cx - r/6, cy + r/6, col);
        d.fillTriangle(cx - r/2, cy + r/3, cx - r/6, cy + r/6, cx, cy + r/2, col);
    } else if (!strcmp(name, "Desktop")) {
        d.drawRect(cx - r, cy - r/2, r * 2, r * 2 / 3, col);
        d.drawFastHLine(cx - r/3, cy + r/2, r * 2 / 3, col);
    } else if (!strcmp(name, "Back")) {
        d.drawLine(cx + r/2, cy - r/2, cx - r/2, cy, col);
        d.drawLine(cx - r/2, cy, cx + r/2, cy + r/2, col);
        d.drawLine(cx - r/2, cy, cx + r, cy, col);
    } else {
        d.fillCircle(cx, cy, r/3, col);
    }
}

static void settings_clamp_scroll(int visible_rows) {
    if (s_selected < s_scroll_top) {
        s_scroll_top = s_selected;
    }
    if (s_selected >= s_scroll_top + visible_rows) {
        s_scroll_top = s_selected - visible_rows + 1;
    }
    if (s_scroll_top < 0) s_scroll_top = 0;
    int max_top = K85_SETTINGS_ITEM_COUNT - visible_rows;
    if (max_top < 0) max_top = 0;
    if (s_scroll_top > max_top) s_scroll_top = max_top;
}

static void settings_draw_plain(void) {
    settings_clamp_scroll(K85_SETTINGS_VISIBLE_ROWS);

    uint32_t bg = k85_get_bg();
    uint32_t fg = k85_get_fg();
    uint32_t accent = k85_get_accent();

    M5.Display.fillScreen(bg);
    k85_ny_scene_lite();   // K85NY9
    M5.Display.setTextSize(1);
    M5.Display.setCursor(4, 4);
    M5.Display.setTextColor(fg, bg);
    M5.Display.print("Settings");

    int y = 20;
    char val[40];
    int last_visible = s_scroll_top + K85_SETTINGS_VISIBLE_ROWS;
    if (last_visible > K85_SETTINGS_ITEM_COUNT) last_visible = K85_SETTINGS_ITEM_COUNT;

    for (int i = s_scroll_top; i < last_visible; i++) {
        bool sel = (i == s_selected);
        M5.Display.setCursor(6, y);
        M5.Display.setTextColor(sel ? accent : fg, bg);
        M5.Display.print(sel ? "> " : "  ");
        M5.Display.print(k85_settings_labels[i]);

        settings_value_str(val, sizeof(val), i);
        if (val[0]) {
            M5.Display.setCursor(140, y);
            M5.Display.print(val);
        }
        y += 14;
    }

    if (K85_SETTINGS_ITEM_COUNT > K85_SETTINGS_VISIBLE_ROWS) {
        if (s_scroll_top > 0) {
            M5.Display.setCursor(230, 20);
            M5.Display.setTextColor(0xAAAAAA, bg);
            M5.Display.print("^");
        }
        if (last_visible < K85_SETTINGS_ITEM_COUNT) {
            M5.Display.setCursor(230, 20 + (K85_SETTINGS_VISIBLE_ROWS - 1) * 14);
            M5.Display.setTextColor(0xAAAAAA, bg);
            M5.Display.print("v");
        }
    }

    M5.Display.setTextColor(0xAAAAAA, bg);
    M5.Display.setCursor(6, y + 6);
    M5.Display.print("A=next B=change/back A+B=exit");
}

// Список с иконками + значение справа (то же, что и обычный список, но с
// иконкой слева от названия - значение сохраняем, так как это важная часть
// Settings, в отличие от Tools/Games).
static void settings_draw_list_icons(void) {
    const int visible_rows = 5; // строка чуть выше, места под иконку меньше
    settings_clamp_scroll(visible_rows);

    uint32_t bg = k85_get_bg();
    uint32_t fg = k85_get_fg();
    uint32_t accent = k85_get_accent();

    M5.Display.fillScreen(bg);
    k85_ny_scene_lite();   // K85NY9
    M5.Display.setTextSize(1);
    M5.Display.setCursor(4, 4);
    M5.Display.setTextColor(accent, bg);
    M5.Display.print("Settings");

    int y = 20;
    const int line_h = 20;
    char val[40];
    int last_visible = s_scroll_top + visible_rows;
    if (last_visible > K85_SETTINGS_ITEM_COUNT) last_visible = K85_SETTINGS_ITEM_COUNT;

    for (int i = s_scroll_top; i < last_visible; i++) {
        bool sel = (i == s_selected);
        if (sel) {
            M5.Display.fillRoundRect(2, y - 2, M5.Display.width() - 4, 16, 4, accent);
        }
        uint32_t item_fg = sel ? 0x000000 : fg;
        uint32_t item_bg = sel ? accent : bg;
        draw_settings_icon(12, y + 6, 7, k85_settings_labels[i], item_fg, item_bg);

        M5.Display.setTextColor(item_fg, item_bg);
        M5.Display.setCursor(24, y + 2);
        M5.Display.print(k85_settings_labels[i]);

        settings_value_str(val, sizeof(val), i);
        if (val[0]) {
            M5.Display.setCursor(150, y + 2);
            M5.Display.print(val);
        }
        y += line_h;
    }

    M5.Display.setTextColor(0xAAAAAA, bg);
    if (s_scroll_top > 0) {
        M5.Display.setCursor(230, 20);
        M5.Display.print("^");
    }
    if (last_visible < K85_SETTINGS_ITEM_COUNT) {
        M5.Display.setCursor(230, 20 + (visible_rows - 1) * line_h);
        M5.Display.print("v");
    }
    M5.Display.setCursor(6, y + 6);
    M5.Display.print("A=next B=change/back A+B=exit");
}

// Сетка иконок, без колонки значений (как в Tools/Games) - страницы по 8
// пунктов (4x2), листаются автоматически при переходе s_selected за пределы
// текущей страницы (та же логика, что в menu.cpp/list_menu.cpp).
static void settings_draw_grid(void) {
    uint32_t bg = k85_get_bg();
    uint32_t fg = k85_get_fg();
    uint32_t accent = k85_get_accent();
    int w = M5.Display.width();
    int h = M5.Display.height();

    M5.Display.fillScreen(bg);
    k85_ny_scene_lite();   // K85NY9
    M5.Display.setTextSize(1);
    M5.Display.setCursor(4, 4);
    M5.Display.setTextColor(accent, bg);
    M5.Display.print("Settings");

    const int cols = 4;
    const int rows = 2;
    const int per_page = cols * rows;
    const int start_y = 16;
    int grid_h = h - start_y - 10;
    int cell_w = w / cols;
    int cell_h = grid_h / rows;

    int page = s_selected / per_page;
    int page_count = (K85_SETTINGS_ITEM_COUNT + per_page - 1) / per_page;
    int page_start = page * per_page;
    int page_end = page_start + per_page;
    if (page_end > K85_SETTINGS_ITEM_COUNT) page_end = K85_SETTINGS_ITEM_COUNT;

    for (int i = page_start; i < page_end; i++) {
        int local = i - page_start;
        int col = local % cols;
        int row = local / cols;
        int cx = col * cell_w + cell_w / 2;
        int cy = start_y + row * cell_h + cell_h / 2 - 6;

        bool sel = (i == s_selected);
        if (sel) {
            M5.Display.fillRoundRect(col * cell_w + 3, start_y + row * cell_h + 2,
                                      cell_w - 6, cell_h - 4, 6, accent);
        }
        uint32_t item_fg = sel ? 0x000000 : fg;
        uint32_t item_bg = sel ? accent : bg;
        draw_settings_icon(cx, cy, 12, k85_settings_labels[i], item_fg, item_bg);

        M5.Display.setTextSize(1);
        M5.Display.setTextColor(item_fg, item_bg);
        char short_label[16];
        int max_chars = (cell_w - 4) / 6;
        if (max_chars > 15) max_chars = 15;
        if (max_chars < 1) max_chars = 1;
        snprintf(short_label, sizeof(short_label), "%.*s", max_chars, k85_settings_labels[i]);
        int tx = col * cell_w + (cell_w - (int)strlen(short_label) * 6) / 2;
        if (tx < col * cell_w) tx = col * cell_w + 1;
        M5.Display.setCursor(tx, start_y + row * cell_h + cell_h - 12);
        M5.Display.print(short_label);
    }

    M5.Display.setTextColor(0xAAAAAA, bg);
    if (page_count > 1) {
        char pg[32];
        snprintf(pg, sizeof(pg), "%d/%d", page + 1, page_count);
        M5.Display.setCursor(w - (int)strlen(pg) * 6 - 4, h - 10);
        M5.Display.print(pg);
    }
}

static void settings_draw(void) {
    int style = g_config.menu_ui_style;
    switch (style) {
        case 1: settings_draw_grid(); break;
        case 2: settings_draw_list_icons(); break;
        default: settings_draw_plain(); break;
    }
}

// K85VOICE2: Settings -> Voice pack
static void settings_voice_menu(void) {
    static const char *const speed_names[3] = {"slow", "medium", "fast"};
    while (true) {
        char l0[40], l1[40], l2[40], l3[40];
        snprintf(l0, sizeof(l0), "Auto download: %s", g_config.voice_auto_dl ? "ON" : "OFF");
        snprintf(l1, sizeof(l1), "Block download: %s", g_config.voice_dl_block ? "ON" : "OFF");
        snprintf(l2, sizeof(l2), "Volume: %d%%", g_config.voice_volume);
        snprintf(l3, sizeof(l3), "Speed: %s", speed_names[(g_config.voice_speed <= 2) ? g_config.voice_speed : 1]);
        const char *items[6] = { l0, l1, l2, l3, "Download now", "Back" };
        const char *keys[6] = { nullptr, nullptr, nullptr, nullptr, nullptr, nullptr };
        int sel = k85_run_list_menu("Voice pack", items, 6, keys);
        if (sel < 0 || sel == 5) break;
        if (sel == 0) g_config.voice_auto_dl = !g_config.voice_auto_dl;
        else if (sel == 1) g_config.voice_dl_block = !g_config.voice_dl_block;
        else if (sel == 2) { int v = g_config.voice_volume + 10; g_config.voice_volume = v > 100 ? 10 : v; }
        else if (sel == 3) g_config.voice_speed = (g_config.voice_speed + 1) % 3;
        else if (sel == 4) {
            int r = k85_voice_download_now();
            k85_show_message(r == 0 ? "Voice pack download\nstarted" : r == 1 ? "Downloads are blocked\n(Block download: ON)" : r == 2 ? "Voice pack is\nalready loaded" : r == 3 ? "Connect to WiFi first" : "Download is already\nrunning");
        }
        k85_config_save();
        k85_voice_apply_settings();
    }
}

// K85SYSLANG1: Settings -> System language (the same switch as the shell "lang" command and the web page)
static void settings_language_menu(void) {
    const char *items[3] = { "English", "Russian", "Back" };
    int sel = k85_run_list_menu("System language", items, 3, nullptr);
    if (sel == 0) k85_lang_set(false);
    else if (sel == 1) k85_lang_set(true);
}

static void settings_apply_item(int idx) {
    switch (idx) {
        case 0:
            g_config.theme_idx = (g_config.theme_idx + 1) % k85_theme_count(); k85_theme_sync_boot();
            break;
        case 1:
            g_config.brightness_active += 10;
            if (g_config.brightness_active > 100) g_config.brightness_active = 10;
            M5.Display.setBrightness(g_config.brightness_active);
            break;
        case 2:
            g_config.battery_mode_idx = (g_config.battery_mode_idx + 1) % K85_BATTERY_MODE_COUNT;
            break;
        case 3:
            g_config.bootstyle_idx = (g_config.bootstyle_idx + 1) % K85_BOOT_STYLE_COUNT;
            break;
        case 4:
            g_config.device_name_idx = (g_config.device_name_idx + 1) % K85_DEVICE_NAME_COUNT;
            break;
        case 5: {
            int v = k85_get_sound_volume() + 10;
            if (v > 100) v = 0;
            k85_set_sound_volume(v);
            k85_apply_sound_volume();
            break;
        }
        case 6:
            if (g_config.wifi_disabled) {
                k85_show_message("WiFi module disabled\n(k85os-menu)");
                vTaskDelay(pdMS_TO_TICKS(1000));
                break;
            }
            if (g_config.wifi_saved) {
                k85_show_message("Connecting WiFi...");
                bool ok = k85_wifi_connect_saved();
                k85_show_message(ok ? "WiFi connected" : "WiFi failed");
                vTaskDelay(pdMS_TO_TICKS(800));
            } else {
                k85_show_message("No saved WiFi");
                vTaskDelay(pdMS_TO_TICKS(800));
            }
            break;
        case 7:
            k85_reset_step_counter();
            break;
        case 8: {
            if (!k85_wifi_is_connected()) {
                k85_show_message("Connect WiFi first\nA+B=back");
                while (true) {
                    k85_input_update();
                    if (k85_ab_held(500)) { k85_wait_ab_release(); break; }
                    vTaskDelay(pdMS_TO_TICKS(30));
                }
                break;
            }
            char ver[16];
            char url[256];
            char sig_url[256];
            k85_show_message("Checking...");
            if (!k85_ota_check_update(ver, sizeof(ver), url, sizeof(url), sig_url, sizeof(sig_url))) {
                k85_show_message("No update found\nA+B=back");
                while (true) {
                    k85_input_update();
                    if (k85_ab_held(500)) { k85_wait_ab_release(); break; }
                    vTaskDelay(pdMS_TO_TICKS(30));
                }
                break;
            }

            char confirm_msg[64];
            snprintf(confirm_msg, sizeof(confirm_msg), "Update v%s found\nB=install A+B=cancel", ver);
            k85_show_message(confirm_msg);

            bool do_install = false;
            while (true) {
                k85_input_update();
                if (k85_ab_held(500)) { k85_wait_ab_release(); do_install = false; break; }
                if (k85_btn_b_pressed()) { do_install = true; break; }
                vTaskDelay(pdMS_TO_TICKS(30));
            }
            if (!do_install) break;

            k85_show_message("Installing 0%...");
            static char progress_msg[32];
            bool ok = k85_fwflash_from_url(url, sig_url, [](int percent) {
                snprintf(progress_msg, sizeof(progress_msg), "Installing %d%%...", percent);
                k85_show_message(progress_msg);
            });
            if (ok) {
                k85_show_message("Verified & written!\nActivate via GRUB ->\nAlt Firmware\nA+B=back");
            } else {
                k85_show_message("Update failed\n(bad signature or\nnetwork error)\nA+B=back");
            }
            while (true) {
                k85_input_update();
                if (k85_ab_held(500)) { k85_wait_ab_release(); break; }
                vTaskDelay(pdMS_TO_TICKS(30));
            }
            break;
        }
        case 9: {
            if (g_config.lock_enabled) {
                k85_show_message("Disable screen lock?\nB=confirm A+B=cancel");
                while (true) {
                    k85_input_update();
                    if (k85_ab_held(500)) { k85_wait_ab_release(); goto lock_done; }
                    if (k85_btn_b_pressed()) break;
                    vTaskDelay(pdMS_TO_TICKS(30));
                }
                g_config.lock_enabled = false;
                g_config.lock_password[0] = 0;
                k85_show_message("Screen lock disabled\nA+B=back");
                while (true) {
                    k85_input_update();
                    if (k85_ab_held(500)) { k85_wait_ab_release(); break; }
                    vTaskDelay(pdMS_TO_TICKS(30));
                }
            } else {
                char pass[32] = "";
                if (k85_text_input("Set lock password:", "", pass, sizeof(pass)) && pass[0]) {
                    k85_lock_hash_password(pass, g_config.lock_password, sizeof(g_config.lock_password));
                    g_config.lock_enabled = true;
                    k85_show_message("Screen lock enabled\nA+B=back");
                    while (true) {
                        k85_input_update();
                        if (k85_ab_held(500)) { k85_wait_ab_release(); break; }
                        vTaskDelay(pdMS_TO_TICKS(30));
                    }
                }
            }
            lock_done:
            break;
        }
        case 10:
            k85_run_status_bar_settings();
            break;
        case 11:
            g_config.bg_gradient_enabled = !g_config.bg_gradient_enabled;
            break;
        case 26:   // K85RC1 Remote
            k85_remote_menu();
            break;
        case 25:   // K85NY5 New Year
            k85_ny_menu();   // K85NY8: mode + test show
            k85_config_save();
            break;
        case 12:
            k85_run_lock_screen_settings();
            break;
        case 13:
            g_config.menu_ui_style = (g_config.menu_ui_style + 1) % 3;
            break;
        case 14: {
            int new_mhz = k85_cpu_freq_cycle();
            if (new_mhz == 80) {
                k85_show_message("Warning: 80MHz may\ncause WiFi/BT issues\nA+B=back");
                while (true) {
                    k85_input_update();
                    if (k85_ab_held(500)) { k85_wait_ab_release(); break; }
                    vTaskDelay(pdMS_TO_TICKS(30));
                }
            }
            break;
        }
        case 15:
            k85_run_power_menu();
            break;
        case 16:
            g_config.font_idx = (g_config.font_idx + 1) % K85_FONT_COUNT;
            k85_apply_font(g_config.font_idx);
            break;
        case 17:
            g_config.kbd_nav_mode = (g_config.kbd_nav_mode == 0) ? 1 : 0;
            break;
        case 18:
            g_config.cursor_mode = (g_config.cursor_mode + 1) % 4;
            break;
        case 19:
            g_config.desktop_mode = !g_config.desktop_mode;
            break;
        case 20:
            k85_look_run_settings();
            break;
        case 23: k85_run_usb_drive(); break; // USB drive
        case 22: k85_run_backup_menu(); break; // Backup
        case 24: settings_language_menu(); break; // System language
        case 21:
            settings_voice_menu();
            break;
        default:
            break;
    }
    k85_config_save();
}

#define K85_SETTINGS_HOVER_DWELL_MS 120

// Хит-тест под реальную геометрию каждого из 3 стилей отрисовки Settings
// (см. settings_draw_plain/settings_draw_grid/settings_draw_list_icons).
static int settings_hit_test(void) {
    int style = g_config.menu_ui_style;
    int w = M5.Display.width();
    int h = M5.Display.height();
    int cx = k85_cursor_x();
    int cy = k85_cursor_y();

    if (style == 1) {
        const int cols = 4, rows = 2, per_page = cols * rows;
        const int start_y = 18;
        int grid_h = h - start_y - 12;
        int cell_w = w / cols;
        int cell_h = grid_h / rows;
        if (cy < start_y || cy >= start_y + grid_h) return -1;
        int col = cx / cell_w;
        int row = (cy - start_y) / cell_h;
        if (col < 0 || col >= cols || row < 0 || row >= rows) return -1;
        int page = s_selected / per_page;
        int page_start = page * per_page;
        int idx = page_start + row * cols + col;
        if (idx >= K85_SETTINGS_ITEM_COUNT) return -1;
        return idx;
    } else if (style == 2) {
        const int visible_rows = 5;
        const int line_h = 20;
        const int start_y = 20;
        settings_clamp_scroll(visible_rows);
        if (cy < start_y) return -1;
        int local = (cy - start_y) / line_h;
        if (local < 0 || local >= visible_rows) return -1;
        int idx = s_scroll_top + local;
        if (idx >= K85_SETTINGS_ITEM_COUNT) return -1;
        return idx;
    } else {
        settings_clamp_scroll(K85_SETTINGS_VISIBLE_ROWS);
        const int start_y = 20;
        const int line_h = 14;
        if (cy < start_y) return -1;
        int local = (cy - start_y) / line_h;
        if (local < 0 || local >= K85_SETTINGS_VISIBLE_ROWS) return -1;
        int idx = s_scroll_top + local;
        if (idx >= K85_SETTINGS_ITEM_COUNT) return -1;
        return idx;
    }
}

void k85_run_settings_menu(void) {
    s_selected = 0;
    s_scroll_top = 0;
    settings_draw();

    bool cursor_mode = k85_cursor_active();
    if (cursor_mode) k85_cursor_reset();
    int pending_hover = -1;
    int64_t pending_hover_since = 0;
    int64_t edge_last_us = 0;
    #define K85_SETTINGS_EDGE_COOLDOWN_MS 250

    while (true) {
        k85_input_update();

        if (k85_ab_held(500)) {
            k85_wait_ab_release();
            k85_config_save();
            return;
        }

        if (cursor_mode) {
            k85_cursor_update();
            int hover = settings_hit_test();
            int64_t now = esp_timer_get_time();
            if (hover >= 0) {
                if (hover != pending_hover) {
                    pending_hover = hover;
                    pending_hover_since = now;
                } else if ((now - pending_hover_since) >= K85_SETTINGS_HOVER_DWELL_MS * 1000) {
                    s_selected = hover;
                }
            } else {
                pending_hover = -1;
                // Курсор ушёл за пределы видимого окна списка - докручиваем
                // список ему навстречу (grid не скроллится построчно - пропускаем).
                int style = g_config.menu_ui_style;
                if (style != 1 && (now - edge_last_us) >= K85_SETTINGS_EDGE_COOLDOWN_MS * 1000) {
                    int start_y = 20;
                    int visible_rows = (style == 2) ? 5 : K85_SETTINGS_VISIBLE_ROWS;
                    int line_h = (style == 2) ? 20 : 14;
                    int cy = k85_cursor_y();
                    int list_bottom = start_y + visible_rows * line_h;
                    if (cy >= list_bottom && s_scroll_top < K85_SETTINGS_ITEM_COUNT - visible_rows) {
                        s_scroll_top++;
                        s_selected = s_scroll_top + visible_rows - 1;
                        edge_last_us = now;
                    } else if (cy < start_y && s_scroll_top > 0) {
                        s_scroll_top--;
                        s_selected = s_scroll_top;
                        edge_last_us = now;
                    }
                }
            }
            settings_draw();
            k85_cursor_draw();

            if (k85_btn_a_pressed()) {
                k85_wake_screen();
                if (s_selected == K85_SETTINGS_BACK_IDX) {
                    k85_config_save();
                    return;
                }
                settings_apply_item(s_selected);
                settings_draw();
                k85_cursor_draw();
            }

            vTaskDelay(pdMS_TO_TICKS(30));
            continue;
        }

        if (k85_btn_a_pressed()) {
            s_selected = (s_selected + 1) % K85_SETTINGS_ITEM_COUNT;
            settings_draw();
        }
        const int k85_bk = k85_a_hold_back(2);   // K85BACK1: hold A = step back
        if (k85_bk > 0) {
            s_selected = ((s_selected - k85_bk) % K85_SETTINGS_ITEM_COUNT + K85_SETTINGS_ITEM_COUNT) % K85_SETTINGS_ITEM_COUNT;
            settings_draw();
        }

        if (k85_btn_b_pressed()) {
            if (s_selected == K85_SETTINGS_BACK_IDX) {
                k85_config_save();
                return;
            }
            settings_apply_item(s_selected);
            settings_draw();
        }

        vTaskDelay(pdMS_TO_TICKS(30));
    }
}

// K85_SSH_REMOVED
