// SPDX-License-Identifier: Apache-2.0
/* SIMULATOR ONLY: fake backend station mirroring backend/app/workflow.py. */

#include "sim_backend.h"

#include <stdio.h>
#include <string.h>

typedef struct {
    const char *sku, *name, *variant;
} product_t;

typedef struct {
    const char *sku;
    uint8_t qty;
} line_t;

typedef struct {
    const char *id;
    bool cancelled;
    uint8_t line_count;
    line_t lines[4];
} order_t;

/* backend/seed/demo.json */
static const product_t products[] = {
    {"MUG-BLU", "Ceramic mug", "Blue, 350 ml"},
    {"MUG-RED", "Ceramic mug", "Red, 350 ml"},
    {"NB-A5", "Notebook", "A5, dotted"},
    {"PEN-BLK", "Gel pen", "Black, 0.5 mm"},
};
static const order_t orders[] = {
    {"ORD-1001", false, 2, {{"MUG-BLU", 2}, {"NB-A5", 1}}},
    {"ORD-1002", false, 3, {{"MUG-RED", 1}, {"PEN-BLK", 3}, {"NB-A5", 2}}},
    {"ORD-1003", true, 1, {{"PEN-BLK", 1}}},
    {"ORD-1004", false, 1, {{"MUG-BLU", 1}}},
};
#define ORDER_COUNT (sizeof(orders) / sizeof(orders[0]))
static const size_t open_orders[] = {0, 1, 3};

static struct {
    uint32_t version;
    app_ui_stage_t stage;
    bool busy;
    int order;               /* index into orders, -1 = none */
    uint8_t item_index;
    uint8_t attempt;
    bool has_inspection;
    bool passed;
    uint8_t confidence_pct;
    uint8_t seen[4];
    char unexpected[64];
    bool overridden;
    app_ui_alert_t alert;
    char alert_message[128];
    bool has_last;
    char last_order[24];
    bool last_overridden;
    bool packed[ORDER_COUNT];
    size_t next_open;
} st;

static const product_t *product(const char *sku)
{
    for (size_t i = 0; i < sizeof(products) / sizeof(products[0]); ++i) {
        if (strcmp(products[i].sku, sku) == 0) {
            return &products[i];
        }
    }
    return &products[0];
}

static void say(const char *sentence)
{
    fprintf(stderr, "sim voice: \"%s\"\n", sentence);
}

static void changed(app_ui_alert_t alert, const char *message)
{
    st.alert = alert;
    snprintf(st.alert_message, sizeof(st.alert_message), "%s", message ? message : "");
    st.version++;
    if (alert != APP_UI_ALERT_NONE) {
        say(message);
    }
}

static void reset(void)
{
    st.stage = APP_UI_STAGE_SCAN_LABEL;
    st.order = -1;
    st.item_index = 0;
    st.attempt = 0;
    st.has_inspection = false;
    st.overridden = false;
}

static void say_item(void)
{
    char s[128];
    const order_t *o = &orders[st.order];
    if (st.item_index >= o->line_count) {
        say("All items packed. Tap inspect and take a photo of the open box.");
        return;
    }
    const product_t *p = product(o->lines[st.item_index].sku);
    snprintf(s, sizeof(s), "Item %u of %u: pack %u %s, %s.", st.item_index + 1u,
             (unsigned)o->line_count, (unsigned)o->lines[st.item_index].qty, p->name,
             p->variant);
    say(s);
}

void sim_backend_init(void)
{
    memset(&st, 0, sizeof(st));
    reset();
    st.version = 1;
}

void sim_backend_state(app_ui_station_t *out)
{
    memset(out, 0, sizeof(*out));
    out->version = st.version;
    out->stage = st.stage;
    out->busy = st.busy;
    snprintf(out->packer, sizeof(out->packer), "Demo Packer");
    if (st.order >= 0) {
        const order_t *o = &orders[st.order];
        out->has_order = true;
        snprintf(out->order_id, sizeof(out->order_id), "%s", o->id);
        out->line_count = o->line_count;
        for (uint8_t i = 0; i < o->line_count; ++i) {
            const product_t *p = product(o->lines[i].sku);
            snprintf(out->lines[i].sku, sizeof(out->lines[i].sku), "%s", p->sku);
            snprintf(out->lines[i].name, sizeof(out->lines[i].name), "%s", p->name);
            snprintf(out->lines[i].variant, sizeof(out->lines[i].variant), "%s", p->variant);
            out->lines[i].qty = o->lines[i].qty;
        }
        out->pack_index = st.item_index;
        if (st.has_inspection) {
            out->has_inspection = true;
            out->inspection_passed = st.passed;
            out->confidence_pct = st.confidence_pct;
            out->attempt = st.attempt;
            out->overridden = st.overridden;
            out->check_count = o->line_count;
            for (uint8_t i = 0; i < o->line_count; ++i) {
                snprintf(out->checks[i].sku, sizeof(out->checks[i].sku), "%s", o->lines[i].sku);
                out->checks[i].expected = o->lines[i].qty;
                out->checks[i].seen = st.seen[i];
            }
            snprintf(out->unexpected, sizeof(out->unexpected), "%s", st.unexpected);
        }
    }
    out->alert = st.alert;
    snprintf(out->alert_message, sizeof(out->alert_message), "%s", st.alert_message);
    out->has_last_result = st.has_last;
    snprintf(out->last_order_id, sizeof(out->last_order_id), "%s", st.last_order);
    out->last_overridden = st.last_overridden;
}

static const char *require(app_ui_stage_t a, app_ui_stage_t b)
{
    if (st.busy) {
        return "busy: still working on the previous request";
    }
    if (st.stage != a && st.stage != b) {
        return "wrong_stage: not allowed right now";
    }
    return NULL;
}

/* ---- stage 1 + 4 ---- */

static void identify(app_ui_sim_label_t choice)
{
    char msg[128];
    switch (choice) {
    case APP_UI_SIM_LABEL_UNREADABLE:
        changed(APP_UI_ALERT_UNREADABLE_LABEL, "Could not read the label. Try again.");
        return;
    case APP_UI_SIM_LABEL_UNKNOWN:
        changed(APP_UI_ALERT_UNKNOWN_ORDER, "Order ORD-9999 does not exist.");
        return;
    case APP_UI_SIM_LABEL_CANCELLED:
        changed(APP_UI_ALERT_CANCELLED, "Order ORD-1003 is cancelled. Do not ship.");
        return;
    case APP_UI_SIM_LABEL_DUPLICATE: {
        const char *id = st.last_order[0] ? st.last_order : "ORD-1001";
        snprintf(msg, sizeof(msg), "Order %s was already packed.", id);
        changed(APP_UI_ALERT_DUPLICATE, msg);
        return;
    }
    default:
        break;
    }
    /* Next open, unpacked order (wraps; demo reseeds itself). */
    size_t pick = open_orders[st.next_open % 3];
    for (size_t tries = 0; tries < 3 && st.packed[pick]; ++tries) {
        pick = open_orders[++st.next_open % 3];
    }
    if (st.packed[pick]) {
        memset(st.packed, 0, sizeof(st.packed));
    }
    st.next_open++;
    st.order = (int)pick;
    st.stage = APP_UI_STAGE_PACKING;
    st.item_index = 0;
    st.has_last = false;
    changed(APP_UI_ALERT_NONE, NULL);
    snprintf(msg, sizeof(msg), "Order %s.", orders[pick].id);
    say(msg);
    say_item();
}

static void final_check(app_ui_sim_seal_t choice)
{
    char msg[128];
    const order_t *o = &orders[st.order];
    if (choice == APP_UI_SIM_SEAL_MISMATCH) {
        const char *other = st.order == 3 ? "ORD-1001" : "ORD-1004";
        snprintf(msg, sizeof(msg), "Label says %s, but this box is %s.", other, o->id);
        changed(APP_UI_ALERT_MISMATCH, msg);
        return;
    }
    if (choice == APP_UI_SIM_SEAL_CANCELLED) {
        snprintf(msg, sizeof(msg), "Order %s is cancelled. Do not ship.", o->id);
        changed(APP_UI_ALERT_CANCELLED, msg);
        return;
    }
    /* Stage 5: record and report. */
    st.packed[st.order] = true;
    st.has_last = true;
    snprintf(st.last_order, sizeof(st.last_order), "%s", o->id);
    st.last_overridden = st.overridden;
    fprintf(stderr, "sim backend: recorded %s (attempts=%u, overridden=%d)\n", o->id,
            (unsigned)st.attempt, (int)st.overridden);
    reset();
    changed(APP_UI_ALERT_NONE, NULL);
    say("Parcel verified and recorded. Scan the next label.");
}

const char *sim_backend_label(app_ui_sim_label_t stage1, app_ui_sim_seal_t stage4)
{
    const char *err = require(APP_UI_STAGE_SCAN_LABEL, APP_UI_STAGE_FINAL_SCAN);
    if (err) {
        return err;
    }
    if (st.stage == APP_UI_STAGE_SCAN_LABEL) {
        identify(stage1);
    } else {
        final_check(stage4);
    }
    return NULL;
}

/* ---- stage 2 ---- */

const char *sim_backend_next(void)
{
    const char *err = require(APP_UI_STAGE_PACKING, APP_UI_STAGE_PACKING);
    if (err) {
        return err;
    }
    if (st.item_index < orders[st.order].line_count) {
        st.item_index++;
        changed(APP_UI_ALERT_NONE, NULL);
    }
    say_item();
    return NULL;
}

const char *sim_backend_repeat(void)
{
    const char *err = require(APP_UI_STAGE_PACKING, APP_UI_STAGE_PACKING);
    if (!err) {
        say_item();
    }
    return err;
}

/* ---- stage 3 ---- */

const char *sim_backend_inspect_start(void)
{
    const char *err = require(APP_UI_STAGE_PACKING, APP_UI_STAGE_INSPECTION);
    if (err) {
        return err;
    }
    st.attempt++;
    st.stage = APP_UI_STAGE_INSPECTION;
    st.busy = true;
    changed(APP_UI_ALERT_NONE, NULL);
    return NULL;
}

void sim_backend_inspect_done(app_ui_sim_qa_t result, bool vision_error)
{
    const order_t *o = &orders[st.order];
    st.busy = false;
    if (vision_error) {
        changed(APP_UI_ALERT_VISION_ERROR, "Inspection service failed. Try again.");
        return;
    }
    st.has_inspection = true;
    st.overridden = false;
    st.unexpected[0] = '\0';
    st.confidence_pct = 95;
    for (uint8_t i = 0; i < o->line_count; ++i) {
        st.seen[i] = o->lines[i].qty;
    }
    char sentence[128] = "";
    const product_t *last = product(o->lines[o->line_count - 1].sku);
    const product_t *first = product(o->lines[0].sku);
    switch (result) {
    case APP_UI_SIM_QA_MISSING:
        st.seen[o->line_count - 1]--;
        snprintf(sentence, sizeof(sentence), "Inspection failed: missing 1 %s. Fix the box and inspect again.", last->name);
        break;
    case APP_UI_SIM_QA_WRONG:
        snprintf(st.unexpected, sizeof(st.unexpected), "red ceramic mug");
        snprintf(sentence, sizeof(sentence), "Inspection failed: unexpected red ceramic mug. Fix the box and inspect again.");
        break;
    case APP_UI_SIM_QA_EXTRA:
        st.seen[0]++;
        snprintf(sentence, sizeof(sentence), "Inspection failed: 1 extra %s. Fix the box and inspect again.", first->name);
        break;
    case APP_UI_SIM_QA_UNSURE:
        st.confidence_pct = 42;
        snprintf(sentence, sizeof(sentence), "Inspection failed: the photo was not clear enough, please retake it.");
        break;
    default:
        break;
    }
    st.passed = sentence[0] == '\0';
    if (st.passed) {
        st.stage = APP_UI_STAGE_FINAL_SCAN;
        changed(APP_UI_ALERT_NONE, NULL);
        say("Inspection passed. Seal the box and scan the label.");
    } else {
        changed(APP_UI_ALERT_INSPECTION_FAILED, sentence);
    }
}

const char *sim_backend_override(const char *pin)
{
    const char *err = require(APP_UI_STAGE_INSPECTION, APP_UI_STAGE_INSPECTION);
    if (err) {
        return err;
    }
    if (!st.has_inspection || st.passed) {
        return "nothing_to_override: no failed inspection";
    }
    if (strcmp(pin, SIM_SUPERVISOR_PIN) != 0) {
        changed(APP_UI_ALERT_WRONG_PIN, "Wrong supervisor PIN.");
        return NULL;
    }
    st.overridden = true;
    st.stage = APP_UI_STAGE_FINAL_SCAN;
    changed(APP_UI_ALERT_NONE, NULL);
    say("Supervisor override. Seal the box and scan the label.");
    return NULL;
}

const char *sim_backend_abort(void)
{
    if (st.busy) {
        return "busy: still working on the previous request";
    }
    if (st.order >= 0) {
        fprintf(stderr, "sim backend: %s aborted at station\n", orders[st.order].id);
    }
    reset();
    changed(APP_UI_ALERT_NONE, NULL);
    return NULL;
}
