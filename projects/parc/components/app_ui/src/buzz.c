// SPDX-License-Identifier: Apache-2.0
/* Buzz mascot expressions and animation. See buzz.h; shapes in ui/build_scene.py. */

#include "buzz.h"

#include <stddef.h>

#include "bundle_gsp.h"

#define BLINK_EVERY_MS 3600u
#define BLINK_FOR_MS 160u
#define SCAN_PERIOD_MS 650u

#define CHECK(expr)                                  \
    do {                                             \
        const esp_gsp_err_t e_ = (expr);             \
        if (e_ != ESP_GSP_OK && err == ESP_GSP_OK) { \
            err = e_;                                \
        }                                            \
    } while (0)

typedef esp_gsp_err_t (*play_fn)(esp_gsp_handle_t, int32_t, int32_t,
                                 const esp_gsp_animation_config_t *);
typedef esp_gsp_err_t (*stop_fn)(esp_gsp_handle_t);
typedef esp_gsp_err_t (*set_i32_fn)(esp_gsp_handle_t, int32_t);
typedef esp_gsp_err_t (*set_text_fn)(esp_gsp_handle_t, const char *);
typedef esp_gsp_err_t (*set_visible_fn)(esp_gsp_handle_t, bool);
typedef esp_gsp_err_t (*set_color_fn)(esp_gsp_handle_t, uint32_t);

/* Generated setters and geometry of one Buzz (values from build_scene.py). */
typedef struct {
    play_fn float_play;
    stop_fn float_stop;
    set_i32_fn float_set;
    play_fn wing_play[2];
    stop_fn wing_stop[2];
    set_i32_fn wing_set[2];
    play_fn scan_play;
    stop_fn scan_stop;
    set_visible_fn scan_visible;
    set_text_fn eyes;
    set_text_fn mouth;
    set_color_fn glow[2];
    set_visible_fn sparkles;
    set_visible_fn bubble;   /* NULL on the mini Buzz */
    set_visible_fn sleep_z;  /* NULL on the mini Buzz */
    set_visible_fn alert;    /* NULL on the mini Buzz */
    set_visible_fn waves;    /* NULL on the mini Buzz */
    int32_t base_y;          /* root y relative to its parent */
    int32_t wing_h, wing_min_h;
    int32_t scan_min_x, scan_max_x;
} buzz_parts_t;

static const buzz_parts_t parts[BUZZ_INSTANCES] = {
    [BUZZ_BIG] = {
        gsp_parc_bz_play_y, gsp_parc_bz_stop_y, gsp_parc_bz_set_y,
        {gsp_parc_bz_wl_play_h, gsp_parc_bz_wr_play_h},
        {gsp_parc_bz_wl_stop_h, gsp_parc_bz_wr_stop_h},
        {gsp_parc_bz_wl_set_h, gsp_parc_bz_wr_set_h},
        gsp_parc_bz_scan_play_x, gsp_parc_bz_scan_stop_x, gsp_parc_bz_scan_set_visible,
        gsp_parc_bz_eyes_set_text, gsp_parc_bz_mouth_set_text,
        {gsp_parc_bz_gl_set_color_rgb888, gsp_parc_bz_gr_set_color_rgb888},
        gsp_parc_bz_spk_set_visible, gsp_parc_bz_bub_set_visible, gsp_parc_bz_z_set_visible,
        gsp_parc_bz_alert_set_visible, gsp_parc_bz_wave_set_visible,
        .base_y = 14, .wing_h = 24, .wing_min_h = 12, .scan_min_x = 4, .scan_max_x = 49,
    },
    [BUZZ_MINI] = {
        gsp_parc_bm_play_y, gsp_parc_bm_stop_y, gsp_parc_bm_set_y,
        {gsp_parc_bm_wl_play_h, gsp_parc_bm_wr_play_h},
        {gsp_parc_bm_wl_stop_h, gsp_parc_bm_wr_stop_h},
        {gsp_parc_bm_wl_set_h, gsp_parc_bm_wr_set_h},
        gsp_parc_bm_scan_play_x, gsp_parc_bm_scan_stop_x, gsp_parc_bm_scan_set_visible,
        gsp_parc_bm_eyes_set_text, gsp_parc_bm_mouth_set_text,
        {gsp_parc_bm_gl_set_color_rgb888, gsp_parc_bm_gr_set_color_rgb888},
        gsp_parc_bm_spk_set_visible, NULL, NULL, NULL, NULL,
        .base_y = 4, .wing_h = 14, .wing_min_h = 7, .scan_min_x = 2, .scan_max_x = 29,
    },
};

/* How each mood looks and moves. */
typedef struct {
    const char *eyes;
    const char *mouth;
    uint32_t glow;          /* headphone LEDs, 0xRRGGBB */
    uint16_t float_ms;      /* one up-or-down sweep; 0 = still */
    uint8_t float_px;
    uint16_t flap_ms;       /* one wing beat; 0 = wings still */
    bool scan;
    bool sparkles, bubble, sleep_z, alert;
    bool blinks;
} mood_look_t;

static const mood_look_t looks[] = {
    [BUZZ_OFF] = {"^  ^", "◡", 0x65D6BD, 0, 0, 0, false, false, false, false, false, false},
    [BUZZ_SLEEPY] = {"–  –", "", 0x2F6B5B, 2200, 2, 0, false, false, false, true, false, false},
    [BUZZ_IDLE] = {"^  ^", "◡", 0x65D6BD, 1500, 3, 240, false, false, false, false, false, true},
    [BUZZ_SCANNING] = {"[ ||| ]", "", 0x65D6BD, 1100, 2, 150, true, false, false, false, false, false},
    [BUZZ_THINKING] = {"•  •", "–", 0xFFC15E, 1300, 2, 190, false, false, true, false, false, true},
    [BUZZ_HAPPY] = {"^  ^", "◡", 0x4CDB89, 800, 4, 130, false, true, false, false, false, false},
    [BUZZ_WORRIED] = {"●  ●", "o", 0xFFC15E, 1700, 2, 280, false, false, false, false, false, true},
    [BUZZ_ERROR] = {"●  ●", "◠", 0xFF7188, 2000, 2, 360, false, false, false, false, true, true},
    [BUZZ_CELEBRATE] = {">  <", "◡", 0x4CDB89, 450, 3, 90, false, true, false, false, false, false},
};

static esp_gsp_err_t show_eyes(const buzz_t *b, esp_gsp_handle_t ui)
{
    const buzz_parts_t *p = &parts[b->instance];
    if (b->blink_left_ms) {
        return p->eyes(ui, "–  –");
    }
    return p->eyes(ui, b->speaking && b->mood == BUZZ_IDLE ? "●  ●" : looks[b->mood].eyes);
}

static esp_gsp_err_t apply(buzz_t *b, esp_gsp_handle_t ui)
{
    esp_gsp_err_t err = ESP_GSP_OK;
    const buzz_parts_t *p = &parts[b->instance];
    const mood_look_t *look = &looks[b->mood];
    const bool talking = b->speaking && b->mood == BUZZ_IDLE;

    CHECK(show_eyes(b, ui));
    CHECK(p->mouth(ui, talking ? "o" : look->mouth));
    CHECK(p->glow[0](ui, look->glow));
    CHECK(p->glow[1](ui, look->glow));
    CHECK(p->sparkles(ui, look->sparkles));
    if (p->bubble) {
        CHECK(p->bubble(ui, look->bubble));
        CHECK(p->sleep_z(ui, look->sleep_z));
        CHECK(p->alert(ui, look->alert));
        CHECK(p->waves(ui, talking));
    }

    /* Floating: alternate up and down around the authored position. */
    if (look->float_ms) {
        const esp_gsp_animation_config_t cfg = {
            .duration_ms = look->float_ms, .iterations = 0, .alternate = true,
            .ease = ESP_GSP_EASE_IN_OUT,
        };
        CHECK(p->float_play(ui, p->base_y - look->float_px, p->base_y + look->float_px, &cfg));
    } else {
        CHECK(p->float_stop(ui));
        CHECK(p->float_set(ui, p->base_y));
    }

    /* Wings: the height squashes and recovers, which reads as a flap. Both wings use the
     * same config, submitted back to back, so they beat in step and stay mirrored. */
    for (int i = 0; i < 2; ++i) {
        if (look->flap_ms) {
            const esp_gsp_animation_config_t cfg = {
                .duration_ms = look->flap_ms, .iterations = 0, .alternate = true,
                .ease = ESP_GSP_EASE_LINEAR,
            };
            CHECK(p->wing_play[i](ui, p->wing_h, p->wing_min_h, &cfg));
        } else {
            CHECK(p->wing_stop[i](ui));
            CHECK(p->wing_set[i](ui, p->wing_h));
        }
    }

    /* Scan line across the visor while reading a label. */
    CHECK(p->scan_visible(ui, look->scan));
    if (look->scan) {
        const esp_gsp_animation_config_t cfg = {
            .duration_ms = SCAN_PERIOD_MS, .iterations = 0, .alternate = true,
            .ease = ESP_GSP_EASE_IN_OUT,
        };
        CHECK(p->scan_play(ui, p->scan_min_x, p->scan_max_x, &cfg));
    } else {
        CHECK(p->scan_stop(ui));
    }
    b->applied = true;
    return err;
}

void buzz_init(buzz_t *b)
{
    *b = (buzz_t) {.instance = BUZZ_BIG, .mood = BUZZ_OFF, .blink_in_ms = BLINK_EVERY_MS};
}

esp_gsp_err_t buzz_set(buzz_t *b, esp_gsp_handle_t ui, buzz_instance_t instance,
                       buzz_mood_t mood)
{
    if (instance >= BUZZ_INSTANCES || mood > BUZZ_CELEBRATE) {
        return ESP_GSP_ERR_INVALID_ARG;
    }
    if (b->applied && b->instance == instance && b->mood == mood) {
        return ESP_GSP_OK;
    }
    if (b->applied && b->instance != instance) {
        /* Park the copy that is going away so it doesn't keep animating. */
        const buzz_parts_t *old = &parts[b->instance];
        old->float_stop(ui);
        old->wing_stop[0](ui);
        old->wing_stop[1](ui);
        old->scan_stop(ui);
    }
    b->instance = instance;
    b->mood = mood;
    b->blink_left_ms = 0;
    if (mood == BUZZ_OFF) {
        b->applied = true;
        const buzz_parts_t *p = &parts[instance];
        esp_gsp_err_t err = ESP_GSP_OK;
        CHECK(p->float_stop(ui));
        CHECK(p->wing_stop[0](ui));
        CHECK(p->wing_stop[1](ui));
        CHECK(p->scan_stop(ui));
        return err;
    }
    return apply(b, ui);
}

esp_gsp_err_t buzz_set_speaking(buzz_t *b, esp_gsp_handle_t ui, bool speaking)
{
    if (b->speaking == speaking) {
        return ESP_GSP_OK;
    }
    b->speaking = speaking;
    return b->applied && b->mood != BUZZ_OFF ? apply(b, ui) : ESP_GSP_OK;
}

esp_gsp_err_t buzz_tick(buzz_t *b, esp_gsp_handle_t ui, uint32_t elapsed_ms)
{
    if (!b->applied || b->mood == BUZZ_OFF || !looks[b->mood].blinks) {
        return ESP_GSP_OK;
    }
    if (b->blink_left_ms) {
        b->blink_left_ms = elapsed_ms >= b->blink_left_ms ? 0 : b->blink_left_ms - elapsed_ms;
        return b->blink_left_ms ? ESP_GSP_OK : show_eyes(b, ui);
    }
    if (elapsed_ms < b->blink_in_ms) {
        b->blink_in_ms -= elapsed_ms;
        return ESP_GSP_OK;
    }
    b->blink_in_ms = BLINK_EVERY_MS;
    b->blink_left_ms = BLINK_FOR_MS;
    return show_eyes(b, ui);
}
