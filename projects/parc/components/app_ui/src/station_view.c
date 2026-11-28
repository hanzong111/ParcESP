// SPDX-License-Identifier: Apache-2.0
/* Maps the screen model onto the "parc" scene (ui/main.json, see build_scene.py).
 * Render task only; only generated gsp_parc_* setters are used. */

#include "station_view.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "bundle_gsp.h"

/* Brand palette (0xRRGGBB), mirrors ui/build_scene.py. */
#define C_CARD2 0x24313Du
#define C_LINE 0x2E3C49u
#define C_MINT 0x65D4B3u
#define C_MINT_DIM 0x2F6B5Bu
#define C_GREEN 0x4CDB89u
#define C_RED 0xFF7188u
#define C_AMBER 0xFFC15Eu

#define SHOWN_ROWS 4

#define CHECK(expr)                                  \
    do {                                             \
        const esp_gsp_err_t e_ = (expr);             \
        if (e_ != ESP_GSP_OK && err == ESP_GSP_OK) { \
            err = e_;                                \
        }                                            \
    } while (0)

typedef esp_gsp_err_t (*set_text_fn)(esp_gsp_handle_t, const char *);
typedef esp_gsp_err_t (*set_visible_fn)(esp_gsp_handle_t, bool);
typedef esp_gsp_err_t (*set_color_fn)(esp_gsp_handle_t, uint32_t);

/* ------------------------------------------------------------------ */
/* generated-setter tables                                            */
/* ------------------------------------------------------------------ */

enum { PAGE_STATUS, PAGE_ORDER, PAGE_PACK, PAGE_QA, PAGE_PIN, PAGE_DONE, PAGE_COUNT };
static const set_visible_fn page_visible[PAGE_COUNT] = {
    gsp_parc_pg_status_set_visible, gsp_parc_pg_order_set_visible,
    gsp_parc_pg_pack_set_visible, gsp_parc_pg_qa_set_visible, gsp_parc_pg_pin_set_visible,
    gsp_parc_pg_done_set_visible,
};

static const set_color_fn seg_color[5] = {
    gsp_parc_seg_0_set_color_rgb888, gsp_parc_seg_1_set_color_rgb888,
    gsp_parc_seg_2_set_color_rgb888, gsp_parc_seg_3_set_color_rgb888,
    gsp_parc_seg_4_set_color_rgb888,
};

static const struct {
    set_visible_fn visible;
    set_color_fn tile;
    set_text_fn ini, name, var, qty;
} order_row[SHOWN_ROWS] = {
    {gsp_parc_or_r0_set_visible, gsp_parc_or_r0_tile_set_color_rgb888, gsp_parc_or_r0_ini_set_text,
     gsp_parc_or_r0_name_set_text, gsp_parc_or_r0_var_set_text, gsp_parc_or_r0_qty_set_text},
    {gsp_parc_or_r1_set_visible, gsp_parc_or_r1_tile_set_color_rgb888, gsp_parc_or_r1_ini_set_text,
     gsp_parc_or_r1_name_set_text, gsp_parc_or_r1_var_set_text, gsp_parc_or_r1_qty_set_text},
    {gsp_parc_or_r2_set_visible, gsp_parc_or_r2_tile_set_color_rgb888, gsp_parc_or_r2_ini_set_text,
     gsp_parc_or_r2_name_set_text, gsp_parc_or_r2_var_set_text, gsp_parc_or_r2_qty_set_text},
    {gsp_parc_or_r3_set_visible, gsp_parc_or_r3_tile_set_color_rgb888, gsp_parc_or_r3_ini_set_text,
     gsp_parc_or_r3_name_set_text, gsp_parc_or_r3_var_set_text, gsp_parc_or_r3_qty_set_text},
};

static const struct {
    set_visible_fn visible;
    set_text_fn name, exp, det, mk;
    set_color_fn mark;
} qa_row[SHOWN_ROWS] = {
    {gsp_parc_qa_r0_set_visible, gsp_parc_qa_r0_name_set_text, gsp_parc_qa_r0_exp_set_text,
     gsp_parc_qa_r0_det_set_text, gsp_parc_qa_r0_mk_set_text, gsp_parc_qa_r0_mark_set_color_rgb888},
    {gsp_parc_qa_r1_set_visible, gsp_parc_qa_r1_name_set_text, gsp_parc_qa_r1_exp_set_text,
     gsp_parc_qa_r1_det_set_text, gsp_parc_qa_r1_mk_set_text, gsp_parc_qa_r1_mark_set_color_rgb888},
    {gsp_parc_qa_r2_set_visible, gsp_parc_qa_r2_name_set_text, gsp_parc_qa_r2_exp_set_text,
     gsp_parc_qa_r2_det_set_text, gsp_parc_qa_r2_mk_set_text, gsp_parc_qa_r2_mark_set_color_rgb888},
    {gsp_parc_qa_r3_set_visible, gsp_parc_qa_r3_name_set_text, gsp_parc_qa_r3_exp_set_text,
     gsp_parc_qa_r3_det_set_text, gsp_parc_qa_r3_mk_set_text, gsp_parc_qa_r3_mark_set_color_rgb888},
};

static const struct {
    set_visible_fn visible;
    set_text_fn name, qty;
} done_row[SHOWN_ROWS] = {
    {gsp_parc_dn_r0_set_visible, gsp_parc_dn_r0_name_set_text, gsp_parc_dn_r0_qty_set_text},
    {gsp_parc_dn_r1_set_visible, gsp_parc_dn_r1_name_set_text, gsp_parc_dn_r1_qty_set_text},
    {gsp_parc_dn_r2_set_visible, gsp_parc_dn_r2_name_set_text, gsp_parc_dn_r2_qty_set_text},
    {gsp_parc_dn_r3_set_visible, gsp_parc_dn_r3_name_set_text, gsp_parc_dn_r3_qty_set_text},
};

/* ------------------------------------------------------------------ */
/* helpers                                                            */
/* ------------------------------------------------------------------ */

/* "Ceramic mug" -> "CM"; "Gel pen" -> "GP". */
static void initials(const char *name, char out[4])
{
    size_t n = 0;
    bool word_start = true;
    for (const char *p = name; *p && n < 2; ++p) {
        if (isspace((unsigned char)*p)) {
            word_start = true;
        } else if (word_start && isalnum((unsigned char)*p)) {
            out[n++] = (char)toupper((unsigned char)*p);
            word_start = false;
        } else {
            word_start = false;
        }
    }
    out[n] = '\0';
}

/* Stable pastel per SKU until product photos are drawn on the device. */
static uint32_t tile_color(const char *sku)
{
    static const uint32_t palette[] = {
        0x5EC8C0, 0xB89CFF, 0x7CC4FF, 0xFFD07A, 0x9BE38A, 0xFF8FA3, 0xFFB27A, 0x8FB3FF,
    };
    uint32_t h = 2166136261u;
    for (const char *p = sku; *p; ++p) {
        h = (h ^ (uint8_t)*p) * 16777619u;
    }
    return palette[h % (sizeof(palette) / sizeof(palette[0]))];
}

static unsigned shown_lines(const app_ui_station_t *st)
{
    return st->line_count < APP_UI_MAX_LINES ? st->line_count : APP_UI_MAX_LINES;
}

static unsigned total_units(const app_ui_station_t *st)
{
    unsigned n = 0;
    for (unsigned i = 0; i < shown_lines(st); ++i) {
        n += st->lines[i].qty;
    }
    return n;
}

static void format_duration(uint32_t ms, char *out, size_t size)
{
    const unsigned s = (unsigned)(ms / 1000u);
    if (s >= 60) {
        snprintf(out, size, "%um %02us", s / 60, s % 60);
    } else {
        snprintf(out, size, "%us", s);
    }
}

/* Two detail lines: a short message keeps the hint on line 2; a long one is wrapped
 * at a space over both lines (runtime labels are single-line, ~42 chars at 17 px). */
static void two_lines(const char *message, const char *hint, char *out, size_t size)
{
    enum { LINE = 42 };
    const size_t len = strlen(message);
    if (len <= LINE) {
        snprintf(out, size, "%s\n%s", message, hint);
        return;
    }
    size_t cut = LINE;
    while (cut > LINE / 2 && message[cut] != ' ') {
        --cut;
    }
    if (message[cut] != ' ') {
        cut = LINE;
    }
    const char *rest = message + cut + (message[cut] == ' ' ? 1 : 0);
    snprintf(out, size, "%.*s\n%s", (int)cut, message, rest);
}

static const char *display_name(const app_ui_station_t *st, const char *sku)
{
    const app_ui_line_t *line = sm_line_for_sku(st, sku);
    return line ? line->name : sku;
}

/* ------------------------------------------------------------------ */
/* status page                                                        */
/* ------------------------------------------------------------------ */

typedef struct {
    uint32_t color;
    const char *glyph;
    bool spin;
    const char *title;
    const char *detail;  /* '\n' splits into the two detail lines */
    const char *card1;   /* NULL hides the card */
    const char *card2;
    const char *full;    /* single button; NULL = none */
    const char *left;    /* button pair; both or neither */
    const char *right;
} status_view_t;

static esp_gsp_err_t render_status(esp_gsp_handle_t ui, const status_view_t *s)
{
    esp_gsp_err_t err = ESP_GSP_OK;
    CHECK(gsp_parc_st_spin_set_visible(ui, s->spin));
    CHECK(gsp_parc_st_icon_set_visible(ui, !s->spin));
    if (!s->spin) {
        CHECK(gsp_parc_st_circle_set_color_rgb888(ui, s->color));
        CHECK(gsp_parc_st_glyph_set_text(ui, s->glyph ? s->glyph : ""));
    }
    CHECK(gsp_parc_st_title_set_text(ui, s->title));
    /* Runtime labels are single-line: split the detail at the first '\n'. */
    char line1[128] = "";
    const char *line2 = "";
    if (s->detail) {
        const char *nl = strchr(s->detail, '\n');
        const size_t n = nl ? (size_t)(nl - s->detail) : strlen(s->detail);
        snprintf(line1, sizeof(line1), "%.*s", (int)n, s->detail);
        line2 = nl ? nl + 1 : "";
    }
    CHECK(gsp_parc_st_detail_set_text(ui, line1));
    CHECK(gsp_parc_st_detail2_set_text(ui, line2));
    CHECK(gsp_parc_st_card_set_visible(ui, s->card1 != NULL));
    if (s->card1) {
        CHECK(gsp_parc_st_card_l1_set_text(ui, s->card1));
        CHECK(gsp_parc_st_card_l2_set_text(ui, s->card2 ? s->card2 : ""));
    }
    CHECK(gsp_parc_st_full_w_set_visible(ui, s->full != NULL));
    if (s->full) {
        CHECK(gsp_parc_st_full_set_text(ui, s->full));
    }
    const bool pair = s->left && s->right;
    CHECK(gsp_parc_st_pair_w_set_visible(ui, pair));
    if (pair) {
        CHECK(gsp_parc_st_left_set_text(ui, s->left));
        CHECK(gsp_parc_st_right_set_text(ui, s->right));
    }
    return err;
}

static void alert_look(app_ui_alert_t a, status_view_t *s, const char **hint)
{
    switch (a) {
    case APP_UI_ALERT_UNREADABLE_LABEL:
        *s = (status_view_t) {.color = C_RED, .glyph = "✕", .title = "Label unreadable"};
        *hint = "Hold the label flat, in good light.";
        break;
    case APP_UI_ALERT_UNKNOWN_ORDER:
        *s = (status_view_t) {.color = C_RED, .glyph = "✕", .title = "Unknown order"};
        *hint = "Check the label, then try again.";
        break;
    case APP_UI_ALERT_CANCELLED:
        *s = (status_view_t) {.color = C_AMBER, .glyph = "!", .title = "Order cancelled"};
        *hint = "Do not ship. Set the parcel aside.";
        break;
    case APP_UI_ALERT_DUPLICATE:
        *s = (status_view_t) {.color = C_AMBER, .glyph = "!", .title = "Duplicate order"};
        *hint = "Already packed. Set the parcel aside.";
        break;
    case APP_UI_ALERT_MISMATCH:
        *s = (status_view_t) {.color = C_RED, .glyph = "✕", .title = "Label mismatch"};
        *hint = "Put this order's label on the box.";
        break;
    default:
        *s = (status_view_t) {.color = C_RED, .glyph = "✕", .title = "Check the parcel"};
        *hint = "";
        break;
    }
}

static esp_gsp_err_t render_status_screen(esp_gsp_handle_t ui, const sm_t *m, sm_screen_t scr)
{
    const app_ui_station_t *st = &m->st;
    status_view_t s = {.color = C_MINT};
    char detail[192];
    char card1[64];
    char card2[96];
    const char *hint = "";
    snprintf(card1, sizeof(card1), "%s", st->order_id);
    snprintf(card2, sizeof(card2), "%u items · %u units · %s", (unsigned)st->line_count,
             total_units(st), st->packer);

    switch (scr) {
    case SCR_CONNECTING:
        s = (status_view_t) {.spin = true, .title = "Connecting",
                             .detail = "Waiting for the packing server…"};
        break;
    case SCR_WORKING: {
        const char *title = "Working…";
        const char *d = "";
        switch (m->pending_req) {
        case APP_UI_REQ_CAPTURE_LABEL:
            if (st->stage == APP_UI_STAGE_FINAL_SCAN) {
                title = "Checking label…";
                d = "Matching the label to this order\nand recording the parcel.";
            } else {
                title = "Reading label…";
                d = "Photographing the shipping label\nand retrieving the order.";
            }
            break;
        case APP_UI_REQ_INSPECT:
            title = "AI is analysing…";
            d = "Photographing the open box and\nchecking products and quantities.";
            break;
        case APP_UI_REQ_OVERRIDE:
            title = "Checking PIN…";
            break;
        case APP_UI_REQ_ABORT:
            title = "Cancelling parcel…";
            break;
        default:
            break;
        }
        s = (status_view_t) {.spin = true, .title = title, .detail = d};
        if (st->has_order && m->pending_req != APP_UI_REQ_CAPTURE_LABEL) {
            s.card1 = card1;
            s.card2 = card2;
        }
        break;
    }
    case SCR_IDLE:
        snprintf(card2, sizeof(card2), "Packer · %s", st->packer);
        s = (status_view_t) {.color = C_MINT, .glyph = "▤", .title = "Scan shipping label",
                             .detail = "Place the parcel label under the camera\nto identify the order.",
                             .card1 = "Station ready", .card2 = card2, .full = "Capture label"};
        break;
    case SCR_LABEL_ALERT:
        alert_look(st->alert, &s, &hint);
        two_lines(st->alert_message, hint, detail, sizeof(detail));
        s.detail = detail;
        s.left = "Dismiss";
        s.right = "Scan again";
        break;
    case SCR_PACKED:
        s = (status_view_t) {.color = C_MINT, .glyph = "✓", .title = "All items packed",
                             .detail = "Open the box under the camera,\nthen run the AI inspection.",
                             .card1 = card1, .card2 = card2, .left = "Abort",
                             .right = "Inspect box"};
        break;
    case SCR_ANALYSING:
        s = (status_view_t) {.spin = true, .title = "AI is analysing…",
                             .detail = "Checking products and quantities\nagainst the order.",
                             .card1 = card1, .card2 = card2};
        break;
    case SCR_VISION_ERROR:
        two_lines(st->alert_message[0] ? st->alert_message : "Inspection service failed.",
                  "The box was not checked.", detail, sizeof(detail));
        s = (status_view_t) {.color = C_RED, .glyph = "✕", .title = "Inspection didn't run",
                             .detail = detail, .card1 = card1, .card2 = card2,
                             .left = "Abort", .right = "Try again"};
        break;
    case SCR_READY_SEAL:
        if (st->overridden) {
            snprintf(card2, sizeof(card2), "QA failed · passed by supervisor");
        } else {
            snprintf(card2, sizeof(card2), "QA passed · %u%% · attempt %u",
                     (unsigned)st->confidence_pct, (unsigned)st->attempt);
        }
        s = (status_view_t) {.color = C_GREEN, .glyph = "✓", .title = "Ready to seal",
                             .detail = "Close and tape the box, then\nphotograph the shipping label.",
                             .card1 = card1, .card2 = card2, .full = "Capture label"};
        break;
    case SCR_SEAL_ALERT:
        alert_look(st->alert, &s, &hint);
        two_lines(st->alert_message, hint, detail, sizeof(detail));
        s.detail = detail;
        s.card1 = card1;
        s.card2 = card2;
        if (st->alert == APP_UI_ALERT_MISMATCH || st->alert == APP_UI_ALERT_UNREADABLE_LABEL) {
            s.left = "Abort";
            s.right = "Rescan label";
        } else {
            s.full = "Set aside · abort parcel";
        }
        break;
    default:
        s = (status_view_t) {.color = C_MINT, .glyph = "…", .title = ""};
        break;
    }
    return render_status(ui, &s);
}

/* ------------------------------------------------------------------ */
/* order, pack, QA, PIN and done pages                                */
/* ------------------------------------------------------------------ */

static esp_gsp_err_t render_order(esp_gsp_handle_t ui, const sm_t *m)
{
    esp_gsp_err_t err = ESP_GSP_OK;
    const app_ui_station_t *st = &m->st;
    char buf[96];
    char ini[4];
    CHECK(gsp_parc_or_id_set_text(ui, st->order_id));
    CHECK(gsp_parc_or_plat_set_color_rgb888(ui, C_MINT));
    snprintf(buf, sizeof(buf), "%u items", (unsigned)st->line_count);
    CHECK(gsp_parc_or_plat_txt_set_text(ui, buf));
    if (st->line_count > SHOWN_ROWS) {
        snprintf(buf, sizeof(buf), "%u units · packer %s · +%u more below", total_units(st),
                 st->packer, (unsigned)(st->line_count - SHOWN_ROWS));
    } else {
        snprintf(buf, sizeof(buf), "%u units · packer %s", total_units(st), st->packer);
    }
    CHECK(gsp_parc_or_meta_set_text(ui, buf));
    for (unsigned i = 0; i < SHOWN_ROWS; ++i) {
        const bool used = i < shown_lines(st);
        CHECK(order_row[i].visible(ui, used));
        if (!used) {
            continue;
        }
        const app_ui_line_t *l = &st->lines[i];
        initials(l->name, ini);
        CHECK(order_row[i].tile(ui, tile_color(l->sku)));
        CHECK(order_row[i].ini(ui, ini));
        CHECK(order_row[i].name(ui, l->name));
        CHECK(order_row[i].var(ui, l->variant[0] ? l->variant : l->sku));
        snprintf(buf, sizeof(buf), "×%u", (unsigned)l->qty);
        CHECK(order_row[i].qty(ui, buf));
    }
    return err;
}

static esp_gsp_err_t render_pack(esp_gsp_handle_t ui, const sm_t *m)
{
    esp_gsp_err_t err = ESP_GSP_OK;
    const app_ui_station_t *st = &m->st;
    const unsigned idx = st->pack_index < shown_lines(st) ? st->pack_index : 0;
    const app_ui_line_t *l = &st->lines[idx];
    char buf[96];
    char ini[4];
    snprintf(buf, sizeof(buf), "ITEM %u OF %u", idx + 1, (unsigned)st->line_count);
    CHECK(gsp_parc_pk_pos_set_text(ui, buf));
    CHECK(gsp_parc_pk_order_set_text(ui, st->order_id));
    initials(l->name, ini);
    CHECK(gsp_parc_pk_tile_set_color_rgb888(ui, tile_color(l->sku)));
    CHECK(gsp_parc_pk_ini_set_text(ui, ini));
    CHECK(gsp_parc_pk_name_set_text(ui, l->name));
    CHECK(gsp_parc_pk_var_set_text(ui, l->variant));
    snprintf(buf, sizeof(buf), "SKU %s", l->sku);
    CHECK(gsp_parc_pk_sku_set_text(ui, buf));
    snprintf(buf, sizeof(buf), "Pack %u into the box", (unsigned)l->qty);
    CHECK(gsp_parc_pk_pick_set_text(ui, buf));
    snprintf(buf, sizeof(buf), "× %u", (unsigned)l->qty);
    CHECK(gsp_parc_pk_count_set_text(ui, buf));
    CHECK(gsp_parc_pk_units_set_text(ui, l->qty == 1 ? "unit to pack" : "units to pack"));
    CHECK(gsp_parc_pk_prog_set_value(
        ui, st->line_count ? (int32_t)(idx * 100u / st->line_count) : 0));
    CHECK(gsp_parc_pk_hint_set_text(ui, "Say \"next\" or tap Next when it's in the box."));
    CHECK(gsp_parc_pk_next_set_text(ui, idx + 1 >= st->line_count ? "Finish packing →"
                                                                   : "Next item →"));
    return err;
}

static esp_gsp_err_t render_qa(esp_gsp_handle_t ui, const sm_t *m)
{
    esp_gsp_err_t err = ESP_GSP_OK;
    const app_ui_station_t *st = &m->st;
    const sm_qa_kind_t kind = sm_qa_kind(st);
    char buf[128];
    uint32_t color = C_RED;
    const char *glyph = "✕";
    const char *title = "";
    buf[0] = '\0';

    switch (kind) {
    case SM_QA_PASS:
        color = C_GREEN;
        glyph = "✓";
        title = "QA passed";
        snprintf(buf, sizeof(buf), "All products and quantities match.");
        break;
    case SM_QA_MISSING:
        title = "QA failed · missing item";
        for (uint8_t i = 0; i < st->check_count; ++i) {
            if (st->checks[i].seen < st->checks[i].expected) {
                snprintf(buf, sizeof(buf), "Add %u × %s, then re-inspect.",
                         (unsigned)(st->checks[i].expected - st->checks[i].seen),
                         display_name(st, st->checks[i].sku));
                break;
            }
        }
        break;
    case SM_QA_WRONG:
        title = "QA failed · wrong product";
        snprintf(buf, sizeof(buf), "Remove %s: not on this order.", st->unexpected);
        break;
    case SM_QA_EXTRA:
        title = "QA failed · extra quantity";
        for (uint8_t i = 0; i < st->check_count; ++i) {
            if (st->checks[i].seen > st->checks[i].expected) {
                snprintf(buf, sizeof(buf), "Remove %u × %s, then re-inspect.",
                         (unsigned)(st->checks[i].seen - st->checks[i].expected),
                         display_name(st, st->checks[i].sku));
                break;
            }
        }
        break;
    case SM_QA_UNSURE:
        color = C_AMBER;
        glyph = "?";
        title = "Not sure · manual review";
        snprintf(buf, sizeof(buf), "Photo unclear. Retake, or ask a supervisor.");
        break;
    }
    CHECK(gsp_parc_qa_banner_set_color_rgb888(ui, color));
    CHECK(gsp_parc_qa_glyph_set_text(ui, glyph));
    CHECK(gsp_parc_qa_title_set_text(ui, title));
    CHECK(gsp_parc_qa_fix_set_text(ui, buf));
    snprintf(buf, sizeof(buf), "Vision confidence %u%% · attempt %u",
             (unsigned)st->confidence_pct, (unsigned)st->attempt);
    CHECK(gsp_parc_qa_sub_set_text(ui, buf));
    CHECK(gsp_parc_qa_left_w_set_visible(ui, kind != SM_QA_PASS));
    if (kind == SM_QA_PASS) {
        CHECK(gsp_parc_qa_right_set_text(ui, "Continue to seal →"));
    } else {
        CHECK(gsp_parc_qa_left_set_text(ui, "Supervisor PIN"));
        CHECK(gsp_parc_qa_right_set_text(ui, "Fixed · re-inspect"));
    }

    for (unsigned i = 0; i < SHOWN_ROWS; ++i) {
        const bool used = i < st->check_count;
        CHECK(qa_row[i].visible(ui, used));
        if (!used) {
            continue;
        }
        const app_ui_check_t *c = &st->checks[i];
        CHECK(qa_row[i].name(ui, display_name(st, c->sku)));
        snprintf(buf, sizeof(buf), "%u", (unsigned)c->expected);
        CHECK(qa_row[i].exp(ui, buf));
        snprintf(buf, sizeof(buf), "%u", (unsigned)c->seen);
        CHECK(qa_row[i].det(ui, buf));
        const bool unsure = kind == SM_QA_UNSURE;
        CHECK(qa_row[i].mark(ui, unsure ? C_AMBER : c->seen == c->expected ? C_GREEN
                                 : c->seen < c->expected ? C_RED : C_AMBER));
        CHECK(qa_row[i].mk(ui, unsure ? "?" : c->seen == c->expected ? "✓"
                               : c->seen < c->expected ? "–" : "+"));
    }
    return err;
}

static esp_gsp_err_t render_pin(esp_gsp_handle_t ui, const sm_t *m)
{
    esp_gsp_err_t err = ESP_GSP_OK;
    char dots[64] = "";
    const size_t typed = strlen(m->pin);
    const size_t slots = typed > 4 ? typed : 4;
    size_t used = 0;
    for (size_t i = 0; i < slots && used + 8 < sizeof(dots); ++i) {
        used += (size_t)snprintf(dots + used, sizeof(dots) - used, "%s%s", i ? " " : "",
                                 i < typed ? "●" : "○");
    }
    CHECK(gsp_parc_pin_dots_set_text(ui, dots));
    CHECK(gsp_parc_pin_err_set_text(
        ui, m->st.alert == APP_UI_ALERT_WRONG_PIN ? "Wrong PIN. Try again." : ""));
    return err;
}

static esp_gsp_err_t render_done(esp_gsp_handle_t ui, const sm_t *m)
{
    esp_gsp_err_t err = ESP_GSP_OK;
    const app_ui_station_t *st = &m->st;
    const sm_summary_t *s = &m->summary;
    const bool have = strcmp(s->order_id, st->last_order_id) == 0;
    char buf[128];
    char dur[24];
    unsigned units = 0;
    for (unsigned i = 0; have && i < s->line_count && i < APP_UI_MAX_LINES; ++i) {
        units += s->lines[i].qty;
    }
    CHECK(gsp_parc_dn_banner_set_color_rgb888(ui, st->last_overridden ? C_AMBER : C_GREEN));
    CHECK(gsp_parc_dn_title_set_text(ui, st->last_overridden ? "Recorded · override"
                                                              : "Order complete"));
    if (st->last_overridden) {
        snprintf(buf, sizeof(buf), "%s · passed by supervisor", st->last_order_id);
    } else {
        /* Short enough to fit beside the mini Buzz; "Order complete" says it's recorded. */
        snprintf(buf, sizeof(buf), "%s · %u units verified", st->last_order_id, units);
    }
    CHECK(gsp_parc_dn_sub_set_text(ui, buf));
    for (unsigned i = 0; i < SHOWN_ROWS; ++i) {
        const bool used = have && i < s->line_count && i < APP_UI_MAX_LINES;
        CHECK(done_row[i].visible(ui, used));
        if (!used) {
            continue;
        }
        const app_ui_line_t *l = &s->lines[i];
        unsigned seen = l->qty;
        for (uint8_t c = 0; c < s->check_count; ++c) {
            if (strcmp(s->checks[c].sku, l->sku) == 0) {
                seen = s->checks[c].seen;
            }
        }
        CHECK(done_row[i].name(ui, l->name));
        snprintf(buf, sizeof(buf), "%u/%u %s", seen, (unsigned)l->qty,
                 seen == l->qty ? "✓" : "!");
        CHECK(done_row[i].qty(ui, buf));
    }
    format_duration(s->elapsed_ms, dur, sizeof(dur));
    const char *qa = st->last_overridden ? "supervisor override"
                     : s->attempts <= 1  ? "QA first try"
                                         : "QA passed on retry";
    snprintf(buf, sizeof(buf), "Packed in %s · %s · label matched", dur, qa);
    CHECK(gsp_parc_dn_stats_set_text(ui, have ? buf : "Label matched · parcel recorded"));
    return err;
}

/* ------------------------------------------------------------------ */
/* public                                                             */
/* ------------------------------------------------------------------ */

static int page_for(sm_screen_t s)
{
    switch (s) {
    case SCR_ORDER:
        return PAGE_ORDER;
    case SCR_PACK:
        return PAGE_PACK;
    case SCR_QA:
        return PAGE_QA;
    case SCR_PIN:
        return PAGE_PIN;
    case SCR_DONE:
        return PAGE_DONE;
    default:
        return PAGE_STATUS;
    }
}

esp_gsp_err_t sv_render(esp_gsp_handle_t ui, const sm_t *m)
{
    static const char *const titles[5] = {
        "Identify order", "AI-guided packing", "AI vision inspection", "Final parcel check",
        "Record & report",
    };
    esp_gsp_err_t err = ESP_GSP_OK;
    const sm_screen_t scr = sm_screen(m);
    const int stage = sm_stage_index(m);
    char buf[64];
    snprintf(buf, sizeof(buf), "Step %d of 5 · %s", stage + 1, titles[stage]);
    CHECK(gsp_parc_hdr_step_set_text(ui, buf));
    for (int i = 0; i < 5; ++i) {
        CHECK(seg_color[i](ui, i < stage ? C_MINT_DIM : i == stage ? C_MINT : C_LINE));
    }

    const int page = page_for(scr);
    /* Fill the page before showing it so it never flashes stale content. */
    switch (page) {
    case PAGE_ORDER:
        CHECK(render_order(ui, m));
        break;
    case PAGE_PACK:
        CHECK(render_pack(ui, m));
        break;
    case PAGE_QA:
        CHECK(render_qa(ui, m));
        break;
    case PAGE_PIN:
        CHECK(render_pin(ui, m));
        break;
    case PAGE_DONE:
        CHECK(render_done(ui, m));
        break;
    default:
        CHECK(render_status_screen(ui, m, scr));
        break;
    }
    for (int i = 0; i < PAGE_COUNT; ++i) {
        CHECK(page_visible[i](ui, i == page));
    }
    return err;
}

void sv_buzz_pick(const sm_t *m, buzz_instance_t *instance, buzz_mood_t *mood)
{
    const app_ui_alert_t alert = m->st.alert;
    const bool warning = alert == APP_UI_ALERT_CANCELLED || alert == APP_UI_ALERT_DUPLICATE ||
                         alert == APP_UI_ALERT_OTHER;
    *instance = BUZZ_BIG;
    switch (sm_screen(m)) {
    case SCR_CONNECTING:
        *mood = BUZZ_SLEEPY;
        break;
    case SCR_WORKING:
        *mood = m->pending_req == APP_UI_REQ_CAPTURE_LABEL ? BUZZ_SCANNING : BUZZ_THINKING;
        break;
    case SCR_IDLE:
        *mood = BUZZ_IDLE;
        break;
    case SCR_ANALYSING:
        *mood = BUZZ_THINKING;
        break;
    case SCR_PACKED:
    case SCR_READY_SEAL:
        *mood = BUZZ_HAPPY;
        break;
    case SCR_LABEL_ALERT:
    case SCR_SEAL_ALERT:
        *mood = warning ? BUZZ_WORRIED : BUZZ_ERROR;
        break;
    case SCR_VISION_ERROR:
        *mood = BUZZ_ERROR;
        break;
    case SCR_DONE:
        *instance = BUZZ_MINI;
        *mood = m->st.last_overridden ? BUZZ_HAPPY : BUZZ_CELEBRATE;
        break;
    default:
        *mood = BUZZ_OFF; /* order, packing, QA and PIN pages keep their full width */
        break;
    }
}

esp_gsp_err_t sv_render_voice(esp_gsp_handle_t ui, app_ui_status_t status)
{
    esp_gsp_err_t err = ESP_GSP_OK;
    uint32_t color = C_CARD2;
    const char *text = "● Voice";
    switch (status) {
    case APP_UI_STATUS_CONNECTING:
        color = 0x4A3B1Fu;
        text = "… Connecting";
        break;
    case APP_UI_STATUS_LISTENING:
        color = C_MINT_DIM;
        text = "● Listening";
        break;
    case APP_UI_STATUS_SPEAKING:
        color = 0x1F4A5Au;
        text = "◉ Speaking";
        break;
    case APP_UI_STATUS_ERROR:
        color = 0x5A2430u;
        text = "✕ Voice error";
        break;
    default:
        break;
    }
    CHECK(gsp_parc_voice_chip_set_color_rgb888(ui, color));
    CHECK(gsp_parc_voice_txt_set_text(ui, text));
    return err;
}

esp_gsp_err_t sv_render_toast(esp_gsp_handle_t ui, const char *utf8)
{
    esp_gsp_err_t err = ESP_GSP_OK;
    const bool show = utf8 && utf8[0];
    if (show) {
        CHECK(gsp_parc_toast_txt_set_text(ui, utf8));
    }
    CHECK(gsp_parc_toast_set_visible(ui, show));
    return err;
}

esp_gsp_err_t sv_render_sim(esp_gsp_handle_t ui, bool attached, bool sheet_open,
                            const app_ui_sim_choices_t *c)
{
    static const set_color_fn label_btn[] = {
        gsp_parc_sim_lbl_0_set_color_rgb888, gsp_parc_sim_lbl_1_set_color_rgb888,
        gsp_parc_sim_lbl_2_set_color_rgb888, gsp_parc_sim_lbl_3_set_color_rgb888,
        gsp_parc_sim_lbl_4_set_color_rgb888,
    };
    static const set_color_fn qa_btn[] = {
        gsp_parc_sim_qa_0_set_color_rgb888, gsp_parc_sim_qa_1_set_color_rgb888,
        gsp_parc_sim_qa_2_set_color_rgb888, gsp_parc_sim_qa_3_set_color_rgb888,
        gsp_parc_sim_qa_4_set_color_rgb888,
    };
    static const set_color_fn seal_btn[] = {
        gsp_parc_sim_seal_0_set_color_rgb888, gsp_parc_sim_seal_1_set_color_rgb888,
        gsp_parc_sim_seal_2_set_color_rgb888,
    };
    static const set_color_fn fail_btn[] = {
        gsp_parc_sim_fail_0_set_color_rgb888, gsp_parc_sim_fail_1_set_color_rgb888,
        gsp_parc_sim_fail_2_set_color_rgb888,
    };
    esp_gsp_err_t err = ESP_GSP_OK;
    CHECK(gsp_parc_sim_pill_w_set_visible(ui, attached));
    CHECK(gsp_parc_sim_sheet_set_visible(ui, attached && sheet_open));
    if (!attached || !c) {
        return err;
    }
#define PAINT(table, value)                                                        \
    for (unsigned i = 0; i < sizeof(table) / sizeof(table[0]); ++i) {              \
        CHECK(table[i](ui, i == (unsigned)(value) ? C_MINT_DIM : C_CARD2));        \
    }
    PAINT(label_btn, c->label)
    PAINT(qa_btn, c->qa)
    PAINT(seal_btn, c->seal)
    PAINT(fail_btn, c->fail)
#undef PAINT
    return err;
}
