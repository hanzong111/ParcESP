// SPDX-License-Identifier: Apache-2.0
/* Host unit test for the screen model (no GSP needed). Run: test/run_tests.sh */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "station_model.h"

static int failures;
#define EXPECT(cond)                                                            \
    do {                                                                        \
        if (!(cond)) {                                                          \
            fprintf(stderr, "%s:%d: expected %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                                         \
        }                                                                       \
    } while (0)

static app_ui_station_t st;

static void push(sm_t *m)
{
    st.version++;
    sm_set_state(m, &st);
}

static bool asked(const sm_t *m, app_ui_request_t r)
{
    for (uint8_t i = 0; i < m->request_count; ++i) {
        if (m->requests[i] == r) {
            return true;
        }
    }
    return false;
}

static void order_1001(void)
{
    const uint32_t version = st.version; /* versions only ever grow */
    memset(&st, 0, sizeof(st));
    st.version = version;
    st.stage = APP_UI_STAGE_PACKING;
    st.has_order = true;
    snprintf(st.order_id, sizeof(st.order_id), "ORD-1001");
    st.line_count = 2;
    st.lines[0] = (app_ui_line_t) {"MUG-BLU", "Ceramic mug", "Blue", 2};
    st.lines[1] = (app_ui_line_t) {"NB-A5", "Notebook", "A5", 1};
}

static void inspection(bool passed, uint8_t seen0, uint8_t seen1, const char *unexpected)
{
    st.has_inspection = true;
    st.inspection_passed = passed;
    st.confidence_pct = 90;
    st.attempt++;
    st.check_count = 2;
    st.checks[0] = (app_ui_check_t) {"MUG-BLU", 2, seen0};
    st.checks[1] = (app_ui_check_t) {"NB-A5", 1, seen1};
    snprintf(st.unexpected, sizeof(st.unexpected), "%s", unexpected);
}

static void test_full_flow(void)
{
    sm_t m;
    sm_init(&m);
    EXPECT(sm_screen(&m) == SCR_CONNECTING);
    memset(&st, 0, sizeof(st));
    push(&m);
    EXPECT(sm_screen(&m) == SCR_IDLE && sm_stage_index(&m) == 0);

    EXPECT(sm_touch(&m, SM_T_ST_FULL, 0) && asked(&m, APP_UI_REQ_CAPTURE_LABEL));
    EXPECT(sm_screen(&m) == SCR_WORKING);

    uint32_t v = st.version;
    order_1001();
    st.version = v;
    push(&m);
    EXPECT(sm_screen(&m) == SCR_ORDER);
    sm_touch(&m, SM_T_ORDER_START, 0);
    EXPECT(sm_screen(&m) == SCR_PACK && sm_stage_index(&m) == 1);
    sm_touch(&m, SM_T_PACK_NEXT, 0);
    EXPECT(asked(&m, APP_UI_REQ_NEXT) && sm_screen(&m) == SCR_PACK); /* no spinner */
    st.pack_index = 2;
    push(&m);
    EXPECT(sm_screen(&m) == SCR_PACKED);

    sm_touch(&m, SM_T_ST_RIGHT, 0);
    EXPECT(asked(&m, APP_UI_REQ_INSPECT) && sm_screen(&m) == SCR_WORKING);
    st.stage = APP_UI_STAGE_INSPECTION;
    st.busy = true;
    push(&m);
    EXPECT(sm_screen(&m) == SCR_ANALYSING && sm_stage_index(&m) == 2);

    /* failed: missing → PIN with a wrong PIN, then fixed and passed */
    st.busy = false;
    inspection(false, 2, 0, "");
    st.alert = APP_UI_ALERT_INSPECTION_FAILED;
    push(&m);
    EXPECT(sm_screen(&m) == SCR_QA && sm_qa_kind(&m.st) == SM_QA_MISSING);
    sm_touch(&m, SM_T_QA_LEFT, 0);
    EXPECT(sm_screen(&m) == SCR_PIN);
    sm_touch(&m, SM_T_PIN_DIGIT, 1);
    sm_touch(&m, SM_T_PIN_DIGIT, 2);
    sm_touch(&m, SM_T_PIN_BACK, 0);
    sm_touch(&m, SM_T_PIN_DIGIT, 9);
    sm_touch(&m, SM_T_PIN_OK, 0);
    EXPECT(asked(&m, APP_UI_REQ_OVERRIDE) && strcmp(m.pin_sent, "19") == 0);
    EXPECT(sm_screen(&m) == SCR_WORKING);
    st.alert = APP_UI_ALERT_WRONG_PIN;
    push(&m);
    EXPECT(sm_screen(&m) == SCR_PIN && m.pin[0] == '\0');
    sm_touch(&m, SM_T_PIN_CANCEL, 0);
    EXPECT(sm_screen(&m) == SCR_QA);

    sm_touch(&m, SM_T_QA_RIGHT, 0);
    EXPECT(asked(&m, APP_UI_REQ_INSPECT));
    st.alert = APP_UI_ALERT_NONE;
    st.stage = APP_UI_STAGE_FINAL_SCAN;
    inspection(true, 2, 1, "");
    push(&m);
    EXPECT(sm_screen(&m) == SCR_QA && sm_qa_kind(&m.st) == SM_QA_PASS);
    sm_touch(&m, SM_T_QA_LEFT, 0); /* hidden for pass: ignored */
    EXPECT(sm_screen(&m) == SCR_QA);
    sm_touch(&m, SM_T_QA_RIGHT, 0);
    EXPECT(sm_screen(&m) == SCR_READY_SEAL && sm_stage_index(&m) == 3);

    sm_touch(&m, SM_T_ST_FULL, 0);
    EXPECT(asked(&m, APP_UI_REQ_CAPTURE_LABEL));
    st.alert = APP_UI_ALERT_MISMATCH;
    push(&m);
    EXPECT(sm_screen(&m) == SCR_SEAL_ALERT);
    sm_touch(&m, SM_T_ST_RIGHT, 0);
    EXPECT(asked(&m, APP_UI_REQ_CAPTURE_LABEL));

    /* stage 5: backend resets and reports last_result */
    for (int i = 0; i < 20; ++i) {
        sm_tick(&m, 100);
    }
    memset(&st.lines, 0, sizeof(st.lines));
    v = st.version;
    memset(&st, 0, sizeof(st));
    st.version = v;
    st.has_last_result = true;
    snprintf(st.last_order_id, sizeof(st.last_order_id), "ORD-1001");
    push(&m);
    EXPECT(sm_screen(&m) == SCR_DONE && sm_stage_index(&m) == 4);
    EXPECT(m.summary.recorded && m.summary.attempts == 2 && m.summary.elapsed_ms == 2000);
    sm_touch(&m, SM_T_DONE_NEXT, 0);
    EXPECT(sm_screen(&m) == SCR_IDLE);
}

static void test_alerts_and_failures(void)
{
    sm_t m;
    sm_init(&m);
    memset(&st, 0, sizeof(st));
    st.alert = APP_UI_ALERT_DUPLICATE;
    push(&m);
    EXPECT(sm_screen(&m) == SCR_LABEL_ALERT);
    sm_touch(&m, SM_T_ST_LEFT, 0);
    EXPECT(sm_screen(&m) == SCR_IDLE);
    EXPECT(!sm_set_state(&m, &st)); /* same version: ignored */

    sm_touch(&m, SM_T_ST_FULL, 0);
    EXPECT(sm_screen(&m) == SCR_WORKING);
    sm_request_failed(&m, APP_UI_REQ_CAPTURE_LABEL, "Network error");
    EXPECT(sm_screen(&m) == SCR_IDLE && strcmp(m.toast, "Network error") == 0);
    EXPECT(sm_tick(&m, SM_TOAST_MS) && m.toast[0] == '\0');

    order_1001();
    st.stage = APP_UI_STAGE_INSPECTION;
    st.alert = APP_UI_ALERT_VISION_ERROR;
    push(&m);
    EXPECT(sm_screen(&m) == SCR_VISION_ERROR);

    st.alert = APP_UI_ALERT_INSPECTION_FAILED;
    inspection(false, 2, 1, "red mug");
    push(&m);
    EXPECT(sm_qa_kind(&m.st) == SM_QA_WRONG);
    inspection(false, 3, 1, "");
    push(&m);
    EXPECT(sm_qa_kind(&m.st) == SM_QA_EXTRA);
    inspection(false, 2, 1, "");
    push(&m);
    EXPECT(sm_qa_kind(&m.st) == SM_QA_UNSURE);

    /* overridden pass goes straight to sealing (no QA-pass screen) */
    st.stage = APP_UI_STAGE_FINAL_SCAN;
    st.alert = APP_UI_ALERT_NONE;
    st.overridden = true;
    push(&m);
    EXPECT(sm_screen(&m) == SCR_READY_SEAL);
    st.alert = APP_UI_ALERT_CANCELLED;
    push(&m);
    EXPECT(sm_screen(&m) == SCR_SEAL_ALERT);
    sm_touch(&m, SM_T_ST_FULL, 0);
    EXPECT(asked(&m, APP_UI_REQ_ABORT));
}

static void test_names(void)
{
    EXPECT(app_ui_alert_from_code("wrong_pin") == APP_UI_ALERT_WRONG_PIN);
    EXPECT(app_ui_alert_from_code("something_new") == APP_UI_ALERT_OTHER);
    EXPECT(app_ui_alert_from_code(NULL) == APP_UI_ALERT_NONE);
    EXPECT(app_ui_stage_from_name("final_scan") == APP_UI_STAGE_FINAL_SCAN);
    EXPECT(app_ui_stage_from_name("bogus") == APP_UI_STAGE_SCAN_LABEL);
}

int main(void)
{
    test_full_flow();
    test_alerts_and_failures();
    test_names();
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return EXIT_FAILURE;
    }
    printf("station_model: all tests passed\n");
    return EXIT_SUCCESS;
}
