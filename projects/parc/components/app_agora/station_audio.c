// SPDX-License-Identifier: Apache-2.0
#include "station_audio.h"

#include "bsp/esp_mosaico.h"

void station_audio_close(station_audio_t *audio)
{
    if (audio->speaker_open) {
        esp_codec_dev_close(audio->speaker);
    }
    if (audio->mic_open) {
        esp_codec_dev_close(audio->mic);
    }
    *audio = (station_audio_t){0};
}

esp_err_t station_audio_open(station_audio_t *audio)
{
    i2s_std_config_t config = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(AUDIO_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = BSP_AUDIO_I2S_MCLK,
            .bclk = BSP_AUDIO_I2S_SCLK,
            .ws = BSP_AUDIO_I2S_LRCLK,
            .dout = BSP_AUDIO_I2S_SDOUT,
            .din = BSP_AUDIO_I2S_DSIN,
        },
    };
    config.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;
    esp_err_t err = bsp_audio_init(&config);
    if (err != ESP_OK) {
        return err;
    }

    audio->mic = bsp_audio_codec_microphone_init();
    audio->speaker = bsp_audio_codec_speaker_init();
    if (!audio->mic || !audio->speaker) {
        return ESP_FAIL;
    }

    esp_codec_dev_sample_info_t format = {
        .sample_rate = AUDIO_RATE, .bits_per_sample = 16, .channel = 2,
    };
    audio->mic_open = esp_codec_dev_open(audio->mic, &format) == ESP_CODEC_DEV_OK;
    audio->speaker_open = audio->mic_open &&
                         esp_codec_dev_open(audio->speaker, &format) == ESP_CODEC_DEV_OK;
    if (!audio->speaker_open ||
        esp_codec_dev_set_in_gain(audio->mic, 24.0f) != ESP_CODEC_DEV_OK ||
        esp_codec_dev_set_out_vol(audio->speaker, 40) != ESP_CODEC_DEV_OK) {
        station_audio_close(audio);
        return ESP_FAIL;
    }
    return ESP_OK;
}
