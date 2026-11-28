// SPDX-License-Identifier: Apache-2.0
#pragma once

/*
 * app_agora — AGORA part. Contract owned jointly; see docs/parc/interfaces.md.
 * Changing this header: update docs/parc/interfaces.md in the same commit and tell the team.
 */

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define APP_AGORA_APP_ID_MAX   64   /**< Bytes incl. NUL. */
#define APP_AGORA_CHANNEL_MAX  64   /**< Bytes incl. NUL. */
#define APP_AGORA_TOKEN_MAX    512  /**< Bytes incl. NUL. */

typedef struct app_agora *app_agora_handle_t;

/** Everything needed to join one RTC channel. Produced by the backend (app_backend). */
typedef struct {
    char app_id[APP_AGORA_APP_ID_MAX];
    char channel[APP_AGORA_CHANNEL_MAX];
    char token[APP_AGORA_TOKEN_MAX];
    uint32_t uid;                     /**< This device's RTC user id. */
} app_agora_join_params_t;

typedef enum {
    APP_AGORA_STATE_IDLE = 0,         /**< Not in a channel. */
    APP_AGORA_STATE_JOINING,
    APP_AGORA_STATE_JOINED,           /**< Mic streaming up; remote audio playing. */
    APP_AGORA_STATE_FAILED,           /**< Join or connection lost; call leave() then retry. */
} app_agora_state_t;

/** Callbacks run on an Agora-owned task. They must not block or call back into app_agora. */
typedef struct {
    void (*on_state)(app_agora_state_t state, esp_err_t reason, void *ctx);
    /** Remote (agent) speech started/stopped; used to drive the SPEAKING status. May be NULL. */
    void (*on_remote_speaking)(bool speaking, void *ctx);
    void *ctx;
} app_agora_callbacks_t;

/** Initialise audio + SDK. Call once after Wi-Fi is up. callbacks must be non-NULL. */
esp_err_t app_agora_create(const app_agora_callbacks_t *callbacks, app_agora_handle_t *out_handle);

/** Start joining; result reported via on_state. params is copied. Non-blocking. */
esp_err_t app_agora_join(app_agora_handle_t handle, const app_agora_join_params_t *params);

/** Leave the channel (no-op when idle). Reports APP_AGORA_STATE_IDLE via on_state. */
esp_err_t app_agora_leave(app_agora_handle_t handle);

/** Mute/unmute the local microphone while joined. */
esp_err_t app_agora_set_mic_muted(app_agora_handle_t handle, bool muted);

/** Leave if needed and release everything; clears *handle. */
esp_err_t app_agora_destroy(app_agora_handle_t *handle);

#ifdef __cplusplus
}
#endif
