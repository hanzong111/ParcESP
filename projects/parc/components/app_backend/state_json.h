// SPDX-License-Identifier: Apache-2.0
#pragma once
/* Private to app_backend: pure JSON -> struct parsing, no ESP-IDF dependencies
 * besides esp_err.h, so it can be unit-tested on the host (see test/host/). */

#include <stddef.h>

#include "app_backend.h"

/** Parse a station state object. On failure out is left unchanged. */
esp_err_t state_json_parse(const char *json, size_t len, app_backend_state_t *out);

/** Parse {"app_id","channel","token","uid"}. On failure out is left unchanged. */
esp_err_t state_json_parse_voice(const char *json, size_t len, app_agora_join_params_t *out);
