#!/bin/sh
# Builds and runs the host tests. Needs only a C++17 compiler.
set -e
cd "$(dirname "$0")/.."
out="$(mktemp -d)"
trap 'rm -rf "$out"' EXIT
lib=BresserWeatherSensorReceiver/src
${CXX:-g++} -std=gnu++17 -g -fsanitize=address,undefined -Wall -Wno-format -Wno-unused-variable \
  -DUSE_ARDUINO -DUSE_SENSOR -DUSE_BINARY_SENSOR -DUSE_SX1276 \
  -DPIN_RECEIVER_CS=18 -DPIN_RECEIVER_IRQ=26 -DPIN_RECEIVER_GPIO=33 -DPIN_RECEIVER_RST=23 \
  -DBRESSER_5_IN_1 -DBRESSER_6_IN_1 -DBRESSER_7_IN_1 -DBRESSER_LIGHTNING -DBRESSER_LEAKAGE \
  -Itests/stubs -I"$lib" -Icomponents/bresser_weather \
  tests/test_receiver.cpp components/bresser_weather/bresser_weather.cpp \
  components/bresser_weather/extra_protocols.cpp \
  "$lib/WeatherSensor.cpp" "$lib/WeatherSensorDecoders.cpp" \
  -o "$out/test"
ASAN_OPTIONS=detect_leaks=0 "$out/test"

${CXX:-g++} -std=c++17 -g -fsanitize=address,undefined -Wall -Wextra -Werror -Icomponents/bresser_weather \
  tests/test_extra_protocols.cpp components/bresser_weather/extra_protocols.cpp -o "$out/test_extra"
"$out/test_extra"
