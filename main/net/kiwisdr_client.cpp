#include "../core/k85_fun.h"   // K85NY9
#include "kiwisdr_client.h"
#include "esp_attr.h"
#include "list_menu.h"
#include "text_input.h"
#include "common.h"
#include "input.h"
#include "log.h"
#include "theme.h"
#include "battery.h"
#include "status_bar.h"

#include "M5Unified.h"
#include "esp_websocket_client.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "esp_log.h" // K85BUG5: mirror key events to serial (tag kiwi)

#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cmath>

struct K85KiwiPreset { const char *name; const char *host; int port; };

static const K85KiwiPreset K85_KIWI_PRESETS[] = {
    { "OK2KYJ (Czech)",       "sdr.ok2kyj.cz",              8073 },
    { "Warszawa (Poland)",    "warszawa.proxy.kiwisdr.com", 8073 },
    { "K1VL (USA)",           "sdr.k1vl.com",                8073 },
    { "F5NKP (France)",       "f5nkp.freeboxos.fr",          8073 },
    { "SDR.DDNS.NET",         "sdr.ddns.net",                8073 },
};
#define K85_KIWI_PRESET_COUNT (int)(sizeof(K85_KIWI_PRESETS) / sizeof(K85_KIWI_PRESETS[0]))

#define K85_KIWI_AUDIO_BUF_SAMPLES 1024
#define K85_KIWI_NBUF 8
#define K85_KIWI_RETUNE_REPEAT_MS 150
#define K85_KIWI_DOUBLE_TAP_WINDOW_US 350000

struct K85KiwiMode { const char *name; const char *kiwi_mod; int low_cut; int high_cut; };
static const K85KiwiMode K85_KIWI_MODES[] = {
    { "AM",  "am",  -4000, 4000 },
    { "USB", "usb",   100, 2700 },
    { "LSB", "lsb", -2700, -100 },
    { "CW",  "cw",    300,  700 },
};
#define K85_KIWI_MODE_COUNT (int)(sizeof(K85_KIWI_MODES) / sizeof(K85_KIWI_MODES[0]))

// Ступени громкости именно для этого инструмента - независимо от системной
// громкости (та не трогается). 255 = аппаратный максимум M5.Speaker.
static const uint8_t K85_KIWI_VOL_LEVELS[] = { 160, 120, 80, 50, 25, 0 };
#define K85_KIWI_VOL_LEVELS_COUNT (int)(sizeof(K85_KIWI_VOL_LEVELS) / sizeof(K85_KIWI_VOL_LEVELS[0]))

#define K85_SPECTRUM_BANDS 16

static char s_host[64] = "";
static int s_port = 8073;
static int s_freq_khz = 7200;
static int s_mode_idx = 0;
static int s_vol_idx = 0;

static esp_websocket_client_handle_t s_ws = nullptr;
static volatile bool s_connected = false;
static volatile bool s_running = false;
static volatile bool s_need_handshake = false;
static volatile bool s_connect_failed = false;
static volatile int s_ws_error_code = 0;

// ---------- Запросы от UI-потока к фоновому потоку - ТОЛЬКО так, никогда
// напрямую из run_session() в esp_websocket_client_* (иначе гонка за
// внутренний мьютекс клиента параллельно с его же RX-потоком и обрывы
// соединения - "Could not lock ws-client within 50 timeout"). ----------
static volatile bool s_want_connect = false;
static volatile bool s_want_disconnect = false;
static volatile bool s_want_retune = false;

static volatile bool s_kiwi_task_running = false;
static volatile bool s_kiwi_task_finished = true;
static TaskHandle_t s_kiwi_task_handle = nullptr;

#define K85_KIWI_TASK_STACK_BYTES 8192
static_assert(sizeof(StackType_t) == 1,
    "StackType_t не uint8_t - пересчитай K85_KIWI_TASK_STACK_BYTES!");
static StaticTask_t s_kiwi_task_buf;
static StackType_t *s_kiwi_task_stack = nullptr;

static int16_t s_audio_buf[K85_KIWI_NBUF][K85_KIWI_AUDIO_BUF_SAMPLES];
static volatile int s_fill_idx = 0;
static volatile int s_fill_pos = 0;
// K85BUG9: ring of buffers; a buffer is reused only after the speaker has finished playing it
static volatile int s_buf_state[K85_KIWI_NBUF] = {0};
static int s_q[2] = {0, 0};
static int s_qn = 0;
static int s_play_idx = 0;
static bool s_primed = false;

// K85BUG4: the ws client task holds its lock while it polls the socket (up to 1 s while the server is silent,
// e.g. before auth), so a 1 s send timeout fails exactly during the handshake. Wait longer and retry once.
static int kiwi_send(const char *msg) {
    int r = -1;
    for (int i = 0; i < 2 && s_ws; i++) {
        r = esp_websocket_client_send_text(s_ws, msg, strlen(msg), pdMS_TO_TICKS(2500));
        if (r >= 0) break;
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    return r;
}

static float s_spectrum[K85_SPECTRUM_BANDS] = {0};
static const float K85_SPECTRUM_FREQS[K85_SPECTRUM_BANDS] = {
    200, 300, 400, 550, 700, 900, 1100, 1350, 1600, 1900, 2200, 2500, 2800, 3000, 3200, 3400
};

// Вызывается ТОЛЬКО из фонового потока (kiwi_background_task) - единственный
// код во всём файле, который трогает esp_websocket_client_send_text.
static void send_retune(void) {
    if (!s_connected || !s_ws) return;
    const K85KiwiMode &m = K85_KIWI_MODES[s_mode_idx];
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "SET mod=%s low_cut=%d high_cut=%d freq=%d.000",
             m.kiwi_mod, m.low_cut, m.high_cut, s_freq_khz);
    int ret = kiwi_send(cmd);
    ESP_LOGW("kiwi", "retune '%s' ret=%d", cmd, ret);
    k85_log("kiwisdr: sent retune '%s' -> ret=%d", cmd, ret);
}

// Меняет режим и просит фоновый поток отправить ретюн - сама НЕ трогает websocket.
static void cycle_mode(void) {
    s_mode_idx = (s_mode_idx + 1) % K85_KIWI_MODE_COUNT;
    s_want_retune = true;
}

static void cycle_volume_down(void) {
    s_vol_idx++;
    if (s_vol_idx >= K85_KIWI_VOL_LEVELS_COUNT) s_vol_idx = 0; // после 0 -> обратно на максимум
    M5.Speaker.setVolume(K85_KIWI_VOL_LEVELS[s_vol_idx]);
    k85_log("kiwisdr: volume -> %d/255", K85_KIWI_VOL_LEVELS[s_vol_idx]);
}

// ---------- Простой Гёрцель для оценки энергии в узкой полосе частот ----------
static float goertzel_mag(const int16_t *samples, int n, float target_freq, float sample_rate) {
    int k = (int)(0.5f + (n * target_freq) / sample_rate);
    float w = (2.0f * (float)M_PI / n) * k;
    float cosine = cosf(w);
    float coeff = 2.0f * cosine;
    float q0 = 0, q1 = 0, q2 = 0;
    for (int i = 0; i < n; i++) {
        q0 = coeff * q1 - q2 + (float)samples[i];
        q2 = q1;
        q1 = q0;
    }
    float real = q1 - q2 * cosine;
    float imag = q2 * sinf(w);
    return sqrtf(real * real + imag * imag) / n;
}

static void compute_spectrum(const int16_t *buf, int n) {
    for (int i = 0; i < K85_SPECTRUM_BANDS; i++) {
        float mag = goertzel_mag(buf, n, K85_SPECTRUM_FREQS[i], 12000.0f);
        s_spectrum[i] = s_spectrum[i] * 0.5f + mag * 0.5f; // сглаживание
    }
}

#define K85_KIWI_AUDIO_HEADER_SKIP 10
// K85BUG3: log only the first few frames per connection
static int s_dbg_frames = 0;
#define K85_KIWI_SOFT_GAIN 3.0f // программное усиление - независимо от громкости динамика

static void apply_gain(int16_t *buf, int n, float gain) {
    for (int i = 0; i < n; i++) {
        float v = (float)buf[i] * gain;
        if (v > 32767.0f) v = 32767.0f;
        if (v < -32768.0f) v = -32768.0f;
        buf[i] = (int16_t)v;
    }
}

// K85BUG7: the server announces audio_rate only after its config is loaded; audio setup must follow it
static volatile bool s_need_setup = false;
static volatile bool s_setup_done = false;
static volatile int64_t s_conn_us = 0;
static bool k85_has(const uint8_t *d, int n, const char *needle) {
    int m = (int)strlen(needle);
    for (int i = 0; i + m <= n; i++) if (memcmp(d + i, needle, m) == 0) return true;
    return false;
}

static void handle_audio_frame(const uint8_t *data, int len) {
    static bool logged_once = false;
    if (!logged_once) {
        logged_once = true;
        k85_log("kiwisdr: FIRST FRAME len=%d bytes: %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x",
                 len, data[0], len > 1 ? data[1] : 0,
                 len > 2 ? data[2] : 0, len > 3 ? data[3] : 0, len > 4 ? data[4] : 0,
                 len > 5 ? data[5] : 0, len > 6 ? data[6] : 0, len > 7 ? data[7] : 0,
                 len > 8 ? data[8] : 0, len > 9 ? data[9] : 0);
    }
    if (len > 4 && memcmp(data, "MSG", 3) == 0) {
        ESP_LOGW("kiwi", "MSG: %.*s", len > 200 ? 196 : len - 4, (const char *)data + 4);
        if (k85_has(data, len > 200 ? 200 : len, "audio_rate=")) s_need_setup = true;
    }
    if (len <= K85_KIWI_AUDIO_HEADER_SKIP) return;
    if (memcmp(data, "SND", 3) != 0) return;
    {
        static int64_t snd_t0 = 0;
        static int snd_n = 0, snd_bytes = 0;
        int64_t snd_now = esp_timer_get_time();
        snd_n++; snd_bytes += len;
        if (snd_now - snd_t0 > 2000000) {
            ESP_LOGW("kiwi", "SND frames=%d bytes=%d in %lld ms", snd_n, snd_bytes, (long long)((snd_now - snd_t0) / 1000));
            snd_t0 = snd_now; snd_n = 0; snd_bytes = 0;
        }
    }

    // KiwiSDR шлёт PCM-сэмплы в big-endian (сетевой порядок байт), а ESP32 -
    // little-endian. Прямой каст указателя (int16_t*) читал бы байты в
    // обратном порядке - отсюда был шум/тишина вместо голоса.
    const uint8_t *sample_bytes = data + K85_KIWI_AUDIO_HEADER_SKIP;
    int n_samples = (len - K85_KIWI_AUDIO_HEADER_SKIP) / 2;

    for (int i = 0; i < n_samples; i++) {
        if (s_buf_state[s_fill_idx] != 0) break;
        int16_t sample = (int16_t)((sample_bytes[i * 2] << 8) | sample_bytes[i * 2 + 1]);
        s_audio_buf[s_fill_idx][s_fill_pos] = sample;
        s_fill_pos++;
        if (s_fill_pos >= K85_KIWI_AUDIO_BUF_SAMPLES) {
            s_buf_state[s_fill_idx] = 1;
            s_fill_idx = (s_fill_idx + 1) % K85_KIWI_NBUF;
            s_fill_pos = 0;
        }
    }
}

static void ws_event_handler(void *handler_args, esp_event_base_t base, int32_t event_id, void *event_data) {
    esp_websocket_event_data_t *data = (esp_websocket_event_data_t *)event_data;
    switch (event_id) {
        case WEBSOCKET_EVENT_BEGIN:
            k85_log("kiwisdr: ws BEGIN");
            break;
        case WEBSOCKET_EVENT_CONNECTED:
            ESP_LOGW("kiwi", "ws CONNECTED");
            k85_log("kiwisdr: ws CONNECTED");
            s_connected = true;
            s_need_handshake = true; // хендшейк отправит фоновый поток, НЕ отсюда - иначе lock timeout
            break;
        case WEBSOCKET_EVENT_DATA:
            if (data->payload_offset == 0 && (data->op_code != 0x02 || s_dbg_frames++ < 3)) k85_log("kiwisdr: DATA op=%d len=%d payload_off=%d payload_len=%d",
                     data->op_code, data->data_len, data->payload_offset, data->payload_len);
            // K85BUG6: show control frames; a CLOSE frame carries the close code
            if (data->op_code == 0x08 || data->op_code == 0x09 || data->op_code == 0x0A) {
                const uint8_t *cp = (const uint8_t *)data->data_ptr;
                int ccode = (data->data_len >= 2 && cp) ? ((cp[0] << 8) | cp[1]) : -1;
                ESP_LOGW("kiwi", "ctrl frame op=%d len=%d code=%d", (int)data->op_code, (int)data->data_len, ccode);
            }
            if (data->op_code == 0x02 && data->data_len > 0) {
                // K85BUG8: a frame can arrive split into several chunks (payload_offset > 0): collect it, then parse
                static EXT_RAM_BSS_ATTR uint8_t k85_frame[1280];
                int k85_off = data->payload_offset, k85_n = data->data_len, k85_tot = data->payload_len;
                if (k85_tot <= (int)sizeof(k85_frame) && k85_off >= 0 && k85_off + k85_n <= k85_tot) {
                    memcpy(k85_frame + k85_off, data->data_ptr, k85_n);
                    if (k85_off + k85_n == k85_tot) handle_audio_frame(k85_frame, k85_tot);
                }
            } else if (data->op_code == 0x01 && data->data_len > 0) {
                // текстовый ответ сервера - полезно для диагностики хендшейка
                ESP_LOGW("kiwi", "TEXT: %.*s", data->data_len, (const char *)data->data_ptr);
                k85_log("kiwisdr: TEXT: %.*s", data->data_len, (const char *)data->data_ptr);
            }
            break;
        case WEBSOCKET_EVENT_CLOSED:
            ESP_LOGW("kiwi", "ws CLOSED (clean close)");
            break;
        case WEBSOCKET_EVENT_DISCONNECTED:
            ESP_LOGW("kiwi", "ws DISCONNECTED");
            k85_log("kiwisdr: ws DISCONNECTED");
            s_connected = false;
            break;
        case WEBSOCKET_EVENT_ERROR:
            s_ws_error_code = (int)data->error_handle.esp_ws_handshake_status_code;
            ESP_LOGW("kiwi", "ws ERROR, handshake_status=%d", s_ws_error_code);
            k85_log("kiwisdr: ws ERROR, handshake_status=%d", s_ws_error_code);
            s_connected = false;
            s_connect_failed = true;
            break;
        default:
            break;
    }
}

// ---------- Всё, что ниже, вызывается ТОЛЬКО из kiwi_background_task -
// единственного владельца s_ws. UI-поток (run_session) никогда не трогает
// esp_websocket_client_* напрямую, только выставляет s_want_* флаги. ----------
static void do_connect_internal(void) {
    s_dbg_frames = 0;
    s_connect_failed = false;

    if (s_ws) {
        esp_websocket_client_stop(s_ws);
        esp_websocket_client_destroy(s_ws);
        s_ws = nullptr;
    }

    char uri[128];
    int64_t ts = esp_timer_get_time() / 1000;
    snprintf(uri, sizeof(uri), "ws://%s:%d/kiwi/%lld/SND", s_host, s_port, (long long)ts);
    k85_log("kiwisdr: connecting to %s", uri);

    esp_websocket_client_config_t cfg = {};
    cfg.uri = uri;
    cfg.reconnect_timeout_ms = 3000;
    cfg.network_timeout_ms = 8000;
    cfg.task_stack = 4096;
    cfg.buffer_size = 2048;
    cfg.disable_auto_reconnect = true;

    s_ws = esp_websocket_client_init(&cfg);
    if (!s_ws) {
        k85_log("kiwisdr: client_init FAILED");
        s_connect_failed = true;
        return;
    }

    esp_websocket_register_events(s_ws, WEBSOCKET_EVENT_ANY, ws_event_handler, nullptr);
    esp_err_t err = esp_websocket_client_start(s_ws);
    k85_log("kiwisdr: client_start ret=%d", (int)err);
    if (err != ESP_OK) s_connect_failed = true;
}

static void do_disconnect_internal(void) {
    if (s_ws) {
        esp_websocket_client_stop(s_ws);
        esp_websocket_client_destroy(s_ws);
        s_ws = nullptr;
    }
    s_connected = false;
}

static void do_handshake_internal(void) {
    if (!s_ws) return;
    s_setup_done = false;
    s_need_setup = false;
    s_conn_us = esp_timer_get_time();
    int r0 = kiwi_send("SET auth t=kiwi p=");
    ESP_LOGW("kiwi", "auth ret=%d", r0);
    k85_log("kiwisdr: sent auth ret=%d", r0);
}

static void do_setup_internal(void) {
    if (!s_ws) return;
    
    
    ESP_LOGW("kiwi", "setup: AR OK + agc + compression + tune");
    k85_log("kiwisdr: setup start");
    vTaskDelay(pdMS_TO_TICKS(200));
    const char *ar = "SET AR OK in=12000 out=44100";
    kiwi_send(ar);
    vTaskDelay(pdMS_TO_TICKS(200));
    kiwi_send("SET agc=1 hang=0 thresh=-100 slope=6 decay=1000 manGain=50");
    vTaskDelay(pdMS_TO_TICKS(100));
    const char *comp = "SET compression=0";
    int r2 = kiwi_send(comp);
    ESP_LOGW("kiwi", "compression ret=%d", r2);
    k85_log("kiwisdr: sent compression ret=%d", r2);
    vTaskDelay(pdMS_TO_TICKS(200));
    send_retune();
}

// Единственный поток, который вообще вызывает esp_websocket_client_* -
// подключение/хендшейк/ретюн выполняются строго здесь по очереди, плюс тут же
// проигрывается готовое аудио (это не трогает websocket, но логично держать
// рядом - тот же ритм, что и приём).
static void kiwi_background_task(void *arg) {
    for (int i = 0; i < K85_KIWI_NBUF; i++) s_buf_state[i] = 0;
    s_fill_idx = 0; s_fill_pos = 0; s_qn = 0; s_play_idx = 0; s_primed = false;
    while (s_kiwi_task_running) {
        if (s_want_connect) {
            s_want_connect = false;
            do_connect_internal();
        }
        if (s_want_disconnect) {
            s_want_disconnect = false;
            do_disconnect_internal();
        }
        if (s_need_handshake) {
            s_need_handshake = false;
            do_handshake_internal();
        }
        if (s_connected && s_ws && !s_setup_done && !s_need_handshake &&
            (s_need_setup || (s_conn_us && (esp_timer_get_time() - s_conn_us) > 6000000))) {
            s_need_setup = false;
            s_setup_done = true;
            do_setup_internal();
        }
        if (s_want_retune) {
            s_want_retune = false;
            send_retune();
        }

        {
            int pl = (int)M5.Speaker.isPlaying(1);
            while (s_qn > pl) { s_buf_state[s_q[0]] = 0; s_q[0] = s_q[1]; s_qn--; }
            int ready = 0;
            for (int j = 0; j < K85_KIWI_NBUF; j++) if (s_buf_state[j] == 1) ready++;
            if (!s_primed && ready >= 3) s_primed = true;
            if (s_primed && pl == 0 && ready == 0) { s_primed = false; ESP_LOGW("kiwi", "underrun, rebuffering"); }
            while (s_primed && pl < 2 && s_buf_state[s_play_idx] == 1) {
                int16_t *b = s_audio_buf[s_play_idx];
                apply_gain(b, K85_KIWI_AUDIO_BUF_SAMPLES, K85_KIWI_SOFT_GAIN);
                compute_spectrum(b, K85_KIWI_AUDIO_BUF_SAMPLES);
                M5.Speaker.playRaw(b, K85_KIWI_AUDIO_BUF_SAMPLES, 12000, false, 1);
                s_buf_state[s_play_idx] = 2;
                s_q[s_qn++] = s_play_idx;
                s_play_idx = (s_play_idx + 1) % K85_KIWI_NBUF;
                pl++;
            }
        }

        {
            static int64_t s_last_ka = 0;
            int64_t k85_now = esp_timer_get_time();
            if (s_connected && s_ws && !s_need_handshake && !esp_websocket_client_is_connected(s_ws)) {
                s_connected = false;
                s_connect_failed = true;
                ESP_LOGW("kiwi", "connection lost (client not connected)");
            }
            if (s_connected && s_ws && !s_need_handshake && (k85_now - s_last_ka) > 5000000) {
                s_last_ka = k85_now;
                { int k85_kr = kiwi_send("SET keepalive"); ESP_LOGW("kiwi", "keepalive ret=%d", k85_kr); }
            }
        }
        vTaskDelay(pdMS_TO_TICKS(15));
    }
    s_kiwi_task_finished = true;
    vTaskDelete(nullptr);
}

static bool start_kiwi_background_task(void) {
    s_kiwi_task_finished = false;
    if (!s_kiwi_task_stack) {
        s_kiwi_task_stack = (StackType_t *)heap_caps_malloc(K85_KIWI_TASK_STACK_BYTES, MALLOC_CAP_SPIRAM);
        if (!s_kiwi_task_stack) {
            k85_log("kiwisdr: PSRAM stack alloc failed");
            return false;
        }
    }
    if (s_kiwi_task_handle) vTaskDelay(pdMS_TO_TICKS(100));
    s_kiwi_task_running = true;
    s_kiwi_task_handle = xTaskCreateStaticPinnedToCore(
        kiwi_background_task, "k85_kiwi_ws", K85_KIWI_TASK_STACK_BYTES, nullptr, 5,
        s_kiwi_task_stack, &s_kiwi_task_buf, tskNO_AFFINITY);
    if (!s_kiwi_task_handle) { s_kiwi_task_running = false; s_kiwi_task_finished = true; }
    return s_kiwi_task_handle != nullptr;
}

static uint32_t lerp_color(uint32_t c1, uint32_t c2, float t) {
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    int r1 = (c1 >> 16) & 0xFF, g1 = (c1 >> 8) & 0xFF, b1 = c1 & 0xFF;
    int r2 = (c2 >> 16) & 0xFF, g2 = (c2 >> 8) & 0xFF, b2 = c2 & 0xFF;
    int r = r1 + (int)((r2 - r1) * t);
    int g = g1 + (int)((g2 - g1) * t);
    int b = b1 + (int)((b2 - b1) * t);
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

// Тёмно-синий -> зелёный -> жёлтый -> белый - классический вид SDR-вотерфолла.
static uint32_t spectrum_bar_color(float norm) {
    if (norm < 0.33f) return lerp_color(0x001040, 0x00CC44, norm / 0.33f);
    if (norm < 0.66f) return lerp_color(0x00CC44, 0xFFEE00, (norm - 0.33f) / 0.33f);
    return lerp_color(0xFFEE00, 0xFFFFFF, (norm - 0.66f) / 0.34f);
}

static void draw_spectrum(int x0, int y0, int w, int h) {
    int band_w = w / K85_SPECTRUM_BANDS;
    float maxv = 1.0f;
    for (int i = 0; i < K85_SPECTRUM_BANDS; i++) if (s_spectrum[i] > maxv) maxv = s_spectrum[i];

    int peak_idx = 0;
    float peak_val = -1;
    for (int i = 0; i < K85_SPECTRUM_BANDS; i++) {
        float norm = s_spectrum[i] / maxv;
        if (norm < 0.0f) norm = 0.0f;
        if (norm > 1.0f) norm = 1.0f;

        int bh = (int)(h * norm);
        if (bh < h / 8) bh = h / 8; // минимум - тонкая, но видимая полоска
        if (bh > h) bh = h;
        int bx = x0 + i * band_w;
        int by = y0 + (h - bh);

        uint32_t col = spectrum_bar_color(norm);
        M5.Display.fillRect(bx + 1, by, band_w - 2, bh, col);
        // светлая "шапка" сверху каждой полоски - как на реальных SDR-вотерфоллах
        M5.Display.fillRect(bx + 1, by, band_w - 2, 2, 0xFFFFFF);

        if (s_spectrum[i] > peak_val) { peak_val = s_spectrum[i]; peak_idx = i; }
    }

    int arrow_x = x0 + peak_idx * band_w + band_w / 2;
    M5.Display.fillTriangle(arrow_x - 4, y0 - 6, arrow_x + 4, y0 - 6, arrow_x, y0 - 1, 0xFFD700);
}

static void draw_ui(void) {
    int W = M5.Display.width();
    int H = M5.Display.height();
    uint32_t bg = k85_get_bg();
    uint32_t accent = k85_get_accent();

    M5.Display.fillScreen(bg);
    k85_ny_scene_lite();   // K85NY9
    M5.Display.setTextSize(1);
    M5.Display.setTextColor(accent, bg);
    M5.Display.setCursor(4, 2);
    M5.Display.print("Internet SDR");

    // Спектр (эквалайзер по реально принятому звуку) занимает основную область
    int spectrum_y = 18;
    int spectrum_h = H - 18 - 40; // оставляем место сверху под тайтл и снизу под статус-строки
    if (spectrum_h < 20) spectrum_h = 20;
    draw_spectrum(4, spectrum_y + 8, W - 8, spectrum_h);

    // Частота/режим/громкость/статус - мелким текстом внизу
    M5.Display.setTextColor(0xFFD700, bg);
    M5.Display.setCursor(4, H - 30);
    M5.Display.printf("%d kHz  %s  Vol:%d/255", s_freq_khz, K85_KIWI_MODES[s_mode_idx].name,
                        (int)K85_KIWI_VOL_LEVELS[s_vol_idx]);

    M5.Display.setTextColor(s_connected ? 0x00FF00 : 0xFF6600, bg);
    M5.Display.setCursor(4, H - 20);
    M5.Display.print(s_connected ? "Connected" : (s_connect_failed ? "Connection lost" : "Connecting..."));

    M5.Display.setTextColor(0xAAAAAA, bg);
    M5.Display.setCursor(4, H - 10);
    M5.Display.print("A:-10/mode B:+10/-vol A+B=exit");

    k85_status_bar_overlay();
}

static void run_session(void) {
    uint8_t saved_volume = M5.Speaker.getVolume();
    s_vol_idx = 0;
    M5.Speaker.setVolume(K85_KIWI_VOL_LEVELS[s_vol_idx]); // максимум только для сессии SDR

    if (!start_kiwi_background_task()) {
        M5.Speaker.setVolume(saved_volume);
        k85_show_message("Task create failed\n(PSRAM OOM?)\nA+B=back");
        while (true) {
            k85_input_update();
            if (k85_ab_held(500)) { k85_wait_ab_release(); break; }
            vTaskDelay(pdMS_TO_TICKS(30));
        }
        return;
    }

    s_connected = false;
    s_connect_failed = false;
    s_want_connect = true; // фоновый поток сам подключится - никогда не вызываем ws-клиент отсюда

    k85_show_message("Connecting...");
    int64_t wait_start_us = esp_timer_get_time();
    bool aborted = false;
    while (!s_connected && !s_connect_failed) {
        k85_input_update();
        if (k85_ab_held(500)) {
            k85_wait_ab_release();
            aborted = true;
            break;
        }
        if (esp_timer_get_time() - wait_start_us > 6000000) {
            s_connect_failed = true; // локальный таймаут ожидания - на случай если сервер вообще не отвечает
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }

    if (aborted || !s_connected) {
        s_kiwi_task_running = false;
        int64_t stop_wait_start = esp_timer_get_time();
        while (!s_kiwi_task_finished && (esp_timer_get_time() - stop_wait_start) < 3000000) {
            vTaskDelay(pdMS_TO_TICKS(20));
        }
        if (s_ws) { esp_websocket_client_stop(s_ws); esp_websocket_client_destroy(s_ws); s_ws = nullptr; }
        s_connected = false;
        M5.Speaker.setVolume(saved_volume);
        if (!aborted) {
            k85_show_message("WS connect failed\nA+B=back");
            while (true) {
                k85_input_update();
                if (k85_ab_held(500)) { k85_wait_ab_release(); break; }
                vTaskDelay(pdMS_TO_TICKS(30));
            }
        }
        return;
    }

    s_running = true;
    int64_t last_repeat_a = 0, last_repeat_b = 0;
    int64_t last_draw = 0;

    bool a_tap_pending = false;
    int64_t a_pending_since = 0;
    bool b_tap_pending = false;
    int64_t b_pending_since = 0;

    while (s_running) {
        k85_input_update();
        if (k85_ab_held(500)) {
            k85_wait_ab_release();
            s_running = false;
            break;
        }

        int64_t now = esp_timer_get_time();
        bool a_tap = k85_btn_a_pressed();
        bool b_tap = k85_btn_b_pressed();
        bool a_hold = M5.BtnA.isHolding();
        bool b_hold = M5.BtnB.isHolding();

        bool retune_needed = false;

        // ---- A: одиночный тап = -10к (с задержкой на случай двойного), двойной = смена режима ----
        if (a_hold) {
            a_tap_pending = false;
            if ((now - last_repeat_a) > K85_KIWI_RETUNE_REPEAT_MS * 1000) {
                s_freq_khz -= 1; retune_needed = true; last_repeat_a = now;
            }
        } else if (a_tap) {
            if (a_tap_pending && (now - a_pending_since) < K85_KIWI_DOUBLE_TAP_WINDOW_US) {
                a_tap_pending = false;
                cycle_mode();
            } else {
                a_tap_pending = true; a_pending_since = now;
            }
        } else if (a_tap_pending && (now - a_pending_since) >= K85_KIWI_DOUBLE_TAP_WINDOW_US) {
            a_tap_pending = false;
            s_freq_khz -= 10; retune_needed = true;
        }

        // ---- B: одиночный тап = +10к (с задержкой), двойной = убавить громкость (0 -> обратно 100%) ----
        if (b_hold) {
            b_tap_pending = false;
            if ((now - last_repeat_b) > K85_KIWI_RETUNE_REPEAT_MS * 1000) {
                s_freq_khz += 1; retune_needed = true; last_repeat_b = now;
            }
        } else if (b_tap) {
            if (b_tap_pending && (now - b_pending_since) < K85_KIWI_DOUBLE_TAP_WINDOW_US) {
                b_tap_pending = false;
                cycle_volume_down();
            } else {
                b_tap_pending = true; b_pending_since = now;
            }
        } else if (b_tap_pending && (now - b_pending_since) >= K85_KIWI_DOUBLE_TAP_WINDOW_US) {
            b_tap_pending = false;
            s_freq_khz += 10; retune_needed = true;
        }

        if (s_freq_khz < 0) s_freq_khz = 0;
        if (retune_needed) s_want_retune = true; // фоновый поток сам отправит SET

        if (now - last_draw > 150000) {
            draw_ui();
            last_draw = now;
        }

        vTaskDelay(pdMS_TO_TICKS(20));
    }

    s_kiwi_task_running = false;
    {
        int64_t stop_wait_start = esp_timer_get_time();
        while (!s_kiwi_task_finished && (esp_timer_get_time() - stop_wait_start) < 3000000) {
            vTaskDelay(pdMS_TO_TICKS(20));
        }
    }
    if (s_ws) { esp_websocket_client_stop(s_ws); esp_websocket_client_destroy(s_ws); s_ws = nullptr; }
    s_connected = false;

    M5.Speaker.stop();
    M5.Speaker.setVolume(saved_volume); // возвращаем системную громкость как было
}

static bool pick_preset(void) {
    const char *items[K85_KIWI_PRESET_COUNT + 1];
    for (int i = 0; i < K85_KIWI_PRESET_COUNT; i++) items[i] = K85_KIWI_PRESETS[i].name;
    items[K85_KIWI_PRESET_COUNT] = "Back";
    int idx = k85_run_list_menu("KIWISDR PRESETS", items, K85_KIWI_PRESET_COUNT + 1, nullptr);
    if (idx < 0 || idx == K85_KIWI_PRESET_COUNT) return false;
    snprintf(s_host, sizeof(s_host), "%s", K85_KIWI_PRESETS[idx].host);
    s_port = K85_KIWI_PRESETS[idx].port;
    return true;
}

static bool pick_manual_host(void) {
    if (!k85_text_input("SDR host:", s_host, s_host, sizeof(s_host))) return false;
    if (s_host[0] == 0) return false;
    char port_buf[8];
    snprintf(port_buf, sizeof(port_buf), "%d", s_port);
    if (!k85_text_input("Port:", port_buf, port_buf, sizeof(port_buf))) return false;
    s_port = atoi(port_buf);
    if (s_port <= 0 || s_port > 65535) s_port = 8073;
    return true;
}

void k85_run_kiwisdr_client(void) {
    const char *items[] = { "Presets", "Manual host", "Back" };
    while (true) {
        int idx = k85_run_list_menu("INTERNET SDR", items, 3, nullptr);
        if (idx < 0 || idx == 2) return;

        bool have_host = false;
        if (idx == 0) have_host = pick_preset();
        else if (idx == 1) have_host = pick_manual_host();
        if (!have_host) continue;

        char freq_buf[16];
        snprintf(freq_buf, sizeof(freq_buf), "%d", s_freq_khz);
        if (!k85_text_input("Frequency (kHz):", freq_buf, freq_buf, sizeof(freq_buf))) continue;
        int f = atoi(freq_buf);
        if (f > 0) s_freq_khz = f;

        run_session();
    }
}