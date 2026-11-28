// SPDX-License-Identifier: Apache-2.0
#include "app_session_map.h"

#include <string.h>

/* Copy with truncation to the screen's field size, never splitting a UTF-8 character. */
static void copy_text(char *dst, size_t size, const char *src)
{
    size_t n = strnlen(src, size - 1);
    if (n == size - 1) {
        while (n > 0 && ((unsigned char)src[n] & 0xC0) == 0x80) {
            --n;   /* src[n] is a continuation byte: drop the partial character */
        }
    }
    memcpy(dst, src, n);
    dst[n] = '\0';
}

#define COPY(dst, src) copy_text((dst), sizeof(dst), (src))

static uint8_t clamp_u8(unsigned value)
{
    return value > 255u ? 255u : (uint8_t)value;
}

static app_ui_stage_t map_stage(app_backend_stage_t stage)
{
    switch (stage) {
    case APP_BACKEND_STAGE_PACKING:
        return APP_UI_STAGE_PACKING;
    case APP_BACKEND_STAGE_INSPECTION:
        return APP_UI_STAGE_INSPECTION;
    case APP_BACKEND_STAGE_FINAL_SCAN:
        return APP_UI_STAGE_FINAL_SCAN;
    default:
        return APP_UI_STAGE_SCAN_LABEL;
    }
}

void app_session_map_state(const app_backend_state_t *in, app_ui_station_t *out)
{
    memset(out, 0, sizeof(*out));
    out->version = in->version;
    out->stage = map_stage(in->stage);
    out->busy = in->busy;
    COPY(out->packer, in->packer);

    out->has_order = in->order_id[0] != '\0';
    COPY(out->order_id, in->order_id);
    const uint8_t lines = in->line_count < APP_UI_MAX_LINES ? in->line_count : APP_UI_MAX_LINES;
    out->line_count = lines;
    for (uint8_t i = 0; i < lines; ++i) {
        COPY(out->lines[i].sku, in->lines[i].sku);
        COPY(out->lines[i].name, in->lines[i].name);
        COPY(out->lines[i].variant, in->lines[i].variant);
        out->lines[i].qty = clamp_u8(in->lines[i].qty);
    }
    out->pack_index = in->packing_index;

    out->has_inspection = in->has_inspection;
    if (in->has_inspection) {
        out->inspection_passed = in->inspection_passed;
        float pct = in->inspection_confidence * 100.0f + 0.5f;
        out->confidence_pct = pct < 0 ? 0 : pct > 100 ? 100 : (uint8_t)pct;
        out->attempt = in->inspection_attempt;
        out->overridden = in->inspection_overridden;
        out->check_count = lines;
        for (uint8_t i = 0; i < lines; ++i) {
            COPY(out->checks[i].sku, in->lines[i].sku);
            out->checks[i].expected = clamp_u8(in->lines[i].qty);
            out->checks[i].seen = clamp_u8(in->lines[i].seen);
        }
        COPY(out->unexpected, in->inspection_unexpected);
        COPY(out->notes, in->inspection_notes);
    }

    out->alert = in->has_alert ? app_ui_alert_from_code(in->alert_code) : APP_UI_ALERT_NONE;
    if (in->has_alert) {
        COPY(out->alert_message, in->alert_message);
    }

    out->has_last_result = in->has_last_result;
    COPY(out->last_order_id, in->last_order_id);
    out->last_overridden = in->last_overridden;
}
