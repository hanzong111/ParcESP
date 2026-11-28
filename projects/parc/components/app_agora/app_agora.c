// SPDX-License-Identifier: Apache-2.0
#include "app_agora.h"

#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "agora_rtc_api.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "station_audio.h"

enum {
    PLAYBACK_FRAMES = 4,
    SPEECH_HOLD_MS = 300,
    SPEECH_AMPLITUDE = 300,
    JOIN_TIMEOUT_MS = 15000,
    AGENT_UID = 9000,
};

typedef enum { JOIN, LEAVE, MUTE, STOP } command_kind_t;

typedef struct {
    command_kind_t kind;
    app_agora_join_params_t *join;
    bool muted;
} command_t;

typedef struct {
    size_t bytes;
    int16_t pcm[FRAME_SAMPLES];
} playback_frame_t;

struct app_agora {
    app_agora_callbacks_t callbacks;
    QueueHandle_t commands;
    QueueHandle_t playback;
    SemaphoreHandle_t stopped;
    station_audio_t audio;
    app_agora_state_t state;
    connection_id_t connection;
    bool has_connection;
    bool join_confirmed;
    bool connection_failed;
    bool muted;
    bool speaking;
    TickType_t join_started;
    TickType_t last_voice;
    atomic_bool stopping;
    atomic_bool accepting_join;
    int16_t capture[FRAME_SAMPLES * 2];
    int16_t output[FRAME_SAMPLES * 2];
    playback_frame_t received;
    playback_frame_t playing;
};

static const char *TAG = "app_agora";
/* TEMPORARY voice diagnostics (counts only; remove after debugging). */
static volatile uint32_t diag_rx_total, diag_rx_agent_pcm, diag_rx_other, diag_tx_ok, diag_tx_fail;
static volatile uint32_t diag_last_uid, diag_last_type;
/* RTSA has one process-wide callback table and allows one init attempt. */
static portMUX_TYPE callback_lock = portMUX_INITIALIZER_UNLOCKED;
static struct app_agora *active;
static bool init_attempted;
static bool rtc_ready;
static char rtc_app_id[APP_AGORA_APP_ID_MAX];

static void report(struct app_agora *a, app_agora_state_t state, esp_err_t reason)
{
    a->state = state;
    if (a->callbacks.on_state) {
        a->callbacks.on_state(state, reason, a->callbacks.ctx);
    }
}

static void speaking(struct app_agora *a, bool value)
{
    if (a->speaking != value) {
        a->speaking = value;
        if (a->callbacks.on_remote_speaking) {
            a->callbacks.on_remote_speaking(value, a->callbacks.ctx);
        }
    }
}

static void on_joined(connection_id_t connection, uint32_t uid, int elapsed_ms)
{
    (void)uid;
    (void)elapsed_ms;
    portENTER_CRITICAL(&callback_lock);
    if (active && active->has_connection && active->connection == connection) {
        active->join_confirmed = true;
    }
    portEXIT_CRITICAL(&callback_lock);
}

static void on_lost(connection_id_t connection)
{
    portENTER_CRITICAL(&callback_lock);
    if (active && active->has_connection && active->connection == connection) {
        active->connection_failed = true;
    }
    portEXIT_CRITICAL(&callback_lock);
}

static void on_error(connection_id_t connection, int code, const char *message)
{
    (void)message;
    ESP_LOGW(TAG, "RTC error %d", code);
    on_lost(connection);
}

static void on_audio(connection_id_t connection, uint32_t uid, uint16_t timestamp,
                     const void *pcm, size_t bytes, const audio_frame_info_t *info)
{
    (void)timestamp;
    diag_rx_total++;
    diag_last_uid = uid;
    diag_last_type = info ? (uint32_t)info->data_type : 999;
    if (uid == AGENT_UID && info && info->data_type == AUDIO_DATA_TYPE_PCM) {
        diag_rx_agent_pcm++;
    } else {
        diag_rx_other++;
    }
    if (uid != AGENT_UID || !pcm || !info || info->data_type != AUDIO_DATA_TYPE_PCM ||
        !bytes || bytes > sizeof(((playback_frame_t *)0)->pcm) || bytes % sizeof(int16_t)) {
        return;
    }
    portENTER_CRITICAL(&callback_lock);
    if (active && active->has_connection && active->connection == connection &&
        active->join_confirmed && !active->connection_failed) {
        active->received.bytes = bytes;
        memcpy(active->received.pcm, pcm, bytes);
        xQueueSend(active->playback, &active->received, 0);
    }
    portEXIT_CRITICAL(&callback_lock);
}

static const agora_rtc_event_handler_t rtc_events = {
    .on_join_channel_success = on_joined,
    .on_connection_lost = on_lost,
    .on_error = on_error,
    .on_audio_data = on_audio,
};

static void disconnect(struct app_agora *a)
{
    portENTER_CRITICAL(&callback_lock);
    bool connected = a->has_connection;
    a->has_connection = false;
    a->join_confirmed = false;
    a->last_voice = 0;
    a->connection_failed = false;
    portEXIT_CRITICAL(&callback_lock);

    if (connected) {
        agora_rtc_leave_channel(a->connection);
        agora_rtc_destroy_connection(a->connection);
    }
    xQueueReset(a->playback);
    speaking(a, false);
}

static esp_err_t join_channel(struct app_agora *a, const app_agora_join_params_t *params)
{
    if (!init_attempted) {
        init_attempted = true;
        memcpy(rtc_app_id, params->app_id, sizeof(rtc_app_id));
        rtc_service_option_t options = { .area_code = AREA_CODE_GLOB };
        options.log_cfg.log_disable = true;
        rtc_ready = agora_rtc_init(rtc_app_id, &rtc_events, &options) == 0;
        if (!rtc_ready) {
            ESP_LOGE(TAG, "RTC initialization failed; restart required");
        }
    }
    if (!rtc_ready || strcmp(rtc_app_id, params->app_id) != 0) {
        return ESP_ERR_INVALID_STATE;
    }

    connection_id_t connection;
    if (agora_rtc_create_connection(&connection) != 0) {
        return ESP_FAIL;
    }
    portENTER_CRITICAL(&callback_lock);
    a->connection = connection;
    a->has_connection = true;
    portEXIT_CRITICAL(&callback_lock);

    rtc_channel_options_t options = {
        .auto_subscribe_audio = true,
        .enable_audio_decode = true,
        .enable_audio_jitter_buffer = true,
        .audio_codec_opt = {
            .audio_codec_type = AUDIO_CODEC_TYPE_G722,
            .pcm_sample_rate = AUDIO_RATE,
            .pcm_channel_num = 1,
            .pcm_duration = FRAME_MS,
        },
    };
    if (agora_rtc_join_channel(connection, params->channel, params->uid,
                              params->token, &options) != 0) {
        disconnect(a);
        return ESP_FAIL;
    }
    a->join_started = xTaskGetTickCount();
    return ESP_OK;
}

static void playback_task(void *ctx)
{
    struct app_agora *a = ctx;
    while (!atomic_load(&a->stopping)) {
        if (xQueueReceive(a->playback, &a->playing, pdMS_TO_TICKS(FRAME_MS)) != pdTRUE) {
            continue;
        }
        size_t samples = a->playing.bytes / sizeof(int16_t);
        bool voice = false;
        for (size_t i = 0; i < samples; i++) {
            int16_t sample = a->playing.pcm[i];
            a->output[2 * i] = sample;
            a->output[2 * i + 1] = sample;
            voice |= sample > SPEECH_AMPLITUDE || sample < -SPEECH_AMPLITUDE;
        }
        portENTER_CRITICAL(&callback_lock);
        if (voice && a->has_connection && !a->connection_failed) {
            a->last_voice = xTaskGetTickCount();
        }
        portEXIT_CRITICAL(&callback_lock);
        esp_codec_dev_write(a->audio.speaker, a->output, a->playing.bytes * 2);
    }
    xSemaphoreGive(a->stopped);
    vTaskDelete(NULL);
}

static void service_rtc(struct app_agora *a)
{
    portENTER_CRITICAL(&callback_lock);
    bool confirmed = a->join_confirmed;
    bool failed = a->connection_failed;
    TickType_t last_voice = a->last_voice;
    portEXIT_CRITICAL(&callback_lock);

    TickType_t now = xTaskGetTickCount();
    bool timed_out = a->state == APP_AGORA_STATE_JOINING && !confirmed &&
                     now - a->join_started >= pdMS_TO_TICKS(JOIN_TIMEOUT_MS);
    if (failed || timed_out) {
        disconnect(a);
        report(a, APP_AGORA_STATE_FAILED, timed_out ? ESP_ERR_TIMEOUT : ESP_FAIL);
        return;
    }
    if (confirmed && a->state == APP_AGORA_STATE_JOINING) {
        report(a, APP_AGORA_STATE_JOINED, ESP_OK);
    }
    if (a->state != APP_AGORA_STATE_JOINED) {
        return;
    }

    speaking(a, last_voice && now - last_voice < pdMS_TO_TICKS(SPEECH_HOLD_MS));
    if (esp_codec_dev_read(a->audio.mic, a->capture, sizeof(a->capture)) != ESP_CODEC_DEV_OK) {
        disconnect(a);
        report(a, APP_AGORA_STATE_FAILED, ESP_FAIL);
        return;
    }
    if (!a->muted) {
        for (size_t i = 0; i < FRAME_SAMPLES; i++) {
            a->capture[i] = a->capture[2 * i];
        }
        audio_frame_info_t frame = {.data_type = AUDIO_DATA_TYPE_PCM};
        if (agora_rtc_send_audio_data(a->connection, a->capture, sizeof(a->capture) / 2, &frame) == 0) {
            diag_tx_ok++;
        } else {
            diag_tx_fail++;
        }
    }
    static TickType_t diag_next;
    if (xTaskGetTickCount() >= diag_next) {
        diag_next = xTaskGetTickCount() + pdMS_TO_TICKS(5000);
        ESP_LOGW(TAG, "DIAG rx_total=%u agent_pcm=%u other=%u (last uid=%u type=%u) tx_ok=%u tx_fail=%u muted=%d",
                 (unsigned)diag_rx_total, (unsigned)diag_rx_agent_pcm, (unsigned)diag_rx_other,
                 (unsigned)diag_last_uid, (unsigned)diag_last_type, (unsigned)diag_tx_ok,
                 (unsigned)diag_tx_fail, (int)a->muted);
    }
}

static void control_task(void *ctx)
{
    struct app_agora *a = ctx;
    command_t cmd;
    for (;;) {
        TickType_t wait = a->state == APP_AGORA_STATE_JOINED ? 0 : pdMS_TO_TICKS(20);
        if (xQueueReceive(a->commands, &cmd, wait) == pdTRUE) {
            if (cmd.kind == STOP) {
                break;
            }
            if (cmd.kind == JOIN) {
                report(a, APP_AGORA_STATE_JOINING, ESP_OK);
                esp_err_t err = join_channel(a, cmd.join);
                explicit_bzero(cmd.join, sizeof(*cmd.join));
                free(cmd.join);
                if (err != ESP_OK) {
                    report(a, APP_AGORA_STATE_FAILED, err);
                }
            } else if (cmd.kind == LEAVE) {
                disconnect(a);
                report(a, APP_AGORA_STATE_IDLE, ESP_OK);
                atomic_store(&a->accepting_join, true);
            } else if (a->state == APP_AGORA_STATE_JOINED &&
                       agora_rtc_mute_local_audio(a->connection, cmd.muted) == 0) {
                a->muted = cmd.muted;
            }
        }
        service_rtc(a);
    }
    disconnect(a);
    if (rtc_ready) {
        agora_rtc_fini();
        rtc_ready = false;
    }
    atomic_store(&a->stopping, true);
    xSemaphoreGive(a->stopped);
    vTaskDelete(NULL);
}

static void release(struct app_agora *a)
{
    portENTER_CRITICAL(&callback_lock);
    active = NULL;
    portEXIT_CRITICAL(&callback_lock);
    station_audio_close(&a->audio);
    if (a->commands) {
        vQueueDelete(a->commands);
    }
    if (a->playback) {
        vQueueDelete(a->playback);
    }
    if (a->stopped) {
        vSemaphoreDelete(a->stopped);
    }
    free(a);
}

esp_err_t app_agora_create(const app_agora_callbacks_t *callbacks, app_agora_handle_t *out_handle)
{
    if (!callbacks || !out_handle) {
        return ESP_ERR_INVALID_ARG;
    }
    *out_handle = NULL;
    struct app_agora *a = calloc(1, sizeof(*a));
    if (!a) {
        return ESP_ERR_NO_MEM;
    }
    portENTER_CRITICAL(&callback_lock);
    bool already_active = active != NULL;
    if (!already_active) {
        active = a;
    }
    portEXIT_CRITICAL(&callback_lock);
    if (already_active) {
        free(a);
        return ESP_ERR_INVALID_STATE;
    }

    a->callbacks = *callbacks;
    atomic_init(&a->accepting_join, true);
    atomic_init(&a->stopping, false);
    a->commands = xQueueCreate(4, sizeof(command_t));
    a->playback = xQueueCreate(PLAYBACK_FRAMES, sizeof(playback_frame_t));
    a->stopped = xSemaphoreCreateCounting(2, 0);
    esp_err_t err = ESP_ERR_NO_MEM;
    if (!a->commands || !a->playback || !a->stopped) {
        goto fail;
    }
    err = station_audio_open(&a->audio);
    if (err != ESP_OK) {
        goto fail;
    }
    err = ESP_ERR_NO_MEM;
    if (xTaskCreate(playback_task, "agora_play", 4096, a, 5, NULL) != pdPASS) {
        goto fail;
    }
    if (xTaskCreate(control_task, "agora_rtc", 8192, a, 5, NULL) != pdPASS) {
        atomic_store(&a->stopping, true);
        xSemaphoreTake(a->stopped, portMAX_DELAY);
        goto fail;
    }
    *out_handle = a;
    return ESP_OK;

fail:
    release(a);
    return err;
}

esp_err_t app_agora_join(app_agora_handle_t a, const app_agora_join_params_t *params)
{
    if (!a || !params || !params->uid || !params->app_id[0] || !params->channel[0] ||
        !memchr(params->app_id, 0, sizeof(params->app_id)) ||
        !memchr(params->channel, 0, sizeof(params->channel)) ||
        !memchr(params->token, 0, sizeof(params->token))) {
        return ESP_ERR_INVALID_ARG;
    }
    if (strcmp(params->app_id, "mock-app-id") == 0) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (!atomic_exchange(&a->accepting_join, false)) {
        return ESP_ERR_INVALID_STATE;
    }
    command_t cmd = {.kind = JOIN, .join = malloc(sizeof(*params))};
    if (cmd.join) {
        *cmd.join = *params;
        if (xQueueSend(a->commands, &cmd, 0) == pdTRUE) {
            return ESP_OK;
        }
        explicit_bzero(cmd.join, sizeof(*cmd.join));
        free(cmd.join);
    }
    atomic_store(&a->accepting_join, true);
    return ESP_ERR_NO_MEM;
}

esp_err_t app_agora_leave(app_agora_handle_t a)
{
    const command_t cmd = {.kind = LEAVE};
    return !a ? ESP_ERR_INVALID_ARG :
           xQueueSend(a->commands, &cmd, 0) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t app_agora_set_mic_muted(app_agora_handle_t a, bool muted)
{
    const command_t cmd = {.kind = MUTE, .muted = muted};
    return !a ? ESP_ERR_INVALID_ARG :
           xQueueSend(a->commands, &cmd, 0) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t app_agora_destroy(app_agora_handle_t *handle)
{
    if (!handle) {
        return ESP_ERR_INVALID_ARG;
    }
    if (*handle) {
        struct app_agora *a = *handle;
        const command_t cmd = {.kind = STOP};
        xQueueSend(a->commands, &cmd, portMAX_DELAY);
        xSemaphoreTake(a->stopped, portMAX_DELAY);
        xSemaphoreTake(a->stopped, portMAX_DELAY);
        release(a);
        *handle = NULL;
    }
    return ESP_OK;
}
