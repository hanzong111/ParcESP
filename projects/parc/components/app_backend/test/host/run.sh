#!/bin/sh
# Host test for app_backend JSON parsing. Needs `idf.py -C projects/parc reconfigure` first
# (downloads cJSON into managed_components/).
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
COMP="$HERE/../.."
CJSON="$COMP/../../managed_components/espressif__cjson/cJSON"
OUT="${TMPDIR:-/tmp}/parc_test_state_json"
gcc -std=c11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined \
    -I"$HERE/shim" -I"$COMP" -I"$COMP/include" -I"$COMP/../app_agora/include" -I"$CJSON" \
    "$HERE/test_state_json.c" "$COMP/state_json.c" "$CJSON/cJSON.c" -o "$OUT"
"$OUT" "$HERE/state_inspection_failed.json"
