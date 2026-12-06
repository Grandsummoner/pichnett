#!/bin/sh
# Run every firmware-free check on the plugin. Needs the unpacked 1010music plugin SDK (not included here):
#   BENTO_PLUGIN_SDK=/path/to/bento-plugin-sdk-1.0.0 scripts/check.sh
set -e
SDK="${BENTO_PLUGIN_SDK:?set BENTO_PLUGIN_SDK to the unpacked bento-plugin-sdk folder}"
cd "$(dirname "$0")/.."
echo "== SDK desktop checks"
python3 "$SDK/tools/mpsdk.py" test plugins/pichnett
echo "== sanitizer fuzz (needs gcc)"
gcc -std=gnu99 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -I "$SDK/include" -Wall -Wextra -Wno-unused-parameter tests/fuzz.c -lm -o /tmp/pichnett_fuzz
/tmp/pichnett_fuzz
echo "== strict warnings"
W=$(gcc -std=gnu99 -O2 -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wno-sign-conversion -I "$SDK/include" -c plugins/pichnett/pichnett.c -o /dev/null 2>&1 | grep -c warning || true)
echo "warnings: $W"; [ "$W" = "0" ]
echo "== card-ready build"
rm -rf card && python3 "$SDK/tools/mpsdk.py" build plugins/pichnett --out card
echo "ALL CHECKS PASSED"
