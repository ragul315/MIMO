#!/usr/bin/env bash
# Builds and runs the phase 3 host tests in an Ubuntu container (needs the mimo-libs volume with ArduinoJson).
set -euo pipefail
apt-get update -qq >/dev/null
apt-get install -y -qq g++ >/dev/null
g++ -std=c++17 -Wall -Wextra -DARDUINOJSON_ENABLE_STD_STRING=1 \
  -I/work/mimo/tests/shim -I/work/mimo \
  -I/root/Arduino/libraries/ArduinoJson/src \
  /work/mimo/tests/test_phase3.cpp -o /tmp/test_phase3
/tmp/test_phase3
