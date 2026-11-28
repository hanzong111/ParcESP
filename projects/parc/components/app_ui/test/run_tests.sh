#!/bin/sh
# Build and run the app_ui host unit tests (no board, no ESP-IDF build needed).
# Needs the esp-gsp component resolved once by `idf.py reconfigure` (for esp_gsp.h).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
ui="$here/.."
gsp="$ui/../../managed_components/espressif__esp-gsp/include"
out="${TMPDIR:-/tmp}/parc_test_station_model"
${CC:-cc} -std=c11 -Wall -Wextra -Werror -I "$ui/include" -I "$ui/src" -I "$gsp" \
    "$ui/src/station_model.c" "$here/test_station_model.c" -o "$out"
"$out"
