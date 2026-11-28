// SPDX-License-Identifier: Apache-2.0
/* Host test for app_backend's JSON parsing against real backend output.
 * Run: ./run.sh  (needs gcc and the managed cJSON from `idf.py reconfigure`). */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "state_json.h"

static char *read_file(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    assert(f);
    fseek(f, 0, SEEK_END);
    *len = (size_t)ftell(f);
    rewind(f);
    char *buf = malloc(*len + 1);
    assert(fread(buf, 1, *len, f) == *len);
    buf[*len] = '\0';
    fclose(f);
    return buf;
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    size_t len;
    char *json = read_file(argv[1], &len);
    app_backend_state_t s;
    assert(state_json_parse(json, len, &s) == ESP_OK);

    assert(s.version == 4);
    assert(s.stage == APP_BACKEND_STAGE_INSPECTION);
    assert(!s.busy);
    assert(strcmp(s.packer, "Demo Packer") == 0);
    assert(strcmp(s.order_id, "ORD-1002") == 0);
    assert(s.line_count == 3 && !s.lines_truncated);
    assert(strcmp(s.lines[0].sku, "MUG-RED") == 0 && s.lines[0].qty == 1 && s.lines[0].seen == 0);
    assert(strcmp(s.lines[1].name, "Gel pen") == 0 && s.lines[1].qty == 3 && s.lines[1].seen == 3);
    assert(strcmp(s.lines[2].variant, "A5, dotted") == 0 && !s.lines[2].has_image);
    assert(s.packing_index == 1 && s.packing_total == 3 && !s.packing_done);
    assert(s.has_inspection && !s.inspection_passed && s.inspection_attempt == 1);
    assert(s.inspection_confidence > 0.89f && s.inspection_confidence < 0.91f);
    assert(strcmp(s.inspection_unexpected, "mock: unknown item") == 0);
    assert(s.has_alert && strcmp(s.alert_code, "inspection_failed") == 0);
    assert(strncmp(s.alert_message, "Inspection failed: missing 1", 28) == 0);
    assert(!s.has_last_result);

    /* Bad input leaves the output untouched. */
    app_backend_state_t before = s;
    assert(state_json_parse("{\"stage\":1}", 11, &s) == ESP_ERR_INVALID_RESPONSE);
    assert(state_json_parse("not json", 8, &s) == ESP_ERR_INVALID_RESPONSE);
    assert(memcmp(&before, &s, sizeof(s)) == 0);

    /* Idle screen after stage 5, unknown future stage, and too many lines. */
    const char *idle = "{\"version\":9,\"stage\":\"scan_label\",\"busy\":false,\"order\":null,"
                       "\"lines\":[],\"packing\":null,\"inspection\":null,\"alert\":null,"
                       "\"last_result\":{\"order_id\":\"ORD-1001\",\"status\":\"completed\","
                       "\"overridden\":true,\"at\":1}}";
    assert(state_json_parse(idle, strlen(idle), &s) == ESP_OK);
    assert(s.stage == APP_BACKEND_STAGE_SCAN_LABEL && s.order_id[0] == '\0' && s.line_count == 0);
    assert(s.has_last_result && s.last_overridden && strcmp(s.last_order_id, "ORD-1001") == 0);
    assert(s.capture == APP_BACKEND_CAPTURE_NONE);

    /* Voice photo request. */
    const char *cap = "{\"version\":10,\"stage\":\"final_scan\",\"capture\":{\"seq\":42,\"kind\":\"label\"}}";
    assert(state_json_parse(cap, strlen(cap), &s) == ESP_OK);
    assert(s.capture == APP_BACKEND_CAPTURE_LABEL && s.capture_seq == 42);

    char many[2048] = "{\"version\":1,\"stage\":\"later\",\"lines\":[";
    for (int i = 0; i < 10; ++i) {
        strcat(many, i ? ",{\"sku\":\"S\",\"qty\":1}" : "{\"sku\":\"S\",\"qty\":1}");
    }
    strcat(many, "]}");
    assert(state_json_parse(many, strlen(many), &s) == ESP_OK);
    assert(s.stage == APP_BACKEND_STAGE_UNKNOWN);
    assert(s.line_count == APP_BACKEND_MAX_LINES && s.lines_truncated);

    /* Voice params. */
    const char *voice = "{\"app_id\":\"abc\",\"channel\":\"parc-st1\",\"token\":\"\",\"uid\":123456}";
    app_agora_join_params_t join;
    assert(state_json_parse_voice(voice, strlen(voice), &join) == ESP_OK);
    assert(strcmp(join.channel, "parc-st1") == 0 && join.uid == 123456 && join.token[0] == '\0');
    assert(state_json_parse_voice("{}", 2, &join) == ESP_ERR_INVALID_RESPONSE);

    free(json);
    puts("state_json: all checks passed");
    return 0;
}
