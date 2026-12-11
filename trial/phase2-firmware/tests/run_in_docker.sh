#!/usr/bin/env bash
# Builds and runs the host tests in an Ubuntu container.
# Needs the mimo-libs volume that holds ArduinoJson (see README). Run from anywhere:
#   bash tests/run_in_docker.sh      (inside the phase2-firmware folder)
set -euo pipefail
apt-get update -qq >/dev/null
apt-get install -y -qq g++ >/dev/null
g++ -std=c++17 -Wall -Wextra -DARDUINOJSON_ENABLE_STD_STRING=1 \
  -I/work/mimo/tests/shim -I/work/mimo \
  -I/root/Arduino/libraries/ArduinoJson/src \
  /work/mimo/tests/test_logic.cpp -o /tmp/test_logic
/tmp/test_logic
