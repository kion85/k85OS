#pragma once

struct K85Mp3Info {
    int sample_rate;
    int channels;
    double duration_sec_est;
};

bool k85_mp3_open(const char *path, K85Mp3Info *info);
bool k85_mp3_decode_and_feed_next_frame(double *position_sec_out);
void k85_mp3_seek_relative(double delta_sec);
void k85_mp3_close(void);
bool k85_mp3_ring(bool on);   // K85NYSONG
double k85_mp3_duration(const char *path);   // K85NYFIN
#include <stdint.h>
#include <stddef.h>
void k85_mp3_set_mem(uint8_t *p, size_t n);   // K85NYPS
bool k85_mp3_has_mem(void);
