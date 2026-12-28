#include "mp3_decode.h"
#include "M5Unified.h"
#include "mp3dec.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>

static const char *TAG = "k85_mp3";

#define READBUF_SIZE (1024 * 10)
#define REFILL_THRESHOLD 2600 // запас больше MAINBUF_SIZE (1940) у Helix

static FILE *s_file = nullptr;
static HMP3Decoder s_dec = nullptr;
static unsigned char *s_inbuf = nullptr;
static unsigned char *s_read_ptr = nullptr;
static int s_bytes_left = 0;
static long s_file_size = 0;
static double s_bytes_per_sec_est = 0;
static double s_cumulative_sec = 0;
static bool s_have_bitrate_est = false;

static short s_pcm_buf[1152 * 2];
static uint8_t *s_mem = nullptr;   // K85NYPS: a song kept in PSRAM, opened as "psram:"
static size_t s_mem_len = 0;
void k85_mp3_set_mem(uint8_t *p, size_t n) { s_mem = p; s_mem_len = n; }
bool k85_mp3_has_mem(void) { return s_mem != nullptr; }
static FILE *k85_mp3_src(const char *path) {
    if (!strcmp(path, "psram:")) return s_mem ? fmemopen(s_mem, s_mem_len, "rb") : nullptr;
    return fopen(path, "rb");
}
static short *s_ring = nullptr;   // K85NYSONG
static int s_ri = 0;

static void refill_if_needed(void) {
    if (s_bytes_left >= REFILL_THRESHOLD || !s_file) return;
    if (s_bytes_left > 0 && s_read_ptr != s_inbuf) {
        memmove(s_inbuf, s_read_ptr, s_bytes_left);
    }
    s_read_ptr = s_inbuf;
    int n = (int)fread(s_inbuf + s_bytes_left, 1, READBUF_SIZE - s_bytes_left, s_file);
    if (n > 0) s_bytes_left += n;
}

bool k85_mp3_open(const char *path, K85Mp3Info *info) {
    k85_mp3_close();

    s_file = k85_mp3_src(path);
    if (!s_file) return false;

    fseek(s_file, 0, SEEK_END);
    s_file_size = ftell(s_file);
    fseek(s_file, 0, SEEK_SET);

        {   // K85FIX10: skip an ID3v2 tag (cover art can be bigger than the 10 KB read buffer)
        unsigned char k85_h[10];
        if (fread(k85_h, 1, 10, s_file) == 10 && !memcmp(k85_h, "ID3", 3) && k85_h[6] < 0x80 && k85_h[7] < 0x80 && k85_h[8] < 0x80 && k85_h[9] < 0x80) {
            long k85_sz = ((long)k85_h[6] << 21) | ((long)k85_h[7] << 14) | ((long)k85_h[8] << 7) | (long)k85_h[9];
            k85_sz += 10 + ((k85_h[5] & 0x10) ? 10 : 0);
            fseek(s_file, k85_sz < s_file_size ? k85_sz : 0, SEEK_SET);
        } else {
            fseek(s_file, 0, SEEK_SET);
        }
    }
    s_inbuf = (unsigned char *)malloc(READBUF_SIZE);
    if (!s_inbuf) { fclose(s_file); s_file = nullptr; return false; }

    s_dec = MP3InitDecoder();
    if (!s_dec) { free(s_inbuf); s_inbuf = nullptr; fclose(s_file); s_file = nullptr; return false; }

    s_bytes_left = 0;
    s_read_ptr = s_inbuf;
    s_cumulative_sec = 0;
    s_have_bitrate_est = false;
    s_bytes_per_sec_est = 0;

    refill_if_needed();

    int offset = MP3FindSyncWord(s_read_ptr, s_bytes_left);
    if (offset < 0) { k85_mp3_close(); return false; }
    s_read_ptr += offset;
    s_bytes_left -= offset;

    MP3FrameInfo fi;
    if (MP3GetNextFrameInfo(s_dec, &fi, s_read_ptr) != 0) { k85_mp3_close(); return false; }

    info->sample_rate = fi.samprate;
    info->channels = fi.nChans;
    if (fi.bitrate > 0) {
        s_bytes_per_sec_est = fi.bitrate / 8.0;
        s_have_bitrate_est = true;
        info->duration_sec_est = s_file_size / s_bytes_per_sec_est;
    } else {
        info->duration_sec_est = 0;
    }
    return true;
}

bool k85_mp3_decode_and_feed_next_frame(double *position_sec_out) {
    if (!s_dec || !s_file) return false;

    refill_if_needed();
    if (s_bytes_left <= 0) return false;

    int offset = MP3FindSyncWord(s_read_ptr, s_bytes_left);
    if (offset < 0) return false;
    s_read_ptr += offset;
    s_bytes_left -= offset;
    if (s_bytes_left <= 0) return false;

    MP3FrameInfo fi;
    if (MP3GetNextFrameInfo(s_dec, &fi, s_read_ptr) != 0) { s_read_ptr++; s_bytes_left--; return true; }   // K85FIX10: skip a false sync word instead of ending the song

    int err = MP3Decode(s_dec, &s_read_ptr, &s_bytes_left, s_pcm_buf, 0);
    if (err != 0) {
        // повреждённый фрейм — сдвигаемся на байт и пробуем дальше на след. итерации
        if (s_bytes_left > 0) { s_read_ptr++; s_bytes_left--; }
        return true;
    }

    if (!s_have_bitrate_est && fi.bitrate > 0) {
        s_bytes_per_sec_est = fi.bitrate / 8.0;
        s_have_bitrate_est = true;
    }

    if (s_ring) {   // K85NYSONG: playRaw waits for a free place in channel 0, so the song is paced by the speaker
        short *dst = s_ring + s_ri * 1152 * 2;
        memcpy(dst, s_pcm_buf, fi.outputSamps * sizeof(short));
        M5.Speaker.playRaw(dst, fi.outputSamps, fi.samprate, fi.nChans == 2, 1, 0, false);
        s_ri = (s_ri + 1) % 3;
    } else {
        M5.Speaker.playRaw(s_pcm_buf, fi.outputSamps, fi.samprate, fi.nChans == 2, 1, -1, false);
    }

    double frame_sec = (double)(fi.outputSamps / fi.nChans) / fi.samprate;
    s_cumulative_sec += frame_sec;
    if (position_sec_out) *position_sec_out = s_cumulative_sec;
    return true;
}

void k85_mp3_seek_relative(double delta_sec) {
    if (!s_file || s_bytes_per_sec_est <= 0) return;

    long cur_file_pos = ftell(s_file) - s_bytes_left;
    long delta_bytes = (long)(delta_sec * s_bytes_per_sec_est);
    long new_pos = cur_file_pos + delta_bytes;
    if (new_pos < 0) new_pos = 0;
    if (new_pos > s_file_size) new_pos = s_file_size;

    fseek(s_file, new_pos, SEEK_SET);
    s_bytes_left = 0;
    s_read_ptr = s_inbuf;
    s_cumulative_sec += delta_sec;
    if (s_cumulative_sec < 0) s_cumulative_sec = 0;

    refill_if_needed();
    int offset = MP3FindSyncWord(s_read_ptr, s_bytes_left);
    if (offset >= 0) {
        s_read_ptr += offset;
        s_bytes_left -= offset;
    }
}

void k85_mp3_close(void) {
    if (s_dec) { MP3FreeDecoder(s_dec); s_dec = nullptr; }
    if (s_inbuf) { free(s_inbuf); s_inbuf = nullptr; }
    if (s_file) { fclose(s_file); s_file = nullptr; }
    s_bytes_left = 0;
    s_read_ptr = nullptr;
}

bool k85_mp3_ring(bool on) {
    if (on && !s_ring) s_ring = (short *)heap_caps_malloc(3 * 1152 * 2 * sizeof(short), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    else if (!on && s_ring) { heap_caps_free(s_ring); s_ring = nullptr; }
    s_ri = 0;
    return s_ring != nullptr;
}

// K85NYFIN: exact length in seconds by walking all MPEG layer III frame headers (works for VBR too); 0 = no file
double k85_mp3_duration(const char *path) {
    static const short br1[15] = {0,32,40,48,56,64,80,96,112,128,160,192,224,256,320};
    static const short br2[15] = {0,8,16,24,32,40,48,56,64,80,96,112,128,144,160};
    static const int sr1[3] = {44100,48000,32000};
    FILE *f = k85_mp3_src(path);
    if (!f) return 0;
    unsigned char b[512];
    long skip = 0;
    if (fread(b, 1, 10, f) == 10 && !memcmp(b, "ID3", 3)) skip = (((long)(b[6] & 0x7F) << 21) | ((long)(b[7] & 0x7F) << 14) | ((long)(b[8] & 0x7F) << 7) | (long)(b[9] & 0x7F)) + 10;
    fseek(f, skip, SEEK_SET);
    skip = 0;
    unsigned h = 0;
    double sec = 0;
    size_t n;
    while ((n = fread(b, 1, sizeof(b), f)) > 0) {
        for (size_t i = 0; i < n; i++) {
            if (skip > 0) { skip--; continue; }
            h = (h << 8) | b[i];
            const int ver = (h >> 19) & 3, layer = (h >> 17) & 3, bi = (h >> 12) & 15, si = (h >> 10) & 3;
            if ((h & 0xFFE00000u) != 0xFFE00000u || ver == 1 || layer != 1 || bi == 0 || bi == 15 || si == 3) continue;
            const int sr = sr1[si] >> (ver == 3 ? 0 : (ver == 2 ? 1 : 2));
            const int br = (ver == 3 ? br1[bi] : br2[bi]) * 1000;
            sec += (ver == 3 ? 1152.0 : 576.0) / sr;
            skip = (ver == 3 ? 144 : 72) * br / sr + ((h >> 9) & 1) - 4;
            h = 0;
        }
    }
    fclose(f);
    return sec;
}
