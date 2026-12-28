#include "extra_protocols.h"

// Message layouts as documented by the rtl_433 project
// (https://github.com/merbanan/rtl_433); independent implementation.

namespace esphome {
namespace bresser_weather {

static uint8_t crc8(const uint8_t *data, size_t len) {
  uint8_t crc = 0;
  for (size_t i = 0; i < len; i++) {
    crc ^= data[i];
    for (int bit = 0; bit < 8; bit++)
      crc = (crc & 0x80) ? (uint8_t) ((crc << 1) ^ 0x31) : (uint8_t) (crc << 1);
  }
  return crc;
}

// Fine Offset messages end in CRC-8 over the payload, then a sum over
// everything before it. `len` is the payload length without those two bytes.
static bool check_fineoffset(const uint8_t *msg, size_t len) {
  uint8_t sum = 0;
  for (size_t i = 0; i <= len; i++)
    sum += msg[i];
  return crc8(msg, len) == msg[len] && sum == msg[len + 1];
}

static uint32_t id24(const uint8_t *msg) {
  return ((uint32_t) msg[1] << 16) | ((uint32_t) msg[2] << 8) | msg[3];
}

// Raw values with all bits set mean "invalid".
static float scaled(uint32_t raw, uint32_t invalid, float factor, float offset = 0.0f) {
  return raw == invalid ? NAN : raw * factor + offset;
}

// WH24 and WH65/WS69 share this format but use different wind and rain
// factors. Only their packet length tells them apart, which a fixed-length
// receiver cannot see, so this assumes the common WH65/WS69.
static bool decode_wh65(const uint8_t *msg, ExtraReading &out) {
  if (!check_fineoffset(msg, 15))
    return false;
  static const uint16_t UVI_UPPER[] = {432,  851,  1210, 1570, 2017, 2450, 2761,
                                       3100, 3512, 3918, 4277, 4650, 5029};
  const uint8_t flags = msg[3];
  out.model = "Fine Offset WH65/WS69";
  out.id |= msg[1];
  out.battery_ok = (flags & 0x08) == 0;
  out.temperature = scaled(((flags & 0x07) << 8) | msg[4], 0x7FF, 0.1f, -40.0f);
  out.humidity = scaled(msg[5], 0xFF, 1.0f);
  out.wind_direction = scaled(((flags & 0x80) << 1) | msg[2], 0x1FF, 1.0f);
  out.wind_speed = scaled(((flags & 0x10) << 4) | msg[6], 0x1FF, 0.51f / 8.0f);
  out.wind_gust = scaled(msg[7], 0xFF, 0.51f);
  out.rain = ((msg[8] << 8) | msg[9]) * 0.254f;
  const uint16_t uv_raw = (msg[10] << 8) | msg[11];
  if (uv_raw != 0xFFFF) {
    int uvi = 0;
    while (uvi < 13 && UVI_UPPER[uvi] < uv_raw)
      uvi++;
    out.uv = uvi;
  }
  out.light = scaled(((uint32_t) msg[12] << 16) | (msg[13] << 8) | msg[14], 0xFFFFFF, 0.1f);
  return true;
}

// WS80 and WS90 agree on bytes 0-13; the WS90 adds a rain total.
static bool decode_ws80_ws90(const uint8_t *msg, bool ws90, ExtraReading &out) {
  if (!check_fineoffset(msg, ws90 ? 30 : 16))
    return false;
  const uint8_t flags = msg[7];
  out.model = ws90 ? "Ecowitt WS90" : "Ecowitt WS80";
  out.id |= id24(msg);
  out.battery_ok = msg[6] * 20 >= 2400;  // mV
  out.temperature = scaled(((flags & 0x03) << 8) | msg[8], 0x3FF, 0.1f, -40.0f);
  out.humidity = scaled(msg[9], 0xFF, 1.0f);
  out.wind_speed = scaled(((flags & 0x10) << 4) | msg[10], 0x1FF, 0.1f);
  out.wind_direction = scaled(((flags & 0x20) << 3) | msg[11], 0x1FF, 1.0f);
  out.wind_gust = scaled(((flags & 0x40) << 2) | msg[12], 0x1FF, 0.1f);
  out.uv = scaled(msg[13], 0xFF, 0.1f);
  out.light = scaled((msg[4] << 8) | msg[5], 0xFFFF, 10.0f);
  if (ws90)
    out.rain = ((msg[19] << 8) | msg[20]) * 0.1f;
  return true;
}

static bool decode_fineoffset(const uint8_t *msg, ExtraReading &out) {
  out.id = (uint32_t) msg[0] << 24;
  switch (msg[0]) {
    case 0x24:
      return decode_wh65(msg, out);
    case 0x30:
    case 0x37:
      if (!check_fineoffset(msg, 5))
        return false;
      out.model = "Ecowitt WH31";
      // The channel (1-8) is part of the ID: the device ID has only 8 bits.
      out.id |= (uint32_t) (((msg[2] & 0x70) >> 4) + 1) << 8 | msg[1];
      out.battery_ok = (msg[2] & 0x04) == 0;
      out.temperature = (((msg[2] & 0x03) << 8) | msg[3]) * 0.1f - 40.0f;
      out.humidity = scaled(msg[4], 0xFF, 1.0f);
      return true;
    case 0x40:
      if (!check_fineoffset(msg, 7))
        return false;
      out.model = "Ecowitt WH40";
      out.id |= id24(msg) & 0x0FFFFF;
      out.battery_ok = (msg[4] & 0x1F) >= 12;  // 0.1 V
      out.rain = ((msg[5] << 8) | msg[6]) * 0.1f;
      return true;
    case 0x51:
      if (!check_fineoffset(msg, 12))
        return false;
      out.model = "Ecowitt WH51";
      out.id |= id24(msg);
      out.battery_ok = (msg[4] & 0x1F) >= 13;  // 0.1 V
      out.soil_moisture = msg[6];
      return true;
    case 0x80:
      return decode_ws80_ws90(msg, false, out);
    case 0x90:
      return decode_ws80_ws90(msg, true, out);
    default:
      return false;
  }
}

static bool decode_lacrosse(const uint8_t *msg, bool tx35, ExtraReading &out) {
  if ((msg[0] >> 4) != 0x9 || crc8(msg, 4) != msg[4])
    return false;
  const uint8_t tens = msg[1] & 0x0F, ones = msg[2] >> 4, tenths = msg[2] & 0x0F;
  if (tens > 9 || ones > 9 || tenths > 9)
    return false;
  const uint8_t humidity = msg[3] & 0x7F;
  uint8_t id = ((msg[0] & 0x0F) << 2) | (msg[1] >> 6);
  if (humidity == 0x7D)  // second temperature channel of the TX25
    id += 0x40;
  out.model = tx35 ? "LaCrosse TX35" : "LaCrosse TX29";
  out.id = (tx35 ? 0x35000000u : 0x29000000u) | id;
  out.battery_ok = (msg[3] & 0x80) == 0;
  out.temperature = tens * 10 + ones + tenths * 0.1f - 40.0f;
  if (humidity <= 100)  // 0x6A: no humidity sensor
    out.humidity = humidity;
  return true;
}

bool decode_extra(const uint8_t *msg, size_t len, uint8_t protocols, ExtraReading &out) {
  if (len < EXTRA_PACKET_SIZE)
    return false;
  out = ExtraReading();
  if ((protocols & EXTRA_FINEOFFSET) && decode_fineoffset(msg, out))
    return true;
  out = ExtraReading();
  if ((protocols & EXTRA_LACROSSE_TX29) && decode_lacrosse(msg, false, out))
    return true;
  return (protocols & EXTRA_LACROSSE_TX35) && decode_lacrosse(msg, true, out);
}

void ProfileScheduler::on_bresser_packet(uint32_t now) {
  if (packets_ == 0 || now - last_packet_ >= REPEAT_WINDOW_MS)
    packets_++;
  last_packet_ = now;
}

uint8_t ProfileScheduler::update(uint32_t now) {
  if (extra_profiles_ == 0)
    return 0;
  if (current_ == 0) {
    if (packets_ >= 2 || now - since_ >= MAX_BRESSER_WAIT_MS) {
      last_extra_ = last_extra_ % extra_profiles_ + 1;
      current_ = last_extra_;
      since_ = now;
    }
  } else if (now - since_ >= listen_ms_) {
    current_ = 0;
    packets_ = 0;
    since_ = now;
  }
  return current_;
}

}  // namespace bresser_weather
}  // namespace esphome
