// SPDX-License-Identifier: Apache-2.0
#include "state_json.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"

static void copy_str(char *dst, size_t size, const cJSON *item)
{
    const char *text = cJSON_IsString(item) ? item->valuestring : "";
    snprintf(dst, size, "%s", text ? text : "");
}

static double num(const cJSON *item, double fallback)
{
    return cJSON_IsNumber(item) ? item->valuedouble : fallback;
}

static app_backend_stage_t parse_stage(const cJSON *item)
{
    static const struct {
        const char *name;
        app_backend_stage_t stage;
    } stages[] = {
        {"scan_label", APP_BACKEND_STAGE_SCAN_LABEL},
        {"packing", APP_BACKEND_STAGE_PACKING},
        {"inspection", APP_BACKEND_STAGE_INSPECTION},
        {"final_scan", APP_BACKEND_STAGE_FINAL_SCAN},
    };
    if (cJSON_IsString(item)) {
        for (size_t i = 0; i < sizeof(stages) / sizeof(stages[0]); ++i) {
            if (strcmp(item->valuestring, stages[i].name) == 0) {
                return stages[i].stage;
            }
        }
    }
    return APP_BACKEND_STAGE_UNKNOWN;
}

static void parse_inspection(const cJSON *insp, app_backend_state_t *s)
{
    if (!cJSON_IsObject(insp)) {
        return;
    }
    s->has_inspection = true;
    const cJSON *verdict = cJSON_GetObjectItemCaseSensitive(insp, "verdict");
    s->inspection_passed = cJSON_IsString(verdict) && strcmp(verdict->valuestring, "pass") == 0;
    s->inspection_overridden = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(insp, "overridden"));
    s->inspection_attempt = (uint8_t)num(cJSON_GetObjectItemCaseSensitive(insp, "attempt"), 0);
    s->inspection_confidence = (float)num(cJSON_GetObjectItemCaseSensitive(insp, "confidence"), 0);
    copy_str(s->inspection_notes, sizeof(s->inspection_notes),
             cJSON_GetObjectItemCaseSensitive(insp, "notes"));

    const cJSON *checks = cJSON_GetObjectItemCaseSensitive(insp, "lines");
    const cJSON *check;
    cJSON_ArrayForEach(check, checks) {
        const cJSON *sku = cJSON_GetObjectItemCaseSensitive(check, "sku");
        if (!cJSON_IsString(sku)) {
            continue;
        }
        for (uint8_t i = 0; i < s->line_count; ++i) {
            if (strcmp(s->lines[i].sku, sku->valuestring) == 0) {
                s->lines[i].seen = (uint16_t)num(cJSON_GetObjectItemCaseSensitive(check, "seen"), 0);
            }
        }
    }

    size_t used = 0;
    const cJSON *item;
    cJSON_ArrayForEach(item, cJSON_GetObjectItemCaseSensitive(insp, "unexpected")) {
        if (!cJSON_IsString(item) || used >= sizeof(s->inspection_unexpected) - 1) {
            continue;
        }
        int n = snprintf(s->inspection_unexpected + used, sizeof(s->inspection_unexpected) - used,
                         "%s%s", used ? ", " : "", item->valuestring);
        used += n > 0 ? (size_t)n : 0;
    }
}

esp_err_t state_json_parse(const char *json, size_t len, app_backend_state_t *out)
{
    if (!json || !out) {
        return ESP_ERR_INVALID_ARG;
    }
    cJSON *root = cJSON_ParseWithLength(json, len);
    if (!cJSON_IsObject(root) || !cJSON_IsNumber(cJSON_GetObjectItemCaseSensitive(root, "version"))) {
        cJSON_Delete(root);
        return ESP_ERR_INVALID_RESPONSE;
    }
    /* Build into a scratch copy so a failure never leaves out half-written. */
    app_backend_state_t *s = calloc(1, sizeof(*s));
    if (!s) {
        cJSON_Delete(root);
        return ESP_ERR_NO_MEM;
    }
    s->version = (uint32_t)num(cJSON_GetObjectItemCaseSensitive(root, "version"), 0);
    s->stage = parse_stage(cJSON_GetObjectItemCaseSensitive(root, "stage"));
    s->busy = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root, "busy"));
    copy_str(s->packer, sizeof(s->packer), cJSON_GetObjectItemCaseSensitive(root, "packer"));

    const cJSON *order = cJSON_GetObjectItemCaseSensitive(root, "order");
    if (cJSON_IsObject(order)) {
        copy_str(s->order_id, sizeof(s->order_id), cJSON_GetObjectItemCaseSensitive(order, "id"));
    }

    const cJSON *line;
    cJSON_ArrayForEach(line, cJSON_GetObjectItemCaseSensitive(root, "lines")) {
        if (s->line_count >= APP_BACKEND_MAX_LINES) {
            s->lines_truncated = true;
            break;
        }
        app_backend_line_t *l = &s->lines[s->line_count++];
        copy_str(l->sku, sizeof(l->sku), cJSON_GetObjectItemCaseSensitive(line, "sku"));
        copy_str(l->name, sizeof(l->name), cJSON_GetObjectItemCaseSensitive(line, "name"));
        copy_str(l->variant, sizeof(l->variant), cJSON_GetObjectItemCaseSensitive(line, "variant"));
        l->qty = (uint16_t)num(cJSON_GetObjectItemCaseSensitive(line, "qty"), 0);
        l->has_image = cJSON_IsString(cJSON_GetObjectItemCaseSensitive(line, "image_url"));
    }

    const cJSON *packing = cJSON_GetObjectItemCaseSensitive(root, "packing");
    if (cJSON_IsObject(packing)) {
        s->packing_index = (uint8_t)num(cJSON_GetObjectItemCaseSensitive(packing, "index"), 0);
        s->packing_total = (uint8_t)num(cJSON_GetObjectItemCaseSensitive(packing, "total"), 0);
        s->packing_done = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(packing, "done"));
    }

    parse_inspection(cJSON_GetObjectItemCaseSensitive(root, "inspection"), s);

    const cJSON *alert = cJSON_GetObjectItemCaseSensitive(root, "alert");
    if (cJSON_IsObject(alert)) {
        s->has_alert = true;
        copy_str(s->alert_code, sizeof(s->alert_code), cJSON_GetObjectItemCaseSensitive(alert, "code"));
        copy_str(s->alert_message, sizeof(s->alert_message),
                 cJSON_GetObjectItemCaseSensitive(alert, "message"));
    }

    const cJSON *last = cJSON_GetObjectItemCaseSensitive(root, "last_result");
    if (cJSON_IsObject(last)) {
        s->has_last_result = true;
        copy_str(s->last_order_id, sizeof(s->last_order_id),
                 cJSON_GetObjectItemCaseSensitive(last, "order_id"));
        s->last_overridden = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(last, "overridden"));
    }

    const cJSON *capture = cJSON_GetObjectItemCaseSensitive(root, "capture");
    if (cJSON_IsObject(capture)) {
        const cJSON *kind = cJSON_GetObjectItemCaseSensitive(capture, "kind");
        if (cJSON_IsString(kind) && strcmp(kind->valuestring, "label") == 0) {
            s->capture = APP_BACKEND_CAPTURE_LABEL;
        } else if (cJSON_IsString(kind) && strcmp(kind->valuestring, "parcel") == 0) {
            s->capture = APP_BACKEND_CAPTURE_PARCEL;
        }
        s->capture_seq = (uint32_t)num(cJSON_GetObjectItemCaseSensitive(capture, "seq"), 0);
    }

    cJSON_Delete(root);
    *out = *s;
    free(s);
    return ESP_OK;
}

esp_err_t state_json_parse_voice(const char *json, size_t len, app_agora_join_params_t *out)
{
    if (!json || !out) {
        return ESP_ERR_INVALID_ARG;
    }
    cJSON *root = cJSON_ParseWithLength(json, len);
    const cJSON *channel = cJSON_GetObjectItemCaseSensitive(root, "channel");
    const cJSON *uid = cJSON_GetObjectItemCaseSensitive(root, "uid");
    if (!cJSON_IsString(channel) || !cJSON_IsNumber(uid)) {
        cJSON_Delete(root);
        return ESP_ERR_INVALID_RESPONSE;
    }
    app_agora_join_params_t params = {0};
    copy_str(params.app_id, sizeof(params.app_id), cJSON_GetObjectItemCaseSensitive(root, "app_id"));
    copy_str(params.channel, sizeof(params.channel), channel);
    copy_str(params.token, sizeof(params.token), cJSON_GetObjectItemCaseSensitive(root, "token"));
    params.uid = (uint32_t)uid->valuedouble;
    cJSON_Delete(root);
    *out = params;
    return ESP_OK;
}
