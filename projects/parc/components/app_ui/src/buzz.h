// SPDX-License-Identifier: Apache-2.0
#pragma once

/*
 * Buzz, the robotic-bee mascot. Purely decorative: it reads nothing from the
 * workflow except the mood the view picks, and it never handles input.
 *
 * Two copies live in the scene (ui/build_scene.py): a large one on the status page and
 * a small one in the "order complete" banner. Floating, wing flaps and the scan line
 * are framework property animations (they pause while their page is hidden); only the
 * blink is timed here. Render task only.
 */

#include <stdbool.h>
#include <stdint.h>
#include "esp_gsp.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    BUZZ_OFF = 0,     /* page without Buzz */
    BUZZ_SLEEPY,      /* waiting for the server */
    BUZZ_IDLE,        /* ready */
    BUZZ_SCANNING,    /* reading a label */
    BUZZ_THINKING,    /* inspecting / checking */
    BUZZ_HAPPY,       /* success */
    BUZZ_WORRIED,     /* warning (cancelled, duplicate) */
    BUZZ_ERROR,       /* error (unknown, unreadable, mismatch, vision error) */
    BUZZ_CELEBRATE,   /* order complete */
} buzz_mood_t;

typedef enum {
    BUZZ_BIG = 0,     /* status page */
    BUZZ_MINI,        /* order-complete banner */
    BUZZ_INSTANCES,
} buzz_instance_t;

typedef struct {
    buzz_instance_t instance;
    buzz_mood_t mood;
    bool speaking;            /* voice agent talking: sound waves + open eyes */
    bool applied;             /* instance/mood/speaking drawn */
    uint32_t blink_in_ms;     /* time to the next blink */
    uint32_t blink_left_ms;   /* > 0 while the eyes are closed */
} buzz_t;

void buzz_init(buzz_t *buzz);
/** Show `mood` on `instance` (no-op when unchanged). */
esp_gsp_err_t buzz_set(buzz_t *buzz, esp_gsp_handle_t ui, buzz_instance_t instance,
                       buzz_mood_t mood);
esp_gsp_err_t buzz_set_speaking(buzz_t *buzz, esp_gsp_handle_t ui, bool speaking);
/** Blink timing; call from the UI pump. */
esp_gsp_err_t buzz_tick(buzz_t *buzz, esp_gsp_handle_t ui, uint32_t elapsed_ms);

#ifdef __cplusplus
}
#endif
