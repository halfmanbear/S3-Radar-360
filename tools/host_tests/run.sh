#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
c++ -std=c++17 -DPLANE_RADAR_HOST -Iinclude -Itools/host_preview \
    -I"${ARDUINOJSON_SRC:-.pio/libdeps/rd03/ArduinoJson/src}" \
    tools/host_tests/adsb.cpp src/services/adsb_store.cpp src/data/aircraft_types_data.cpp -o "$tmp/adsb"
"$tmp/adsb"
c++ -std=c++17 -DPLANE_RADAR_HOST -Iinclude \
    -I"${ARDUINOJSON_SRC:-.pio/libdeps/rd03/ArduinoJson/src}" \
    tools/host_tests/forecast.cpp src/services/forecast.cpp -o "$tmp/forecast"
"$tmp/forecast"
c++ -std=c++17 -Iinclude -Itools/host_preview -Itools/host_tests \
    tools/host_tests/map_store.cpp src/services/map_store.cpp -lz -o "$tmp/map_store"
"$tmp/map_store"
c++ -std=c++17 -Iinclude tools/host_tests/radar_extras.cpp -o "$tmp/radar_extras"
"$tmp/radar_extras"
c++ -std=c++17 -Iinclude tools/host_tests/adaptive_updates.cpp -o "$tmp/adaptive_updates"
"$tmp/adaptive_updates"
c++ -std=c++17 -DPLANE_RADAR_HOST -Iinclude -Itools/host_preview tools/host_tests/polish.cpp -o "$tmp/polish"
"$tmp/polish"
for test in update_notice weather_bench weather_resample; do
    c++ -O2 -std=c++17 -Iinclude "tools/host_tests/$test.cpp" -o "$tmp/$test"
    "$tmp/$test"
done
python3 scripts/release_metadata.py >/dev/null
python3 tools/host_tests/package.py
