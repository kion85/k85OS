#include "config.h"
#include "core/profiles.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "esp_log.h"
#include "esp_littlefs.h"
#include "cJSON.h"
#include "mbedtls/aes.h"
#include "mbedtls/sha256.h"
#include "esp_wifi.h"
#include "esp_random.h"
#include "esp_mac.h"
#include "nvs_flash.h"
#include "nvs.h"

static const char *TAG = "k85_cfg";

// ============================ LittleFS ============================
static bool s_fs_fixable = false;   // K85FS1: mount failed with ESP_FAIL (damaged filesystem), formatting may help
#include "esp_partition.h"
#include <cstring>
// K85FS2: a partition that holds no LittleFS at all (a freshly flashed stick, M5Burner, the area of another firmware) is formatted without asking:
// there is nothing of ours to lose. A damaged LittleFS (its superblock "littlefs" is there) is still never formatted silently.
static bool fs_has_littlefs(void) {
    const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, K85_LITTLEFS_PART_LABEL);
    if (!p) return true;   // unknown: be careful, the boot screen asks
    uint8_t b[16];
    for (int blk = 0; blk < 2; blk++) {
        if (esp_partition_read(p, (size_t)blk * 4096, b, sizeof(b)) == ESP_OK && memcmp(b + 8, "littlefs", 8) == 0) return true;
    }
    return false;
}

bool k85_fs_init(void) {
    esp_vfs_littlefs_conf_t conf = {
        .base_path = K85_LITTLEFS_BASE_PATH,
        .partition_label = K85_LITTLEFS_PART_LABEL,
        .format_if_mount_failed = false,   // K85FS1: never format silently, the boot screen asks first
        .dont_mount = false,
    };
    esp_err_t err = esp_vfs_littlefs_register(&conf);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "LittleFS mount failed: %s", esp_err_to_name(err));
        s_fs_fixable = (err != ESP_ERR_NOT_FOUND);   // K85FS2: the library does not always return ESP_FAIL; any mount failure of an existing partition can be repaired
        static bool s_fs_auto = false;
        if (s_fs_fixable && !s_fs_auto && !fs_has_littlefs()) {
            s_fs_auto = true;
            ESP_LOGW(TAG, "no LittleFS on the partition: formatting it");
            if (esp_littlefs_format(K85_LITTLEFS_PART_LABEL) == ESP_OK) return k85_fs_init();
        }
        return false;
    }
    if (!esp_littlefs_mounted(K85_LITTLEFS_PART_LABEL)) {
        ESP_LOGE(TAG, "LittleFS not mounted");
        return false;
    }
    size_t total = 0, used = 0;
    if (esp_littlefs_info(K85_LITTLEFS_PART_LABEL, &total, &used) == ESP_OK) {
        ESP_LOGI(TAG, "LittleFS OK, used=%uB / total=%uB", (unsigned)used, (unsigned)total);
    }
    return true;
}

bool k85_fs_can_format(void) { return s_fs_fixable; }
bool k85_fs_format_and_mount(void) {
    if (esp_littlefs_format(K85_LITTLEFS_PART_LABEL) != ESP_OK) return false;
    return k85_fs_init();
}

bool k85_fs_info(size_t *total_bytes, size_t *used_bytes) {
    return esp_littlefs_info(K85_LITTLEFS_PART_LABEL, total_bytes, used_bytes) == ESP_OK;
}

k85_config_t g_config;

// ============================ defaults ============================
void k85_config_defaults(k85_config_t *cfg) {
    memset(cfg, 0, sizeof(*cfg));
    cfg->theme_idx        = 0;
    cfg->battery_mode_idx = 1;
    cfg->brightness_active = 80;
    cfg->device_name_idx  = 0;
    cfg->rotation         = 1;
    cfg->bootstyle_idx    = 0;
    cfg->kb_layout        = 0;
    cfg->sound_volume     = 20;
    cfg->utc_offset       = 3; // MSK по умолчанию
    cfg->ota_locked = false;
    cfg->wifi_disabled = false;
    cfg->bt_disabled = false;
    cfg->ota_bg_check_enabled = true;
    cfg->mqtt_autostart = false;
    cfg->lock_enabled = false;
    cfg->lock_password[0] = 0;
    cfg->post_beep_enabled = true;
    cfg->alarm_volume_idx = 2; // High по умолчанию
    cfg->sound_muted = false;
    cfg->voice_auto_dl = true;   // K85VOICE2
    cfg->voice_dl_block = false;
    cfg->voice_volume = 55;
    cfg->voice_speed = 1;
    cfg->sb_flags = 0x3; // по умолчанию: battery% + time
    cfg->sb_bg_color = 0xFFFFFFFF;
    cfg->ap_channel = 1;
    cfg->ap_open = false;
    cfg->bg_gradient_enabled = false;
    cfg->ny_theme_done = false;
    cfg->ny_prev_theme = -1;   // K85NY15   // K85NY13
    cfg->ny_mode = 0;   // K85NY5
    cfg->menu_ui_style = 0;
    cfg->bios_ui_style = 0;
    cfg->sleep_wake_mode = 0;
    cfg->lock_shape = 0;
    cfg->lock_particle_color = 0xFFFFFFFF;
    cfg->grub_enabled = true;
    cfg->default_boot_choice = 0;
    cfg->bios_bg_color = 0xFFFFFFFF;
    cfg->bios_hl_color = 0xFFFFFFFF;
    cfg->bios_text_color = 0xFFFFFFFF;
    cfg->bios_selection_style = 0;
    cfg->wifi_saved       = false;
    cfg->wifi_networks_count = 0;

    cfg->ssh_enabled = false;
    cfg->ssh_username[0] = 0;
    cfg->ssh_password_hash[0] = 0;

    k85_profiles_defaults(cfg->profiles);
    cfg->active_profile_idx = 0;
    cfg->totp_entries_count = 0;
    cfg->pwmgr_master_verifier[0] = 0;
    cfg->pw_entries_count = 0;
    cfg->mqtt_broker_uri[0] = 0;
    cfg->mqtt_client_id[0] = 0;
    cfg->mqtt_username[0] = 0;
    cfg->mqtt_password[0] = 0;
    cfg->font_idx = 0;
    // high_scores, step_count, step_record, step_date вЂ” СѓР¶Рµ 0/""
}

// ============================ JSON <-> struct ============================

// ============================ Шифрование паролей WiFi на диске ============================
// Ключ выводится из MAC-адреса устройства (SHA-256), пароли хранятся в JSON
// зашифрованными (AES-128-CBC), в рантайме g_config всегда содержит plaintext
// (нужен для esp_wifi_connect). Честно: ключ вычисляется тем же алгоритмом,
// что известен из исходников прошивки — это защита от простого чтения JSON
// "как есть", а не от продвинутого реверс-инжиниринга дампа флеша целиком.
// Секретная добавка к ключу - генерируется один раз на устройстве и
// хранится в NVS (не в LittleFS, недостижима через cat/ls/веб-менеджер).
// Без неё ключ AES был бы полностью выводим из MAC-адреса + публичной
// строки в открытом исходном коде - то есть вычислим кем угодно.
static void get_or_create_pepper(unsigned char pepper_out[16]) {
    // ВАЖНО: k85_config_load() вызывается раньше k85_wifi_init(), где
    // обычно и происходит nvs_flash_init() - значит на первом чтении
    // конфига NVS может быть ещё не готов. nvs_flash_init() безопасно
    // вызывать повторно (идемпотентно), поэтому гарантируем готовность
    // NVS прямо здесь, а не полагаемся на порядок вызовов в app_main.
    esp_err_t init_err = nvs_flash_init();
    if (init_err == ESP_ERR_NVS_NO_FREE_PAGES || init_err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }

    nvs_handle_t h;
    esp_err_t err = nvs_open("k85_sec", NVS_READWRITE, &h);
    if (err != ESP_OK) { memset(pepper_out, 0, 16); return; }

    size_t len = 16;
    err = nvs_get_blob(h, "wifi_pepper", pepper_out, &len);
    if (err != ESP_OK || len != 16) {
        esp_fill_random(pepper_out, 16);
        nvs_set_blob(h, "wifi_pepper", pepper_out, 16);
        nvs_commit(h);
    }
    nvs_close(h);
}

static void get_aes_key(unsigned char key_out[16]) {
    uint8_t mac[6];
    if (esp_read_mac(mac, ESP_MAC_WIFI_STA) != ESP_OK) memset(mac, 0, sizeof(mac));   // K85PW2: eFuse MAC, independent of the WiFi driver state (same value as before)

    unsigned char pepper[16];
    get_or_create_pepper(pepper);

    unsigned char hash[32];
    char salt[] = "k85os-wifi-store-v1";
    unsigned char input[6 + sizeof(salt) + 16];
    memcpy(input, mac, 6);
    memcpy(input + 6, salt, sizeof(salt));
    memcpy(input + 6 + sizeof(salt), pepper, 16);
    mbedtls_sha256(input, sizeof(input), hash, 0);
    memcpy(key_out, hash, 16);
}

static void bytes_to_hex(const unsigned char *data, size_t len, char *out) {
    for (size_t i = 0; i < len; i++) snprintf(out + i * 2, 3, "%02x", data[i]);
}

static bool hex_to_bytes(const char *hex, unsigned char *out, size_t out_max, size_t *out_len) {
    size_t hlen = strlen(hex);
    if (hlen % 2 != 0 || hlen / 2 > out_max) return false;
    for (size_t i = 0; i < hlen / 2; i++) {
        char byte_str[3] = { hex[i * 2], hex[i * 2 + 1], 0 };
        out[i] = (unsigned char)strtoul(byte_str, nullptr, 16);
    }
    *out_len = hlen / 2;
    return true;
}

// Шифрует plaintext (до 64 байт) -> hex-строка [16 байт IV][шифртекст] в out (нужно >= 224 байт)
static void encrypt_to_hex(const char *plaintext, char *out, size_t out_size) {
    if (!plaintext[0]) { out[0] = 0; return; }

    unsigned char key[16];
    get_aes_key(key);

    unsigned char buf[80] = {0};
    size_t plen = strlen(plaintext);
    if (plen > 64) plen = 64;
    memcpy(buf, plaintext, plen);

    size_t padded_len = ((plen / 16) + 1) * 16;
    if (out_size < 32 + padded_len * 2 + 1) { out[0] = 0; return; }   // K85PW1: never write past the caller buffer
    unsigned char pad_val = (unsigned char)(padded_len - plen);
    for (size_t i = plen; i < padded_len; i++) buf[i] = pad_val;

    unsigned char iv[16];
    esp_fill_random(iv, sizeof(iv)); // случайный IV на каждую строку — убирает детерминизм шифра

    unsigned char iv_for_crypt[16];
    memcpy(iv_for_crypt, iv, 16); // mbedtls портит iv в процессе, шлём копию

    mbedtls_aes_context aes;
    mbedtls_aes_init(&aes);
    mbedtls_aes_setkey_enc(&aes, key, 128);
    unsigned char cipher[80];
    mbedtls_aes_crypt_cbc(&aes, MBEDTLS_AES_ENCRYPT, padded_len, iv_for_crypt, buf, cipher);
    mbedtls_aes_free(&aes);

    bytes_to_hex(iv, 16, out);
    bytes_to_hex(cipher, padded_len, out + 32);
    out[32 + padded_len * 2] = 0;
}

// Дешифрует [16 байт IV][шифртекст] обратно в plaintext
static void decrypt_from_hex(const char *hex, char *out, size_t out_size) {
    out[0] = 0;
    if (!hex || !hex[0]) return;

    size_t hlen = strlen(hex);
    if (hlen < 32) return; // старый формат без IV (до этого обновления) — пропускаем, пароль придётся ввести заново

    unsigned char iv[16];
    size_t iv_len = 0;
    char iv_hex[33];
    memcpy(iv_hex, hex, 32);
    iv_hex[32] = 0;
    if (!hex_to_bytes(iv_hex, iv, sizeof(iv), &iv_len) || iv_len != 16) return;

    unsigned char cipher[80];
    size_t clen = 0;
    if (!hex_to_bytes(hex + 32, cipher, sizeof(cipher), &clen)) return;
    if (clen == 0 || clen % 16 != 0) return;

    unsigned char key[16];
    get_aes_key(key);

    mbedtls_aes_context aes;
    mbedtls_aes_init(&aes);
    mbedtls_aes_setkey_dec(&aes, key, 128);
    unsigned char plain[80];
    mbedtls_aes_crypt_cbc(&aes, MBEDTLS_AES_DECRYPT, clen, iv, cipher, plain);
    mbedtls_aes_free(&aes);

    unsigned char pad_val = plain[clen - 1];
    if (pad_val == 0 || pad_val > 16 || pad_val > clen) { out[0] = 0; return; }   // K85PW1: wrong key or damaged data gives nothing instead of garbage
    size_t plain_len = clen - pad_val;
    if (plain_len >= out_size) plain_len = out_size - 1;
    memcpy(out, plain, plain_len);
    out[plain_len] = 0;
}
static bool s_plain_out = false;   // K85ENC2: true only while the backup export builds a JSON with plain secrets
// K85ENC1: config secrets are stored as "enc1:" + hex(IV + AES-CBC). Plain values from old configs are still read and get encrypted on the next save.
static void enc_field(const char *plain, char *out, size_t out_size) {
    out[0] = 0;
    if (!plain || !plain[0]) return;
    if (s_plain_out || strlen(plain) > 63 || out_size < 5 + 193) { snprintf(out, out_size, "%s", plain); return; }   // too long for the cipher: keep as is, never truncate
    char hex[200];
    encrypt_to_hex(plain, hex, sizeof(hex));
    if (!hex[0]) { snprintf(out, out_size, "%s", plain); return; }
    snprintf(out, out_size, "enc1:%s", hex);
}

static void dec_field(char *dst, size_t dst_sz, const char *src) {
    if (!src) return;
    if (strncmp(src, "enc1:", 5) == 0) {
        char tmp[96];
        decrypt_from_hex(src + 5, tmp, sizeof(tmp));
        snprintf(dst, dst_sz, "%s", tmp);
        memset(tmp, 0, sizeof(tmp));
        return;
    }
    snprintf(dst, dst_sz, "%s", src);
}
static bool s_plain_in = false;   // K85FS1: true while importing a backup with plain secrets
// K85FS1: WiFi passwords are stored as hex(IV + AES-CBC) without a label (same as 9.3); read them back instead of keeping the cipher text
static void dec_wifi(char *dst, size_t dst_sz, const char *src) {
    if (!src) return;
    if (!s_plain_in && strncmp(src, "enc1:", 5) != 0) {
        size_t n = strlen(src);
        bool hex = n >= 64 && n % 2 == 0;
        for (size_t i = 0; hex && i < n; i++) { char ch = src[i]; if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F'))) hex = false; }
        if (hex) {
            char tmp[96];
            decrypt_from_hex(src, tmp, sizeof(tmp));
            if (tmp[0]) { snprintf(dst, dst_sz, "%s", tmp); memset(tmp, 0, sizeof(tmp)); return; }
        }
    }
    dec_field(dst, dst_sz, src);
}

static void set_str(char *dst, size_t dst_sz, const char *src) {
    if (src) snprintf(dst, dst_sz, "%s", src);
}

static cJSON *cfg_to_json(const k85_config_t *c) {
    cJSON *root = cJSON_CreateObject();
    if (!root) return NULL;

    cJSON_AddNumberToObject(root, "theme_idx", c->theme_idx);
    cJSON_AddNumberToObject(root, "battery_mode_idx", c->battery_mode_idx);
    cJSON_AddNumberToObject(root, "brightness_active", c->brightness_active);
    cJSON_AddNumberToObject(root, "device_name_idx", c->device_name_idx);
    cJSON_AddNumberToObject(root, "rotation", c->rotation);
    cJSON_AddNumberToObject(root, "bootstyle_idx", c->bootstyle_idx);
    cJSON_AddNumberToObject(root, "kb_layout", c->kb_layout);
    cJSON_AddNumberToObject(root, "kbd_nav_mode", c->kbd_nav_mode);
    cJSON_AddNumberToObject(root, "cursor_mode", c->cursor_mode);
    cJSON_AddBoolToObject(root, "desktop_mode", c->desktop_mode);
    cJSON_AddStringToObject(root, "alt_slot_name", c->alt_slot_name);
    cJSON_AddNumberToObject(root, "sound_volume", c->sound_volume);
    cJSON_AddNumberToObject(root, "utc_offset", c->utc_offset);
    cJSON_AddBoolToObject(root, "ota_locked", c->ota_locked);
    cJSON_AddBoolToObject(root, "wifi_disabled", c->wifi_disabled);
    cJSON_AddBoolToObject(root, "bt_disabled", c->bt_disabled);
    cJSON_AddBoolToObject(root, "ota_bg_check_enabled", c->ota_bg_check_enabled);
    cJSON_AddBoolToObject(root, "mqtt_autostart", c->mqtt_autostart);
    cJSON_AddBoolToObject(root, "lock_enabled", c->lock_enabled);
    cJSON_AddStringToObject(root, "lock_password", c->lock_password);
    cJSON_AddBoolToObject(root, "post_beep_enabled", c->post_beep_enabled);
    cJSON_AddNumberToObject(root, "alarm_volume_idx", c->alarm_volume_idx);
    cJSON_AddBoolToObject(root, "sound_muted", c->sound_muted);
    cJSON_AddNumberToObject(root, "sb_flags", (double)c->sb_flags);
    cJSON_AddNumberToObject(root, "sb_bg_color", (double)c->sb_bg_color);
    cJSON_AddNumberToObject(root, "ap_channel", c->ap_channel);
    cJSON_AddBoolToObject(root, "ap_open", c->ap_open);
    cJSON_AddBoolToObject(root, "bg_gradient_enabled", c->bg_gradient_enabled);
    cJSON_AddNumberToObject(root, "ny_mode", c->ny_mode);
    cJSON_AddBoolToObject(root, "ny_theme_done", c->ny_theme_done);
    cJSON_AddNumberToObject(root, "ny_prev_theme", c->ny_prev_theme);
    cJSON_AddNumberToObject(root, "menu_ui_style", c->menu_ui_style);
    cJSON_AddNumberToObject(root, "bios_ui_style", c->bios_ui_style);
    cJSON_AddNumberToObject(root, "boot_loader_style", c->boot_loader_style);
    cJSON_AddBoolToObject(root, "voice_auto_dl", c->voice_auto_dl);
    cJSON_AddBoolToObject(root, "voice_dl_block", c->voice_dl_block);
    cJSON_AddNumberToObject(root, "voice_volume", c->voice_volume);
    cJSON_AddNumberToObject(root, "voice_speed", c->voice_speed);
    cJSON_AddNumberToObject(root, "sleep_wake_mode", c->sleep_wake_mode);
    cJSON_AddNumberToObject(root, "lock_shape", c->lock_shape);
    cJSON_AddNumberToObject(root, "lock_particle_color", (double)c->lock_particle_color);
    cJSON_AddBoolToObject(root, "grub_enabled", c->grub_enabled);
    cJSON_AddNumberToObject(root, "default_boot_choice", c->default_boot_choice);
    cJSON_AddNumberToObject(root, "bios_bg_color", (double)c->bios_bg_color);
    cJSON_AddNumberToObject(root, "bios_hl_color", (double)c->bios_hl_color);
    cJSON_AddNumberToObject(root, "bios_text_color", (double)c->bios_text_color);
    cJSON_AddNumberToObject(root, "bios_selection_style", c->bios_selection_style);

    cJSON *hs = cJSON_CreateObject();
    cJSON_AddNumberToObject(hs, "2048",    c->high_scores.game_2048);
    cJSON_AddNumberToObject(hs, "tetris",  c->high_scores.tetris);
    cJSON_AddNumberToObject(hs, "snake",   c->high_scores.snake);
    cJSON_AddNumberToObject(hs, "gifts",   c->high_scores.gifts);   // K85GIFT1
    cJSON_AddNumberToObject(hs, "memory",  c->high_scores.memory);
    cJSON_AddNumberToObject(hs, "reaction", c->high_scores.reaction);
    cJSON_AddNumberToObject(hs, "flappy",  c->high_scores.flappy);
    cJSON_AddNumberToObject(hs, "balance", c->high_scores.balance);
    cJSON_AddNumberToObject(hs, "pong",    c->high_scores.pong);
    cJSON_AddNumberToObject(hs, "dash1", c->high_scores.dash1);
    cJSON_AddNumberToObject(hs, "dash2", c->high_scores.dash2);
    cJSON_AddNumberToObject(hs, "dash3", c->high_scores.dash3);
    cJSON_AddNumberToObject(hs, "dash4", c->high_scores.dash4);
    cJSON_AddNumberToObject(hs, "dash5", c->high_scores.dash5);
    cJSON_AddItemToObject(root, "high_scores", hs);

    cJSON *w = cJSON_CreateObject();
    cJSON_AddStringToObject(w, "ssid", c->wifi_ssid);
    char wifi_password_enc[224];
    if (s_plain_out) snprintf(wifi_password_enc, sizeof(wifi_password_enc), "%s", c->wifi_password); else encrypt_to_hex(c->wifi_password, wifi_password_enc, sizeof(wifi_password_enc));
    cJSON_AddStringToObject(w, "password", wifi_password_enc);
    cJSON_AddBoolToObject(w, "saved", c->wifi_saved);
    cJSON_AddItemToObject(root, "wifi", w);

    cJSON *nets = cJSON_CreateArray();
    for (int i = 0; i < c->wifi_networks_count && i < K85_MAX_WIFI_NETWORKS; i++) {
        cJSON *el = cJSON_CreateObject();
        cJSON_AddStringToObject(el, "ssid", c->wifi_networks[i].ssid);
        char net_pass_enc[224];
        if (s_plain_out) snprintf(net_pass_enc, sizeof(net_pass_enc), "%s", c->wifi_networks[i].password); else encrypt_to_hex(c->wifi_networks[i].password, net_pass_enc, sizeof(net_pass_enc));
        cJSON_AddStringToObject(el, "password", net_pass_enc);
        cJSON_AddItemToArray(nets, el);
    }
    cJSON_AddItemToObject(root, "wifi_networks", nets);

    cJSON *profs = cJSON_CreateArray();
    for (int i = 0; i < K85_MAX_PROFILES; i++) {
        cJSON *pel = cJSON_CreateObject();
        cJSON_AddStringToObject(pel, "name", c->profiles[i].name);
        cJSON_AddNumberToObject(pel, "theme_idx", c->profiles[i].theme_idx);
        cJSON_AddNumberToObject(pel, "brightness_active", c->profiles[i].brightness_active);
        cJSON_AddNumberToObject(pel, "sound_volume", c->profiles[i].sound_volume);
        cJSON_AddBoolToObject(pel, "sound_muted", c->profiles[i].sound_muted);
        cJSON_AddNumberToObject(pel, "battery_mode_idx", c->profiles[i].battery_mode_idx);
        cJSON_AddNumberToObject(pel, "bootstyle_idx", c->profiles[i].bootstyle_idx);
        cJSON_AddBoolToObject(pel, "bg_gradient_enabled", c->profiles[i].bg_gradient_enabled);
        cJSON_AddStringToObject(pel, "wifi_ssid", c->profiles[i].wifi_ssid);
        cJSON_AddItemToArray(profs, pel);
    }
    cJSON_AddItemToObject(root, "profiles", profs);
    cJSON_AddNumberToObject(root, "active_profile_idx", c->active_profile_idx);

    cJSON *totps = cJSON_CreateArray();
    for (int i = 0; i < c->totp_entries_count; i++) {
        cJSON *tel = cJSON_CreateObject();
        cJSON_AddStringToObject(tel, "name", c->totp_entries[i].name);
        char sec_enc[256]; enc_field(c->totp_entries[i].secret_base32, sec_enc, sizeof(sec_enc)); cJSON_AddStringToObject(tel, "secret_base32", sec_enc);
        cJSON_AddItemToArray(totps, tel);
    }
    cJSON_AddItemToObject(root, "totp_entries", totps);

    cJSON_AddStringToObject(root, "pwmgr_master_verifier", c->pwmgr_master_verifier);
    cJSON *pws = cJSON_CreateArray();
    for (int i = 0; i < c->pw_entries_count; i++) {
        cJSON *pel = cJSON_CreateObject();
        cJSON_AddStringToObject(pel, "name", c->pw_entries[i].name);
        cJSON_AddStringToObject(pel, "username", c->pw_entries[i].username);
        char iv_hex[40]; for (int b = 0; b < 16; b++) snprintf(iv_hex + b*2, 3, "%02x", c->pw_entries[i].iv[b]);
        cJSON_AddStringToObject(pel, "iv", iv_hex);
        char ct_hex[200]; for (int b = 0; b < c->pw_entries[i].ciphertext_len; b++) snprintf(ct_hex + b*2, 3, "%02x", c->pw_entries[i].ciphertext[b]);
        ct_hex[c->pw_entries[i].ciphertext_len*2] = 0;
        cJSON_AddStringToObject(pel, "ciphertext", ct_hex);
        cJSON_AddNumberToObject(pel, "ciphertext_len", c->pw_entries[i].ciphertext_len);
        cJSON_AddItemToArray(pws, pel);
    }
    cJSON_AddItemToObject(root, "pw_entries", pws);

    cJSON_AddStringToObject(root, "mqtt_broker_uri", c->mqtt_broker_uri);
    cJSON_AddStringToObject(root, "mqtt_client_id", c->mqtt_client_id);
    cJSON_AddStringToObject(root, "mqtt_username", c->mqtt_username);
    char mqtt_enc[256]; enc_field(c->mqtt_password, mqtt_enc, sizeof(mqtt_enc)); cJSON_AddStringToObject(root, "mqtt_password", mqtt_enc);
    cJSON_AddNumberToObject(root, "font_idx", c->font_idx);

    cJSON_AddBoolToObject(root, "ssh_enabled", c->ssh_enabled);
    if (s_plain_out) cJSON_AddBoolToObject(root, "secrets_plain", true);
    cJSON_AddStringToObject(root, "ssh_username", c->ssh_username);
    cJSON_AddStringToObject(root, "ssh_password_hash", c->ssh_password_hash);
    cJSON_AddBoolToObject(root, "setup_completed", c->setup_completed);

    cJSON_AddNumberToObject(root, "step_count", c->step_count);
    cJSON_AddNumberToObject(root, "step_record", c->step_record);
    cJSON_AddStringToObject(root, "step_date", c->step_date);
    return root;
}

static void cfg_from_json(cJSON *root, k85_config_t *out) {
#define GET_INT(key, field) \
    do { cJSON *_x = cJSON_GetObjectItemCaseSensitive(root, key); \
         if (_x && cJSON_IsNumber(_x)) out->field = _x->valueint; } while (0)

    GET_INT("theme_idx", theme_idx);
    GET_INT("battery_mode_idx", battery_mode_idx);
    GET_INT("brightness_active", brightness_active);
    GET_INT("device_name_idx", device_name_idx);
    GET_INT("rotation", rotation);
    GET_INT("bootstyle_idx", bootstyle_idx);
    GET_INT("kb_layout", kb_layout);
    GET_INT("kbd_nav_mode", kbd_nav_mode);
    GET_INT("cursor_mode", cursor_mode);
    { cJSON *_x = cJSON_GetObjectItemCaseSensitive(root, "desktop_mode"); if (_x) out->desktop_mode = cJSON_IsTrue(_x); }
    { cJSON *_x = cJSON_GetObjectItemCaseSensitive(root, "alt_slot_name"); if (_x && cJSON_IsString(_x)) set_str(out->alt_slot_name, sizeof(out->alt_slot_name), _x->valuestring); }
    GET_INT("sound_volume", sound_volume);
    GET_INT("utc_offset", utc_offset);
    { cJSON *_x = cJSON_GetObjectItemCaseSensitive(root, "ota_locked"); if (_x) out->ota_locked = cJSON_IsTrue(_x); }
    { cJSON *_x = cJSON_GetObjectItemCaseSensitive(root, "wifi_disabled"); if (_x) out->wifi_disabled = cJSON_IsTrue(_x); }
    { cJSON *_x = cJSON_GetObjectItemCaseSensitive(root, "bt_disabled"); if (_x) out->bt_disabled = cJSON_IsTrue(_x); }
    { cJSON *_x = cJSON_GetObjectItemCaseSensitive(root, "ota_bg_check_enabled"); if (_x) out->ota_bg_check_enabled = cJSON_IsTrue(_x); }
    { cJSON *_x = cJSON_GetObjectItemCaseSensitive(root, "mqtt_autostart"); if (_x) out->mqtt_autostart = cJSON_IsTrue(_x); }
    { cJSON *_x = cJSON_GetObjectItemCaseSensitive(root, "lock_enabled"); if (_x) out->lock_enabled = cJSON_IsTrue(_x); }
    { cJSON *_x = cJSON_GetObjectItemCaseSensitive(root, "lock_password"); if (_x && cJSON_IsString(_x)) set_str(out->lock_password, sizeof(out->lock_password), _x->valuestring); }
    { cJSON *_x = cJSON_GetObjectItemCaseSensitive(root, "post_beep_enabled"); if (_x) out->post_beep_enabled = cJSON_IsTrue(_x); }
    { cJSON *_x = cJSON_GetObjectItemCaseSensitive(root, "alarm_volume_idx"); if (_x && cJSON_IsNumber(_x)) out->alarm_volume_idx = _x->valueint; }
    { cJSON *_x = cJSON_GetObjectItemCaseSensitive(root, "sound_muted"); if (_x) out->sound_muted = cJSON_IsTrue(_x); }
    { cJSON *_x = cJSON_GetObjectItemCaseSensitive(root, "sb_flags"); if (_x && cJSON_IsNumber(_x)) out->sb_flags = (uint32_t)_x->valuedouble; }
    { cJSON *_x = cJSON_GetObjectItemCaseSensitive(root, "sb_bg_color"); if (_x && cJSON_IsNumber(_x)) out->sb_bg_color = (uint32_t)_x->valuedouble; }
    { cJSON *_x = cJSON_GetObjectItemCaseSensitive(root, "ap_channel"); if (_x && cJSON_IsNumber(_x)) out->ap_channel = _x->valueint; }
    { cJSON *_x = cJSON_GetObjectItemCaseSensitive(root, "ap_open"); if (_x) out->ap_open = cJSON_IsTrue(_x); }
    { cJSON *_x = cJSON_GetObjectItemCaseSensitive(root, "bg_gradient_enabled"); if (_x) out->bg_gradient_enabled = cJSON_IsTrue(_x); }
    { cJSON *_nt = cJSON_GetObjectItemCaseSensitive(root, "ny_theme_done"); if (_nt) out->ny_theme_done = cJSON_IsTrue(_nt); }
    { cJSON *_np = cJSON_GetObjectItemCaseSensitive(root, "ny_prev_theme"); if (_np && cJSON_IsNumber(_np)) out->ny_prev_theme = _np->valueint; }
    { cJSON *_ny = cJSON_GetObjectItemCaseSensitive(root, "ny_mode"); if (_ny && cJSON_IsNumber(_ny)) out->ny_mode = (_ny->valueint < 0 || _ny->valueint > 2) ? 0 : _ny->valueint; }
    { cJSON *_y = cJSON_GetObjectItemCaseSensitive(root, "menu_ui_style"); if (_y) out->menu_ui_style = _y->valueint; }
    { cJSON *_z = cJSON_GetObjectItemCaseSensitive(root, "bios_ui_style"); if (_z) out->bios_ui_style = _z->valueint; }
    { cJSON *_bl = cJSON_GetObjectItemCaseSensitive(root, "boot_loader_style"); if (_bl) out->boot_loader_style = _bl->valueint; }
    { cJSON *_v = cJSON_GetObjectItemCaseSensitive(root, "voice_auto_dl"); if (_v) out->voice_auto_dl = cJSON_IsTrue(_v); }
    { cJSON *_v = cJSON_GetObjectItemCaseSensitive(root, "voice_dl_block"); if (_v) out->voice_dl_block = cJSON_IsTrue(_v); }
    { cJSON *_v = cJSON_GetObjectItemCaseSensitive(root, "voice_volume"); if (_v) { int n = _v->valueint; out->voice_volume = n < 0 ? 0 : (n > 100 ? 100 : n); } }
    { cJSON *_v = cJSON_GetObjectItemCaseSensitive(root, "voice_speed"); if (_v) { int n = _v->valueint; out->voice_speed = (n < 0 || n > 2) ? 1 : n; } }
    { cJSON *_sw = cJSON_GetObjectItemCaseSensitive(root, "sleep_wake_mode"); if (_sw) out->sleep_wake_mode = _sw->valueint; }
    { cJSON *_x = cJSON_GetObjectItemCaseSensitive(root, "lock_shape"); if (_x && cJSON_IsNumber(_x)) out->lock_shape = _x->valueint; }
    { cJSON *_x = cJSON_GetObjectItemCaseSensitive(root, "lock_particle_color"); if (_x && cJSON_IsNumber(_x)) out->lock_particle_color = (uint32_t)_x->valuedouble; }
    { cJSON *_x = cJSON_GetObjectItemCaseSensitive(root, "grub_enabled"); if (_x) out->grub_enabled = cJSON_IsTrue(_x); }
    { cJSON *_x = cJSON_GetObjectItemCaseSensitive(root, "default_boot_choice"); if (_x && cJSON_IsNumber(_x)) out->default_boot_choice = _x->valueint; }
    { cJSON *_x = cJSON_GetObjectItemCaseSensitive(root, "bios_bg_color"); if (_x && cJSON_IsNumber(_x)) out->bios_bg_color = (uint32_t)_x->valuedouble; }
    { cJSON *_x = cJSON_GetObjectItemCaseSensitive(root, "bios_hl_color"); if (_x && cJSON_IsNumber(_x)) out->bios_hl_color = (uint32_t)_x->valuedouble; }
    { cJSON *_x = cJSON_GetObjectItemCaseSensitive(root, "bios_text_color"); if (_x && cJSON_IsNumber(_x)) out->bios_text_color = (uint32_t)_x->valuedouble; }
    { cJSON *_x = cJSON_GetObjectItemCaseSensitive(root, "bios_selection_style"); if (_x && cJSON_IsNumber(_x)) out->bios_selection_style = _x->valueint; }
#undef GET_INT
    if ((unsigned)out->rotation > 7u) out->rotation = 0;   // K85SEC11

    cJSON *hs = cJSON_GetObjectItemCaseSensitive(root, "high_scores");
    if (hs && cJSON_IsObject(hs)) {
#define GET_HS(key, field) \
        do { cJSON *_x = cJSON_GetObjectItemCaseSensitive(hs, key); \
             if (_x && cJSON_IsNumber(_x)) out->high_scores.field = _x->valueint; } while (0)
        GET_HS("2048", game_2048);
        GET_HS("tetris", tetris);
        GET_HS("snake", snake);
        GET_HS("gifts", gifts);
        GET_HS("memory", memory);
        GET_HS("reaction", reaction);
        GET_HS("flappy", flappy);
        GET_HS("balance", balance);
        GET_HS("pong", pong);
        GET_HS("dash1", dash1);
        GET_HS("dash2", dash2);
        GET_HS("dash3", dash3);
        GET_HS("dash4", dash4);
        GET_HS("dash5", dash5);
#undef GET_HS
    }

    cJSON *w = cJSON_GetObjectItemCaseSensitive(root, "wifi");
    if (w && cJSON_IsObject(w)) {
        cJSON *ssid = cJSON_GetObjectItemCaseSensitive(w, "ssid");
        if (ssid && cJSON_IsString(ssid)) set_str(out->wifi_ssid, sizeof(out->wifi_ssid), ssid->valuestring);
        cJSON *pass = cJSON_GetObjectItemCaseSensitive(w, "password");
        if (pass && cJSON_IsString(pass)) dec_wifi(out->wifi_password, sizeof(out->wifi_password), pass->valuestring);
        cJSON *saved = cJSON_GetObjectItemCaseSensitive(w, "saved");
        if (saved) out->wifi_saved = cJSON_IsTrue(saved);
    }

    cJSON *nets = cJSON_GetObjectItemCaseSensitive(root, "wifi_networks");
    if (nets && cJSON_IsArray(nets)) {
        out->wifi_networks_count = 0;
        int n = cJSON_GetArraySize(nets);
        for (int i = 0; i < n && out->wifi_networks_count < K85_MAX_WIFI_NETWORKS; i++) {
            cJSON *el = cJSON_GetArrayItem(nets, i);
            if (!el || !cJSON_IsObject(el)) continue;
            cJSON *s = cJSON_GetObjectItemCaseSensitive(el, "ssid");
            if (!s || !cJSON_IsString(s)) continue;
            k85_wifi_net_t *net = &out->wifi_networks[out->wifi_networks_count];
            set_str(net->ssid, sizeof(net->ssid), s->valuestring);
            cJSON *p = cJSON_GetObjectItemCaseSensitive(el, "password");
            dec_wifi(net->password, sizeof(net->password), (p && cJSON_IsString(p)) ? p->valuestring : "");
            out->wifi_networks_count++;
        }
    }

    cJSON *profs = cJSON_GetObjectItemCaseSensitive(root, "profiles");
    if (profs && cJSON_IsArray(profs)) {
        int n = cJSON_GetArraySize(profs);
        for (int i = 0; i < n && i < K85_MAX_PROFILES; i++) {
            cJSON *pel = cJSON_GetArrayItem(profs, i);
            if (!pel || !cJSON_IsObject(pel)) continue;
            k85_profile_t *p = &out->profiles[i];
            cJSON *x;
            if ((x = cJSON_GetObjectItemCaseSensitive(pel, "name")) && cJSON_IsString(x)) set_str(p->name, sizeof(p->name), x->valuestring);
            if ((x = cJSON_GetObjectItemCaseSensitive(pel, "theme_idx")) && cJSON_IsNumber(x)) p->theme_idx = x->valueint;
            if ((x = cJSON_GetObjectItemCaseSensitive(pel, "brightness_active")) && cJSON_IsNumber(x)) p->brightness_active = x->valueint;
            if ((x = cJSON_GetObjectItemCaseSensitive(pel, "sound_volume")) && cJSON_IsNumber(x)) p->sound_volume = x->valueint;
            if ((x = cJSON_GetObjectItemCaseSensitive(pel, "sound_muted"))) p->sound_muted = cJSON_IsTrue(x);
            if ((x = cJSON_GetObjectItemCaseSensitive(pel, "battery_mode_idx")) && cJSON_IsNumber(x)) p->battery_mode_idx = x->valueint;
            if ((x = cJSON_GetObjectItemCaseSensitive(pel, "bootstyle_idx")) && cJSON_IsNumber(x)) p->bootstyle_idx = x->valueint;
            if ((x = cJSON_GetObjectItemCaseSensitive(pel, "bg_gradient_enabled"))) p->bg_gradient_enabled = cJSON_IsTrue(x);
            if ((x = cJSON_GetObjectItemCaseSensitive(pel, "wifi_ssid")) && cJSON_IsString(x)) set_str(p->wifi_ssid, sizeof(p->wifi_ssid), x->valuestring);
        }
    }
    { cJSON *x = cJSON_GetObjectItemCaseSensitive(root, "active_profile_idx"); if (x && cJSON_IsNumber(x)) out->active_profile_idx = x->valueint; }
    if ((unsigned)out->active_profile_idx >= (unsigned)K85_MAX_PROFILES) out->active_profile_idx = 0;  // K85SEC11
    {
        cJSON *totps = cJSON_GetObjectItemCaseSensitive(root, "totp_entries");
        if (totps && cJSON_IsArray(totps)) {
            int n = cJSON_GetArraySize(totps);
            if (n > K85_MAX_TOTP_ENTRIES) n = K85_MAX_TOTP_ENTRIES;
            for (int i = 0; i < n; i++) {
                cJSON *tel = cJSON_GetArrayItem(totps, i);
                if (!tel || !cJSON_IsObject(tel)) continue;
                cJSON *nm = cJSON_GetObjectItemCaseSensitive(tel, "name");
                cJSON *sc = cJSON_GetObjectItemCaseSensitive(tel, "secret_base32");
                if (nm && cJSON_IsString(nm)) snprintf(out->totp_entries[i].name, sizeof(out->totp_entries[i].name), "%s", nm->valuestring);
                if (sc && cJSON_IsString(sc)) dec_field(out->totp_entries[i].secret_base32, sizeof(out->totp_entries[i].secret_base32), sc->valuestring);
            }
            out->totp_entries_count = n;
    {
        cJSON *_pw = cJSON_GetObjectItemCaseSensitive(root, "pwmgr_master_verifier");
        if (_pw && cJSON_IsString(_pw)) snprintf(out->pwmgr_master_verifier, sizeof(out->pwmgr_master_verifier), "%s", _pw->valuestring);
    }
    {
        cJSON *pws = cJSON_GetObjectItemCaseSensitive(root, "pw_entries");
        if (pws && cJSON_IsArray(pws)) {
            int n = cJSON_GetArraySize(pws);
            if (n > K85_MAX_PW_ENTRIES) n = K85_MAX_PW_ENTRIES;
            for (int i = 0; i < n; i++) {
                cJSON *pel = cJSON_GetArrayItem(pws, i);
                if (!pel || !cJSON_IsObject(pel)) continue;
                cJSON *nm = cJSON_GetObjectItemCaseSensitive(pel, "name");
                cJSON *un = cJSON_GetObjectItemCaseSensitive(pel, "username");
                cJSON *ivh = cJSON_GetObjectItemCaseSensitive(pel, "iv");
                cJSON *cth = cJSON_GetObjectItemCaseSensitive(pel, "ciphertext");
                cJSON *ctl = cJSON_GetObjectItemCaseSensitive(pel, "ciphertext_len");
                if (nm && cJSON_IsString(nm)) snprintf(out->pw_entries[i].name, sizeof(out->pw_entries[i].name), "%s", nm->valuestring);
                if (un && cJSON_IsString(un)) snprintf(out->pw_entries[i].username, sizeof(out->pw_entries[i].username), "%s", un->valuestring);
                if (ivh && cJSON_IsString(ivh)) {
                    const char *h = ivh->valuestring;
                    for (int b = 0; b < 16 && h[b*2] && h[b*2+1]; b++) {
                        char byte_str[3] = { h[b*2], h[b*2+1], 0 };
                        out->pw_entries[i].iv[b] = (uint8_t)strtoul(byte_str, nullptr, 16);
                    }
                }
                if (cth && cJSON_IsString(cth)) {
                    const char *h = cth->valuestring;
                    int hl = (int)strlen(h);
                    for (int b = 0; b < hl / 2 && b < 80; b++) {
                        char byte_str[3] = { h[b*2], h[b*2+1], 0 };
                        out->pw_entries[i].ciphertext[b] = (uint8_t)strtoul(byte_str, nullptr, 16);
                    }
                }
                if (ctl && cJSON_IsNumber(ctl)) { int k85_cl = ctl->valueint;
                    if (k85_cl < 0 || k85_cl > (int)sizeof(out->pw_entries[i].ciphertext) || (k85_cl % 16) != 0) k85_cl = 0;
                    out->pw_entries[i].ciphertext_len = k85_cl; }  // K85SEC11: ct_hex[200] in cfg_to_json would overflow
            }
            out->pw_entries_count = n;
    { cJSON *_m = cJSON_GetObjectItemCaseSensitive(root, "mqtt_broker_uri"); if (_m && cJSON_IsString(_m)) snprintf(out->mqtt_broker_uri, sizeof(out->mqtt_broker_uri), "%s", _m->valuestring); }
    { cJSON *_m = cJSON_GetObjectItemCaseSensitive(root, "mqtt_client_id"); if (_m && cJSON_IsString(_m)) snprintf(out->mqtt_client_id, sizeof(out->mqtt_client_id), "%s", _m->valuestring); }
    { cJSON *_m = cJSON_GetObjectItemCaseSensitive(root, "mqtt_username"); if (_m && cJSON_IsString(_m)) snprintf(out->mqtt_username, sizeof(out->mqtt_username), "%s", _m->valuestring); }
    { cJSON *_m = cJSON_GetObjectItemCaseSensitive(root, "mqtt_password"); if (_m && cJSON_IsString(_m)) dec_field(out->mqtt_password, sizeof(out->mqtt_password), _m->valuestring); }
    { cJSON *_f = cJSON_GetObjectItemCaseSensitive(root, "font_idx"); if (_f) out->font_idx = _f->valueint; }
        }
    }
        }
    }

    { cJSON *x = cJSON_GetObjectItemCaseSensitive(root, "ssh_enabled"); if (x) out->ssh_enabled = cJSON_IsTrue(x); }
    { cJSON *x = cJSON_GetObjectItemCaseSensitive(root, "ssh_username"); if (x && cJSON_IsString(x)) set_str(out->ssh_username, sizeof(out->ssh_username), x->valuestring); }
    { cJSON *x = cJSON_GetObjectItemCaseSensitive(root, "ssh_password_hash"); if (x && cJSON_IsString(x)) set_str(out->ssh_password_hash, sizeof(out->ssh_password_hash), x->valuestring); }
    { cJSON *x = cJSON_GetObjectItemCaseSensitive(root, "setup_completed"); if (x) out->setup_completed = cJSON_IsTrue(x); }

    cJSON *sc = cJSON_GetObjectItemCaseSensitive(root, "step_count");
    if (sc && cJSON_IsNumber(sc)) out->step_count = sc->valueint;
    cJSON *sr = cJSON_GetObjectItemCaseSensitive(root, "step_record");
    if (sr && cJSON_IsNumber(sr)) out->step_record = sr->valueint;
    cJSON *sd = cJSON_GetObjectItemCaseSensitive(root, "step_date");
    if (sd && cJSON_IsString(sd)) set_str(out->step_date, sizeof(out->step_date), sd->valuestring);
}

// РђРЅР°Р»РѕРі _deep_merge_defaults РёР· MicroPython
static void deep_merge(cJSON *dst, const cJSON *src) {
    const cJSON *item = NULL;
    cJSON_ArrayForEach(item, src) {
        if (!item->string) continue;
        cJSON *existing = cJSON_GetObjectItemCaseSensitive(dst, item->string);
        if (!existing) {
            cJSON *copy = cJSON_Duplicate(item, 1);
            if (copy) cJSON_AddItemToObject(dst, item->string, copy);
        } else if (cJSON_IsObject(item) && cJSON_IsObject(existing)) {
            deep_merge(existing, item);
        }
    }
}

// ============================ load / save ============================
bool k85_config_load(void) {
    k85_config_defaults(&g_config);

    FILE *f = fopen(CONFIG_FILE_PATH, "r");
    if (!f) {
        ESP_LOGW(TAG, "Config file not found, using defaults");
        return false;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f); if (sz <= 0 || sz > 65536) { fclose(f); ESP_LOGE(TAG, "config file size %ld is not plausible", sz); return false; }  // K85FIX5
    fseek(f, 0, SEEK_SET);
    char *buf = (char *)malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return false; }
    size_t rd = fread(buf, 1, (size_t)sz, f);
    buf[rd] = '\0';
    fclose(f);

    cJSON *root = cJSON_Parse(buf);
    free(buf);
    if (!root) {
        ESP_LOGE(TAG, "JSON parse error");
        return false;
    }

    cJSON *defaults = cfg_to_json(&g_config);
    if (defaults) {
        deep_merge(root, defaults);
        cJSON_Delete(defaults);
    }
    cfg_from_json(root, &g_config);
    cJSON_Delete(root);
    return true;
}

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
static SemaphoreHandle_t k85_cfg_save_mtx(void) { static StaticSemaphore_t k85_b; static SemaphoreHandle_t k85_m = xSemaphoreCreateMutexStatic(&k85_b); return k85_m; }   // K85SEC15: the UI, the web terminal, cron and "at" save from different tasks and shared one .tmp file
bool k85_config_save(void) {
    struct K85CfgSaveLock { K85CfgSaveLock() { xSemaphoreTake(k85_cfg_save_mtx(), portMAX_DELAY); } ~K85CfgSaveLock() { xSemaphoreGive(k85_cfg_save_mtx()); } } k85_save_lock;
    cJSON *root = cfg_to_json(&g_config);
    if (!root) return false;
    char *txt = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!txt) return false;

    char k85_tmp[128];
    snprintf(k85_tmp, sizeof(k85_tmp), "%s.tmp", CONFIG_FILE_PATH);   // K85FIX5: write a temp file, replace the config only after a complete write
    FILE *f = fopen(k85_tmp, "w");
    bool ok = false;
    if (f) {
        ok = fputs(txt, f) >= 0;
        if (fclose(f) != 0) ok = false;
    }
    cJSON_free(txt);
    if (ok) ok = (rename(k85_tmp, CONFIG_FILE_PATH) == 0);
    if (!ok) remove(k85_tmp);
    return ok;
}

// K85ENC2: backup export (secrets in plain text, the backup file itself is encrypted with the user's password) and import (secrets get re-encrypted with this device's key on save)
char *k85_config_export_plain(size_t *len) {
    xSemaphoreTake(k85_cfg_save_mtx(), portMAX_DELAY);
    s_plain_out = true;
    cJSON *root = cfg_to_json(&g_config);
    s_plain_out = false;
    xSemaphoreGive(k85_cfg_save_mtx());
    if (!root) return nullptr;
    char *txt = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!txt) return nullptr;
    size_t n = strlen(txt);
    char *out = (char *)malloc(n + 1);
    if (out) { memcpy(out, txt, n + 1); if (len) *len = n; }
    memset(txt, 0, n);
    cJSON_free(txt);
    return out;
}

bool k85_config_import_text(const char *txt) {
    if (!txt) return false;
    cJSON *root = cJSON_Parse(txt);
    if (!root || !cJSON_IsObject(root)) { if (root) cJSON_Delete(root); return false; }
    k85_config_t *tmp = (k85_config_t *)malloc(sizeof(k85_config_t));
    if (!tmp) { cJSON_Delete(root); return false; }
    k85_config_defaults(tmp);
    cJSON *defaults = cfg_to_json(tmp);
    if (defaults) { deep_merge(root, defaults); cJSON_Delete(defaults); }
    s_plain_in = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root, "secrets_plain"));
    cfg_from_json(root, tmp);
    s_plain_in = false;
    cJSON_Delete(root);
    memcpy(&g_config, tmp, sizeof(g_config));
    memset(tmp, 0, sizeof(*tmp));
    free(tmp);
    return k85_config_save();
}
// ============================ high scores ============================
int k85_get_high_score(const char *game) {
    if (!strcmp(game, "2048"))    return g_config.high_scores.game_2048;
    if (!strcmp(game, "tetris"))  return g_config.high_scores.tetris;
    if (!strcmp(game, "snake"))   return g_config.high_scores.snake;
    if (!strcmp(game, "gifts"))   return g_config.high_scores.gifts;
    if (!strcmp(game, "memory"))  return g_config.high_scores.memory;
    if (!strcmp(game, "reaction")) return g_config.high_scores.reaction;
    if (!strcmp(game, "flappy"))  return g_config.high_scores.flappy;
    if (!strcmp(game, "balance")) return g_config.high_scores.balance;
    if (!strcmp(game, "pong"))    return g_config.high_scores.pong;
    if (!strcmp(game, "dash1")) return g_config.high_scores.dash1;
    if (!strcmp(game, "dash2")) return g_config.high_scores.dash2;
    if (!strcmp(game, "dash3")) return g_config.high_scores.dash3;
    if (!strcmp(game, "dash4")) return g_config.high_scores.dash4;
    if (!strcmp(game, "dash5")) return g_config.high_scores.dash5;
    return 0;
}

static int *high_score_ptr(const char *game) {
    if (!strcmp(game, "2048"))    return &g_config.high_scores.game_2048;
    if (!strcmp(game, "tetris"))  return &g_config.high_scores.tetris;
    if (!strcmp(game, "snake"))   return &g_config.high_scores.snake;
    if (!strcmp(game, "gifts"))   return &g_config.high_scores.gifts;
    if (!strcmp(game, "memory"))  return &g_config.high_scores.memory;
    if (!strcmp(game, "reaction")) return &g_config.high_scores.reaction;
    if (!strcmp(game, "flappy"))  return &g_config.high_scores.flappy;
    if (!strcmp(game, "balance")) return &g_config.high_scores.balance;
    if (!strcmp(game, "pong"))    return &g_config.high_scores.pong;
    if (!strcmp(game, "dash1")) return &g_config.high_scores.dash1;
    if (!strcmp(game, "dash2")) return &g_config.high_scores.dash2;
    if (!strcmp(game, "dash3")) return &g_config.high_scores.dash3;
    if (!strcmp(game, "dash4")) return &g_config.high_scores.dash4;
    if (!strcmp(game, "dash5")) return &g_config.high_scores.dash5;
    return NULL;
}

bool k85_set_high_score_if_better(const char *game, int value) {
    int *p = high_score_ptr(game);
    if (!p) return false;
    if (value > *p) {
        *p = value;
        k85_config_save();
        return true;
    }
    return false;
}

bool k85_set_low_score_if_better(const char *game, int value) {
    int *p = high_score_ptr(game);
    if (!p) return false;
    if (*p == 0 || value < *p) {
        *p = value;
        k85_config_save();
        return true;
    }
    return false;
}

// ============================ sound ============================
int k85_get_sound_volume(void) {
    return g_config.sound_volume;
}

void k85_set_sound_volume(int v) {
    g_config.sound_volume = v;
    k85_config_save();
}














