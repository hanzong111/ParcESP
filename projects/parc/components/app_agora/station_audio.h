// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "bsp/audio.h"

enum {
    AUDIO_RATE = 16000,
    FRAME_MS = 60,
    FRAME_SAMPLES = AUDIO_RATE * FRAME_MS / 1000,
};

typedef struct {
    esp_codec_dev_handle_t mic;
    esp_codec_dev_handle_t speaker;
    bool mic_open;
    bool speaker_open;
} station_audio_t;

esp_err_t station_audio_open(station_audio_t *audio);
void station_audio_close(station_audio_t *audio);
