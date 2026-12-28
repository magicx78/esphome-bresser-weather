// Host test: feeds frames through the real receiver, decoder and component code.
// Run with tests/run.sh. Recorded frames are taken from the rtl_433 notes in
// WeatherSensorDecoders.cpp.
#include "bresser_weather.h"

#include <cstdlib>
#include <initializer_list>

using namespace esphome;
using namespace esphome::bresser_weather;

uint32_t fake_millis = 0;
int fake_dio1 = LOW;
namespace WeatherSensorReceiver { extern SX1276 radio; }
using WeatherSensorReceiver::radio;

// Configuration storage (WeatherSensorConfig.cpp) is not used by the component
void WeatherSensor::getSensorsCfg(uint8_t &, uint8_t &, uint8_t &decoders) { decoders = 0xFF; }
void WeatherSensor::initList(std::vector<uint32_t> &, const std::vector<uint32_t>, const char *) {}

static int failures = 0;
#define CHECK(cond) \
  do { \
    if (!(cond)) { printf("FAILED line %d: %s\n", __LINE__, #cond); failures++; } \
  } while (0)
static bool near(float a, float b) { return std::fabs(a - b) < 0.02f; }

struct Fixture {
  BresserWeatherHub hub;
  sensor::Sensor s[FIELD_BATTERY_LOW];
  binary_sensor::BinarySensor low, leak;

  explicit Fixture(uint32_t id, uint32_t timeout = 0, uint8_t extra = 0) {
    radio.begin_result = 0;
    fake_dio1 = LOW;
    for (int f = 0; f < FIELD_BATTERY_LOW; f++) hub.register_sensor(id, (BresserField) f, &s[f]);
    hub.register_binary_sensor(id, FIELD_BATTERY_LOW, &low);
    hub.register_binary_sensor(id, FIELD_LEAK, &leak);
    hub.set_extra_protocols(extra);
    hub.set_timeout(timeout);
    hub.setup();
  }
  void receive(const std::vector<uint8_t> &payload) {
    memset(radio.frame, 0, sizeof(radio.frame));
    radio.frame[0] = 0xD4;
    memcpy(radio.frame + 1, payload.data(), payload.size());
    radio.irq();
    hub.loop();
  }
  // Frame of another protocol: the sync word is not part of the data
  void receive_raw(const std::vector<uint8_t> &payload) {
    memset(radio.frame, 0xA5, sizeof(radio.frame));
    memcpy(radio.frame, payload.data(), payload.size());
    radio.irq();
    hub.loop();
  }
  size_t count(BresserField f) { return s[f].values.size(); }
  float last(BresserField f) { return s[f].values.empty() ? -9999.0f : s[f].values.back(); }
};

static uint16_t digest16(const uint8_t *m, int n, uint16_t gen, uint16_t key) {
  uint16_t sum = 0;
  for (int k = 0; k < n; k++)
    for (int i = 7; i >= 0; i--) {
      if ((m[k] >> i) & 1) sum ^= key;
      key = (key & 1) ? (key >> 1) ^ gen : key >> 1;
    }
  return sum;
}

static uint8_t bcd(int v) { return (v / 10) << 4 | (v % 10); }

// 6-in-1 rain message, rain counter in 0.1 mm
static std::vector<uint8_t> rain_6in1(uint32_t id, int raw) {
  std::vector<uint8_t> m(18, 0xFF);
  m[2] = id >> 24; m[3] = id >> 16; m[4] = id >> 8; m[5] = id;
  m[6] = 0x18;
  m[10] = 0x18; m[11] = 0x08;
  m[12] = ~bcd(raw / 10000); m[13] = ~bcd(raw / 100 % 100); m[14] = ~bcd(raw % 100);
  m[16] = 0xF1;
  int sum = 0;
  for (int i = 2; i < 17; i++) sum += m[i];
  m[17] = 0xFF - (sum & 0xFF);
  uint16_t d = digest16(&m[2], 15, 0x8810, 0x5412);
  m[0] = d >> 8; m[1] = d;
  return m;
}

int main() {
  const uint32_t ID6 = 0x188002c3;
  const std::vector<uint8_t> temp6{0x5e, 0xaa, 0x18, 0x80, 0x02, 0xc3, 0x18, 0xfa, 0x8f,
                                   0xfb, 0x27, 0x68, 0x11, 0x84, 0x81, 0xff, 0xf0, 0x72};
  {  // 6-in-1: temperature (recorded) and rain (generated) arrive in separate messages, none is lost (issue #1)
    Fixture f(ID6);
    f.receive(temp6);
    CHECK(near(f.last(FIELD_TEMPERATURE), 11.8f));
    CHECK(near(f.last(FIELD_HUMIDITY), 81));
    CHECK(near(f.last(FIELD_WIND_DIRECTION), 276));
    CHECK(near(f.last(FIELD_WIND_GUST), 5.7f));
    CHECK(f.count(FIELD_RAIN) == 0);
    f.receive(rain_6in1(ID6, 7744));
    CHECK(f.count(FIELD_TEMPERATURE) == 1);
    CHECK(near(f.last(FIELD_RAIN), 774.4f));
    f.receive(temp6);
    CHECK(f.count(FIELD_TEMPERATURE) == 2);
  }
  {  // battery flag comes from temperature messages only, for every rain counter value
    Fixture f(ID6);
    for (int raw = 0; raw < 10000; raw += 100) {
      f.receive(rain_6in1(ID6, raw));
      CHECK(near(f.last(FIELD_RAIN), raw * 0.1f));
    }
    CHECK(f.count(FIELD_BATTERY_OK) == 0 && f.low.values.empty());
    f.receive(temp6);
    CHECK(f.count(FIELD_BATTERY_OK) == 1 && f.low.values.size() == 1);
    CHECK((f.last(FIELD_BATTERY_OK) == 1.0f) == !f.low.values.back());
  }
  {  // corrupted frame is dropped
    Fixture f(ID6);
    auto bad = temp6;
    bad[12] ^= 0x10;
    f.receive(bad);
    CHECK(f.count(FIELD_TEMPERATURE) == 0 && f.count(FIELD_RSSI) == 0);
  }
  {  // RSSI is the level during the frame, not the noise floor after it
    Fixture f(ID6);
    radio.level = -72.0f;
    fake_dio1 = HIGH;
    f.hub.loop();
    radio.level = -110.0f;
    f.receive(temp6);
    CHECK(near(f.last(FIELD_RSSI), -72.0f));
    fake_dio1 = LOW;
    f.receive(temp6);  // not sampled in time: nothing published
    CHECK(f.count(FIELD_RSSI) == 1 && f.count(FIELD_TEMPERATURE) == 2);
  }
  {  // recorded 7-in-1 frame: 200 klx, UV 14
    Fixture f(0x1234);  // other ID: must stay silent
    const std::vector<uint8_t> w7{0x25, 0x44, 0xb4, 0xa5, 0xa3, 0x2a, 0x10, 0xaa, 0xaa, 0xaa, 0xaa, 0xaa, 0xaa,
                                  0xaa, 0x8b, 0xda, 0xc8, 0x8a, 0xaa, 0xaa, 0xbe, 0xaa, 0xaa, 0xaa, 0xaa, 0xaa};
    Fixture g(0x1e0f);
    g.receive(w7);
    CHECK(near(g.last(FIELD_LIGHT), 200000.0f));
    CHECK(near(g.last(FIELD_UV), 14.0f));
    CHECK(near(g.last(FIELD_TEMPERATURE), 21.7f));
    CHECK(f.count(FIELD_TEMPERATURE) == 0);

    // First message after power-up: all digits 0xF. Must not reach the rain counter.
    std::vector<uint8_t> m(26, 0xFF);
    m[2] = 0x1e; m[3] = 0x0f; m[6] = 0x10 ^ 0xaa;
    uint16_t d = digest16(&m[2], 23, 0x8810, 0xba95) ^ 0x6df1;
    m[0] = d >> 8; m[1] = d;
    for (auto &b : m) b ^= 0xaa;
    const size_t frames = g.count(FIELD_BATTERY_OK);
    g.receive(m);
    CHECK(g.count(FIELD_BATTERY_OK) == frames + 1);  // frame itself was accepted
    for (BresserField x : {FIELD_TEMPERATURE, FIELD_HUMIDITY, FIELD_RAIN, FIELD_WIND_SPEED, FIELD_WIND_GUST,
                           FIELD_WIND_DIRECTION, FIELD_UV, FIELD_LIGHT})
      CHECK(g.count(x) == 1);
  }
  {  // soil probe: status flags must not overwrite the measured values (shared union)
    WeatherSensor ws;
    ws.begin(4);
    const uint8_t soil[26]{0xe3, 0xae, 0x18, 0x70, 0x07, 0x93, 0x41, 0xff, 0xff,
                           0xff, 0x00, 0x00, 0x22, 0x12, 0x01, 0xff, 0xf2, 0x79};
    CHECK(ws.decodeMessage(soil, sizeof(soil)) == DECODE_OK);
    CHECK(ws.sensor[0].s_type == SENSOR_TYPE_SOIL);
    CHECK(near(ws.sensor[0].soil.temp_c, 22.1f));
    CHECK(ws.sensor[0].soil.moisture == 0);
    CHECK(ws.sensor[0].battery_ok);
  }
  {  // reception timeout and radio watchdog, also across the millis() overflow
    fake_millis = 0xFFFFFFFF - 5 * 60 * 1000;
    Fixture f(ID6, 30 * 60 * 1000);
    f.receive(temp6);
    f.receive(rain_6in1(ID6, 7744));
    const int begins = radio.begin_count;
    for (int i = 0; i < 29 * 6; i++) { fake_millis += 10000; f.hub.loop(); }
    CHECK(near(f.last(FIELD_TEMPERATURE), 11.8f));
    CHECK(radio.begin_count == begins + 2);
    for (int i = 0; i < 2 * 6; i++) { fake_millis += 10000; f.hub.loop(); }
    CHECK(std::isnan(f.last(FIELD_TEMPERATURE)) && f.count(FIELD_TEMPERATURE) == 2);
    CHECK(near(f.last(FIELD_RAIN), 774.4f));
    CHECK(f.count(FIELD_BATTERY_OK) == 1);
    f.receive(temp6);
    CHECK(near(f.last(FIELD_TEMPERATURE), 11.8f));
  }
  {  // soil probe is published (moisture index 1 = 0 %)
    Fixture f(0x18700793);
    f.receive({0xe3, 0xae, 0x18, 0x70, 0x07, 0x93, 0x41, 0xff, 0xff, 0xff, 0x00, 0x00, 0x22, 0x12, 0x01, 0xff, 0xf2,
               0x79});
    CHECK(near(f.last(FIELD_TEMPERATURE), 22.1f) && near(f.last(FIELD_SOIL_MOISTURE), 0));
    CHECK(f.count(FIELD_HUMIDITY) == 0 && f.count(FIELD_WIND_SPEED) == 0);
  }
  {  // air quality: recorded CO2 and HCHO/VOC frames
    Fixture co2(0x7d28), voc(0x6e0f);
    co2.receive({0xda, 0xb6, 0xd7, 0x82, 0xac, 0xd9, 0xa1, 0xad, 0x9a, 0xad, 0x9a, 0xad, 0x9a,
                 0xaa, 0xaa, 0xaa, 0xaa, 0xaa, 0xaa, 0xaa, 0xaa, 0xe9, 0x9a, 0xaa, 0xaa, 0x00});
    CHECK(near(co2.last(FIELD_CO2), 673) && co2.count(FIELD_TEMPERATURE) == 0);
    voc.receive({0x3f, 0x2d, 0xc4, 0xa5, 0xaa, 0xaf, 0xb1, 0xaa, 0xa8, 0xaa, 0xa8, 0xaa, 0xa8,
                 0xaa, 0xaa, 0xaa, 0xaa, 0xaa, 0xaa, 0xaa, 0xaa, 0xe9, 0xfe, 0xaa, 0xaa, 0x00});
    CHECK(near(voc.last(FIELD_FORMALDEHYDE), 5) && near(voc.last(FIELD_VOC_LEVEL), 4));
  }
  {  // water leakage: recorded frames without and with alarm
    Fixture f(0x80025288);
    std::vector<uint8_t> m(26, 0xFF);
    const uint8_t head[]{0xa6, 0xfb, 0x80, 0x02, 0x52, 0x88, 0x59, 0x70, 0, 0, 0, 0, 0, 0, 0, 0, 0x03};
    memcpy(m.data(), head, sizeof(head));
    f.receive(m);
    CHECK(f.leak.values.size() == 1 && !f.leak.values.back());
    m[7] = 0xb0;
    f.receive(m);
    CHECK(f.leak.values.size() == 2 && f.leak.values.back());
  }
  {  // lightning: recorded frame
    Fixture f(0x1fa2);
    f.receive({0x73, 0x69, 0xb5, 0x08, 0xaa, 0xa2, 0x90, 0xaa, 0xaa, 0xaa, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00});
    CHECK(f.count(FIELD_LIGHTNING_COUNT) == 1 && near(f.last(FIELD_LIGHTNING_DISTANCE), 0));
    CHECK(f.count(FIELD_TEMPERATURE) == 0 && f.count(FIELD_RAIN) == 0);
  }
  {  // other protocols: switch after the second Bresser packet and back again
    const std::vector<uint8_t> wh31{0x30, 0xc3, 0x81, 0xd5, 0x5c, 0x2a, 0xcf};
    fake_millis = 0;
    Fixture f(0x300001c3, 0, EXTRA_FINEOFFSET);
    CHECK(radio.bit_rate == 8210);
    f.receive(temp6);
    fake_millis += 12000;
    f.hub.loop();
    CHECK(radio.bit_rate == 8210);
    f.receive(temp6);
    f.hub.loop();
    CHECK(radio.bit_rate == 17241 && radio.packet_length == 32);
    radio.level = -80.0f;
    fake_dio1 = HIGH;
    f.hub.loop();
    f.receive_raw(wh31);
    CHECK(near(f.last(FIELD_TEMPERATURE), 6.9f) && near(f.last(FIELD_HUMIDITY), 92));
    CHECK(near(f.last(FIELD_RSSI), -80.0f) && !f.low.values.back());
    fake_dio1 = LOW;

    // A failed switch is retried after a second, without receiving in between
    radio.switch_result = -1;
    fake_millis += 8000;
    f.receive_raw(wh31);
    CHECK(f.count(FIELD_TEMPERATURE) == 1);
    radio.switch_result = 0;
    radio.packet_length = 0;
    f.hub.loop();
    CHECK(radio.packet_length == 0);
    fake_millis += 1000;
    f.hub.loop();
    CHECK(radio.bit_rate == 8210 && radio.packet_length == MSG_BUF_SIZE);
  }
  {  // watchdog resets the radio to Bresser while listening elsewhere: settings are applied again
    fake_millis = 0;
    Fixture f(ID6, 0, EXTRA_LACROSSE_TX35);
    const int begins = radio.begin_count;
    for (int i = 0; i < 11 * 600; i++) {
      fake_millis += 100;
      f.hub.loop();
      f.hub.loop();
      CHECK((radio.packet_length == 32) == (radio.bit_rate == 9579));
    }
    CHECK(radio.begin_count == begins + 1);
  }
  {  // missing radio: component fails instead of blocking the boot
    Fixture ok(ID6);
    BresserWeatherHub hub;
    radio.begin_result = -2;
    hub.setup();
    CHECK(hub.is_failed());
  }
  if (failures == 0) printf("all tests passed\n");
  return failures != 0;
}
