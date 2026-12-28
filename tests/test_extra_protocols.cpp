// Host test: g++ -std=c++17 -Wall -Wextra -Werror -Icomponents/bresser_weather
//   tests/test_extra_protocols.cpp components/bresser_weather/extra_protocols.cpp -o /tmp/t && /tmp/t
// Messages are real captures published in the rtl_433 documentation.

#include "extra_protocols.h"

#include <cstdio>
#include <vector>

using namespace esphome::bresser_weather;

static int failures = 0;
#define CHECK(cond) \
  do { \
    if (!(cond)) { \
      printf("FAIL line %d: %s\n", __LINE__, #cond); \
      failures++; \
    } \
  } while (0)
static bool near(float a, float b) { return std::fabs(a - b) < 0.01f; }

static const uint8_t ALL = EXTRA_FINEOFFSET | EXTRA_LACROSSE_TX29 | EXTRA_LACROSSE_TX35;

static bool decode(std::vector<uint8_t> msg, ExtraReading &r, uint8_t protocols = ALL) {
  msg.resize(EXTRA_PACKET_SIZE, 0xA5);  // noise after a short message
  return decode_extra(msg.data(), msg.size(), protocols, r);
}

int main() {
  ExtraReading r;

  CHECK(decode({0x92, 0x84, 0x48, 0x6A, 0xEC}, r));  // TX29, no humidity
  CHECK(r.id == 0x2900000A && near(r.temperature, 4.8f) && std::isnan(r.humidity) && r.battery_ok);
  CHECK(decode({0x92, 0x84, 0x48, 0x6A, 0xEC}, r, EXTRA_LACROSSE_TX35) && r.id == 0x3500000A);
  CHECK(!decode({0x92, 0x84, 0x48, 0x6A, 0xEC}, r, EXTRA_FINEOFFSET));

  CHECK(decode({0x30, 0xC3, 0x81, 0xD5, 0x5C, 0x2A, 0xCF}, r));  // WH31
  CHECK(r.id == 0x300001C3 && near(r.temperature, 6.9f) && near(r.humidity, 92) && r.battery_ok);
  CHECK(!decode({0x30, 0xC3, 0x81, 0xD6, 0x5C, 0x2A, 0xCF}, r));  // one bit error
  CHECK(!decode({0x30, 0xC3, 0x81, 0xD5, 0x5C, 0x2A, 0xCF}, r, EXTRA_LACROSSE_TX29));

  CHECK(decode({0x40, 0x00, 0xCD, 0x6F, 0x10, 0x00, 0x03, 0x37, 0xC6}, r));  // WH40
  CHECK(r.id == 0x4000CD6F && near(r.rain, 0.3f) && std::isnan(r.temperature));

  CHECK(decode({0x51, 0x00, 0x6B, 0x58, 0x6E, 0x7F, 0x24, 0xF8, 0xD2, 0xFF, 0xFF, 0xFF, 0x3C, 0x28}, r));  // WH51
  CHECK(r.id == 0x51006B58 && near(r.soil_moisture, 36) && r.battery_ok);

  CHECK(decode({0x24, 0x1C, 0x59, 0x81, 0xB0, 0x63, 0x04, 0x01, 0x00, 0x33, 0x00, 0x00, 0x00, 0x00, 0x1E, 0x8E,
                0x11}, r));  // WS69
  CHECK(r.id == 0x2400001C && near(r.temperature, 3.2f) && near(r.humidity, 99) && near(r.wind_direction, 345));
  CHECK(near(r.wind_speed, 0.255f) && near(r.wind_gust, 0.51f) && near(r.rain, 12.954f));
  CHECK(near(r.light, 3.0f) && near(r.uv, 0));

  CHECK(decode({0x80, 0x0A, 0x00, 0x3B, 0x00, 0x00, 0x88, 0x8A, 0x59, 0x38, 0x18, 0x6D, 0x1C, 0x00, 0xFF, 0xFF, 0xD8,
                0xDF}, r));  // WS80
  CHECK(r.id == 0x800A003B && near(r.temperature, 20.1f) && near(r.humidity, 56));
  CHECK(near(r.wind_speed, 2.4f) && near(r.wind_gust, 2.8f) && near(r.wind_direction, 109) && std::isnan(r.rain));

  CHECK(decode({0x90, 0x00, 0x34, 0x2B, 0x00, 0x77, 0xA4, 0x82, 0x62, 0x39, 0x00, 0x3E, 0x00, 0x00, 0x3F, 0xFF,
                0x20, 0x00, 0xBA, 0x00, 0x00, 0x26, 0x02, 0x00, 0xFF, 0x9F, 0xF8, 0x00, 0x00, 0x82, 0x92, 0x4F}, r));
  CHECK(r.id == 0x9000342B && near(r.temperature, 21.0f) && near(r.light, 1190) && near(r.rain, 0));

  CHECK(!decode({}, r));
  CHECK(!decode(std::vector<uint8_t>(32, 0x00), r));
  CHECK(!decode(std::vector<uint8_t>(32, 0xFF), r));

  // Without extra protocols the radio never leaves Bresser.
  ProfileScheduler off;
  for (uint32_t t = 0; t < 100000; t += 100)
    CHECK(off.update(t) == 0);

  // One station every 12 s, across the millis() wrap: no packet may be missed,
  // and both extra profiles get their turn.
  ProfileScheduler one;
  one.configure(2, 8000);
  uint32_t start = 0xFFFF0000u, listened[3] = {0, 0, 0};
  int missed = 0;
  one.update(start);
  for (uint32_t t = 0; t < 600000; t += 100) {
    uint8_t p = one.update(start + t);
    listened[p] += 100;
    if (t % 12000 == 5000) {
      if (p == 0)
        one.on_bresser_packet(start + t);
      else
        missed++;
    }
  }
  printf("one station: missed %d of 50, listened %u/%u/%u ms\n", missed, (unsigned) listened[0],
         (unsigned) listened[1], (unsigned) listened[2]);
  CHECK(missed <= 1);
  CHECK(listened[1] > 80000 && listened[2] > 80000);

  // Two stations with a fixed offset: neither may be hidden permanently.
  for (uint32_t offset = 1500; offset < 12000; offset += 500) {
    ProfileScheduler two;
    two.configure(1, 8000);
    int got_a = 0, got_b = 0;
    for (uint32_t t = 0; t < 600000; t += 100) {
      if (two.update(t) != 0)
        continue;
      if (t % 12000 == 0) {
        two.on_bresser_packet(t);
        got_a++;
      }
      if (t % 12000 == offset) {
        two.on_bresser_packet(t);
        got_b++;
      }
    }
    if (got_a < 20 || got_b < 20)
      printf("offset %u: a=%d b=%d of 50\n", (unsigned) offset, got_a, got_b);
    CHECK(got_a >= 20 && got_b >= 20);
  }

  printf(failures ? "%d FAILURES\n" : "all tests passed\n", failures);
  return failures != 0;
}
