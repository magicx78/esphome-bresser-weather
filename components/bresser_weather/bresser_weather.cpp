#ifdef USE_ARDUINO

#include "bresser_weather.h"

#include <SPI.h>

#include <cmath>

namespace esphome {
namespace bresser_weather {

static const char *const TAG = "bresser_weather";

/// How often reception timeouts are checked.
static const uint32_t CHECK_INTERVAL_MS = 10000;
/// Re-initialize the radio if no valid frame at all was received for this long.
static const uint32_t RADIO_WATCHDOG_MS = 10 * 60 * 1000;

void BresserWeatherHub::setup() {
  ESP_LOGCONFIG(TAG, "Setting up Bresser weather receiver…");

  if (sck_pin_ >= 0 && miso_pin_ >= 0 && mosi_pin_ >= 0 && cs_pin_ >= 0) {
    SPI.begin(sck_pin_, miso_pin_, mosi_pin_, cs_pin_);
  } else {
    ESP_LOGW(TAG, "SPI pins not fully configured, using Arduino defaults");
  }

  int16_t state = ws_.begin();
  if (state != 0) {
    ESP_LOGE(TAG, "Radio init failed, code=%d — marking component as failed", state);
    this->mark_failed();
    return;
  }
  ESP_LOGI(TAG, "Radio init OK on %s", RECEIVER_CHIP);

  const uint8_t fast = extra_protocols_ & (EXTRA_FINEOFFSET | EXTRA_LACROSSE_TX29);
  if (fast != 0) {
    extra_profiles_.push_back({17241, fast});
  }
  if (extra_protocols_ & EXTRA_LACROSSE_TX35) {
    extra_profiles_.push_back({9579, EXTRA_LACROSSE_TX35});
  }

  const uint32_t now = millis();
  scheduler_.configure(extra_profiles_.size(), extra_listen_ms_, now);
  last_packet_ms_ = now;
  for (auto &station : stations_) {
    station.last_seen_ms = now;
  }
}

void BresserWeatherHub::loop() {
  if (this->update_profile_()) {
    this->receive_();
  }

  const uint32_t now = millis();
  if (now - last_check_ms_ >= CHECK_INTERVAL_MS) {
    last_check_ms_ = now;
    this->check_timeouts_();
    this->check_radio_();
  }
}

void BresserWeatherHub::receive_() {
  if (profile_ == 0) {
    if (ws_.getMessage() == DECODE_OK) {
      last_packet_ms_ = millis();
      scheduler_.on_bresser_packet(last_packet_ms_);
      this->status_clear_warning();
      this->process_decoded_();
    }
    return;
  }

  uint8_t buf[EXTRA_PACKET_SIZE];
  ExtraReading reading;
  if (ws_.receiveRaw(buf, sizeof(buf)) &&
      decode_extra(buf, sizeof(buf), extra_profiles_[profile_ - 1].protocols, reading)) {
    last_packet_ms_ = millis();
    this->status_clear_warning();
    this->publish_extra_(reading, ws_.rssi);
  }
}

/// Apply the radio settings the scheduler asks for. Returns false while the
/// radio is not usable because that failed.
bool BresserWeatherHub::update_profile_() {
  // Bresser values must match WeatherSensor::begin()
  static const uint8_t BRESSER_SYNC[2] = {0xAA, 0x2D};
  static const uint8_t EXTRA_SYNC[2] = {0x2D, 0xD4};

  const uint32_t now = millis();
  const uint8_t wanted = scheduler_.update(now);
  if (wanted == profile_ && !switch_failed_) {
    return true;
  }
  if (switch_failed_ && now - last_switch_ms_ < 1000) {
    return false;
  }
  last_switch_ms_ = now;
  const int16_t state =
      wanted == 0 ? ws_.setRadioProfile(8210, BRESSER_SYNC, MSG_BUF_SIZE)
                  : ws_.setRadioProfile(extra_profiles_[wanted - 1].bit_rate, EXTRA_SYNC, EXTRA_PACKET_SIZE);
  switch_failed_ = state != 0;
  if (switch_failed_) {
    ESP_LOGW(TAG, "Switching radio to profile %u failed, code=%d", wanted, state);
    this->status_set_warning();
    return false;
  }
  profile_ = wanted;
  ESP_LOGV(TAG, "Radio profile %u", wanted);
  return true;
}

void BresserWeatherHub::add_station_(uint32_t sensor_id) {
  for (const auto &station : stations_) {
    if (station.sensor_id == sensor_id) {
      return;
    }
  }
  stations_.push_back({sensor_id, 0, false});
}

void BresserWeatherHub::mark_seen_(uint32_t sensor_id) {
  for (auto &station : stations_) {
    if (station.sensor_id == sensor_id) {
      station.last_seen_ms = millis();
      station.online = true;
    }
  }
}

void BresserWeatherHub::check_timeouts_() {
  if (timeout_ms_ == 0) {
    return;
  }
  const uint32_t now = millis();
  for (auto &station : stations_) {
    if (!station.online || now - station.last_seen_ms < timeout_ms_) {
      continue;
    }
    station.online = false;
    ESP_LOGW(TAG, "Nothing received from 0x%08X for %u min, values are now unknown", (unsigned) station.sensor_id,
             (unsigned) (timeout_ms_ / 60000));
    // The rain counter and the battery state stay valid while there is no reception
    for (BresserField field : {FIELD_TEMPERATURE, FIELD_HUMIDITY, FIELD_WIND_SPEED, FIELD_WIND_GUST,
                               FIELD_WIND_DIRECTION, FIELD_UV, FIELD_LIGHT, FIELD_RSSI, FIELD_GLOBE_TEMPERATURE,
                               FIELD_SOIL_MOISTURE, FIELD_PM_1_0, FIELD_PM_2_5, FIELD_PM_10_0, FIELD_CO2,
                               FIELD_FORMALDEHYDE, FIELD_VOC_LEVEL}) {
      this->publish_sensor_(station.sensor_id, field, NAN);
    }
  }
}

void BresserWeatherHub::check_radio_() {
  if (millis() - last_packet_ms_ < RADIO_WATCHDOG_MS) {
    return;
  }
  last_packet_ms_ = millis();  // next attempt after another interval
  ESP_LOGW(TAG, "No valid frame for %u min, re-initializing radio", (unsigned) (RADIO_WATCHDOG_MS / 60000));
  this->status_set_warning();
  const int16_t state = ws_.begin();
  if (state != 0) {
    ESP_LOGE(TAG, "Radio re-init failed, code=%d", state);
  }
  profile_ = 0;  // begin() restores the Bresser settings
}

void BresserWeatherHub::publish_extra_(const ExtraReading &r, float rssi) {
  ESP_LOGD(TAG, "RX id=0x%08X model=%s rssi=%.1f batt_ok=%d", (unsigned) r.id, r.model, rssi, r.battery_ok);
  this->mark_seen_(r.id);
  const struct {
    BresserField field;
    const char *name;
    float value;
  } values[] = {
      {FIELD_TEMPERATURE, "temperature", r.temperature},
      {FIELD_HUMIDITY, "humidity", r.humidity},
      {FIELD_WIND_SPEED, "wind_speed", r.wind_speed},
      {FIELD_WIND_GUST, "wind_gust", r.wind_gust},
      {FIELD_WIND_DIRECTION, "wind_direction", r.wind_direction},
      {FIELD_RAIN, "rain", r.rain},
      {FIELD_UV, "uv", r.uv},
      {FIELD_LIGHT, "light", r.light},
      {FIELD_SOIL_MOISTURE, "soil_moisture", r.soil_moisture},
  };
  for (const auto &v : values) {
    if (!std::isnan(v.value)) {
      ESP_LOGD(TAG, "  %s=%.1f", v.name, v.value);
      this->publish_sensor_(r.id, v.field, v.value);
    }
  }
  if (!std::isnan(rssi)) {
    this->publish_sensor_(r.id, FIELD_RSSI, rssi);
  }
  this->publish_sensor_(r.id, FIELD_BATTERY_OK, r.battery_ok ? 1.0f : 0.0f);
  this->publish_binary_sensor_(r.id, FIELD_BATTERY_LOW, !r.battery_ok);
}

// Fields shared by weather stations, thermo-/hygrometers and pool thermometers.
void BresserWeatherHub::publish_weather_(const WeatherSensor::Sensor &s) {
  if (s.w.temp_ok) {
    ESP_LOGD(TAG, "  temp=%.1f°C", s.w.temp_c);
    this->publish_checked_(s.sensor_id, FIELD_TEMPERATURE, s.w.temp_c, -50.0f, 60.05f);
  }
  if (s.w.humidity_ok) {
    ESP_LOGD(TAG, "  humidity=%u%%", s.w.humidity);
    this->publish_checked_(s.sensor_id, FIELD_HUMIDITY, (float) s.w.humidity, 1.0f, 100.0f);
  }
  if (s.w.wind_ok) {
    ESP_LOGD(TAG, "  wind avg=%.1f gust=%.1f dir=%.0f", s.w.wind_avg_meter_sec, s.w.wind_gust_meter_sec,
             s.w.wind_direction_deg);
    this->publish_checked_(s.sensor_id, FIELD_WIND_SPEED, s.w.wind_avg_meter_sec, 0.0f, 100.0f);
    this->publish_checked_(s.sensor_id, FIELD_WIND_GUST, s.w.wind_gust_meter_sec, 0.0f, 100.0f);
    this->publish_checked_(s.sensor_id, FIELD_WIND_DIRECTION, s.w.wind_direction_deg, 0.0f, 360.0f);
  }
  if (s.w.rain_ok) {
    ESP_LOGD(TAG, "  rain=%.1fmm", s.w.rain_mm);
    this->publish_checked_(s.sensor_id, FIELD_RAIN, s.w.rain_mm, 0.0f, 99999.9f);
  }
  if (s.w.uv_ok) {
    this->publish_checked_(s.sensor_id, FIELD_UV, s.w.uv, 0.0f, 30.0f);
  }
  if (s.w.light_ok) {
    this->publish_checked_(s.sensor_id, FIELD_LIGHT, s.w.light_lux, 0.0f, 250000.0f);
  }
  // The other decoders leave tglobe_ok untouched
  if (s.s_type == SENSOR_TYPE_WEATHER8 && s.decoder == DECODER_7IN1 && s.w.tglobe_ok) {
    this->publish_checked_(s.sensor_id, FIELD_GLOBE_TEMPERATURE, s.w.tglobe_c, -50.0f, 100.0f);
  }
}

void BresserWeatherHub::process_decoded_() {
  for (size_t i = 0; i < ws_.sensor.size(); i++) {
    auto &s = ws_.sensor[i];
    if (!s.valid) {
      continue;
    }

    ESP_LOGD(TAG, "RX id=0x%08X type=%u chan=%u dec=%u rssi=%.1f batt_ok=%d",
             (unsigned) s.sensor_id, s.s_type, s.chan, s.decoder, s.rssi, s.battery_ok);
    this->mark_seen_(s.sensor_id);
    bool battery_valid = true;

    // s.w, s.soil, s.pm, ... share memory: read only the member that belongs
    // to the sensor type. Type numbers overlap between decoders (9 is both a
    // rain gauge and a lightning sensor), so check the decoder as well.
    if (s.decoder == DECODER_LIGHTNING) {
      ESP_LOGD(TAG, "  lightning count=%u distance=%ukm", s.lgt.strike_count, s.lgt.distance_km);
      this->publish_sensor_(s.sensor_id, FIELD_LIGHTNING_COUNT, s.lgt.strike_count);
      this->publish_sensor_(s.sensor_id, FIELD_LIGHTNING_DISTANCE, s.lgt.distance_km);
    } else if (s.decoder == DECODER_LEAKAGE) {
      ESP_LOGD(TAG, "  leak=%d", s.leak.alarm);
      this->publish_binary_sensor_(s.sensor_id, FIELD_LEAK, s.leak.alarm);
    } else {
      switch (s.s_type) {
        case SENSOR_TYPE_WEATHER0:  // 5-in-1, professional rain gauge
        case SENSOR_TYPE_WEATHER1:  // 6-in-1, 7-in-1
        case SENSOR_TYPE_WEATHER3:  // 3-in-1
        case SENSOR_TYPE_WEATHER8:  // 8-in-1
          this->publish_weather_(s);
          // 6-in-1 rain messages do not contain the battery flag
          if (s.decoder == DECODER_6IN1 && !s.w.temp_ok) {
            battery_valid = false;
          }
          break;
        case SENSOR_TYPE_THERMO_HYGRO:
        case SENSOR_TYPE_POOL_THERMO:
          if (s.decoder == DECODER_6IN1) {
            this->publish_weather_(s);
          }
          break;
        case SENSOR_TYPE_SOIL:
          if (s.decoder == DECODER_6IN1) {
            ESP_LOGD(TAG, "  soil temp=%.1f°C moisture=%u%%", s.soil.temp_c, s.soil.moisture);
            this->publish_checked_(s.sensor_id, FIELD_TEMPERATURE, s.soil.temp_c, -50.0f, 60.05f);
            this->publish_sensor_(s.sensor_id, FIELD_SOIL_MOISTURE, s.soil.moisture);
          }
          break;
        // The air quality sensors send placeholder values while warming up.
        case SENSOR_TYPE_AIR_PM:
          ESP_LOGD(TAG, "  pm1.0=%u pm2.5=%u pm10=%u", s.pm.pm_1_0, s.pm.pm_2_5, s.pm.pm_10);
          if (!s.pm.pm_1_0_init)
            this->publish_sensor_(s.sensor_id, FIELD_PM_1_0, s.pm.pm_1_0);
          if (!s.pm.pm_2_5_init)
            this->publish_sensor_(s.sensor_id, FIELD_PM_2_5, s.pm.pm_2_5);
          if (!s.pm.pm_10_init)
            this->publish_sensor_(s.sensor_id, FIELD_PM_10_0, s.pm.pm_10);
          break;
        case SENSOR_TYPE_CO2:
          ESP_LOGD(TAG, "  co2=%uppm", s.co2.co2_ppm);
          if (!s.co2.co2_init)
            this->publish_sensor_(s.sensor_id, FIELD_CO2, s.co2.co2_ppm);
          break;
        case SENSOR_TYPE_HCHO_VOC:
          ESP_LOGD(TAG, "  hcho=%uppb voc_level=%u", s.voc.hcho_ppb, s.voc.voc_level);
          if (!s.voc.hcho_init)
            this->publish_sensor_(s.sensor_id, FIELD_FORMALDEHYDE, s.voc.hcho_ppb);
          if (!s.voc.voc_init)
            this->publish_sensor_(s.sensor_id, FIELD_VOC_LEVEL, s.voc.voc_level);
          break;
        default:
          break;
      }
    }

    // NAN: level could not be sampled while the frame was on air
    if (!std::isnan(s.rssi)) {
      this->publish_sensor_(s.sensor_id, FIELD_RSSI, s.rssi);
    }
    if (battery_valid) {
      this->publish_sensor_(s.sensor_id, FIELD_BATTERY_OK, s.battery_ok ? 1.0f : 0.0f);
      this->publish_binary_sensor_(s.sensor_id, FIELD_BATTERY_LOW, !s.battery_ok);
    }

    // Free the slot. No data is lost: every message publishes the fields it
    // carries right away, and nothing has to be accumulated across messages.
    // Keeping slots would let foreign sensors in range fill the table.
    s.valid = false;
  }
}

void BresserWeatherHub::publish_checked_(uint32_t sensor_id, BresserField field, float value, float min, float max) {
  if (value < min || value > max) {
    ESP_LOGW(TAG, "Ignoring implausible value %.1f from 0x%08X (field %u)", value, (unsigned) sensor_id,
             (unsigned) field);
    return;
  }
  this->publish_sensor_(sensor_id, field, value);
}

void BresserWeatherHub::publish_binary_sensor_(uint32_t sensor_id, BresserField field, bool value) {
#ifdef USE_BINARY_SENSOR
  for (auto &b : binary_bindings_) {
    if (b.sensor_id == sensor_id && b.field == field) {
      b.target->publish_state(value);
    }
  }
#endif
}

void BresserWeatherHub::publish_sensor_(uint32_t sensor_id, BresserField field, float value) {
#ifdef USE_SENSOR
  for (auto &b : bindings_) {
    if (b.sensor_id == sensor_id && b.field == field) {
      b.target->publish_state(value);
    }
  }
#endif
}

void BresserWeatherHub::dump_config() {
  ESP_LOGCONFIG(TAG, "Bresser Weather Hub:");
  ESP_LOGCONFIG(TAG, "  Radio chip: %s", RECEIVER_CHIP);
  ESP_LOGCONFIG(TAG, "  SPI pins: SCK=%d MISO=%d MOSI=%d CS=%d", sck_pin_, miso_pin_, mosi_pin_, cs_pin_);
  ESP_LOGCONFIG(TAG, "  Radio pins: IRQ=%d RST=%d GPIO/DIO1=%d", PIN_RECEIVER_IRQ, PIN_RECEIVER_RST, PIN_RECEIVER_GPIO);
  if (timeout_ms_ == 0) {
    ESP_LOGCONFIG(TAG, "  Reception timeout: never");
  } else {
    ESP_LOGCONFIG(TAG, "  Reception timeout: %u min", (unsigned) (timeout_ms_ / 60000));
  }
  for (const auto &p : extra_profiles_) {
    ESP_LOGCONFIG(TAG, "  Extra protocols at %u Baud:%s%s%s, listening %u ms at a time", (unsigned) p.bit_rate,
                  (p.protocols & EXTRA_FINEOFFSET) ? " fineoffset" : "",
                  (p.protocols & EXTRA_LACROSSE_TX29) ? " lacrosse_tx29" : "",
                  (p.protocols & EXTRA_LACROSSE_TX35) ? " lacrosse_tx35" : "", (unsigned) extra_listen_ms_);
  }
  for (const auto &station : stations_) {
    ESP_LOGCONFIG(TAG, "  Sensor ID: 0x%08X", (unsigned) station.sensor_id);
  }
#ifdef USE_SENSOR
  for (const auto &b : bindings_) {
    LOG_SENSOR("    ", "Sensor", b.target);
  }
#endif
#ifdef USE_BINARY_SENSOR
  for (const auto &b : binary_bindings_) {
    LOG_BINARY_SENSOR("    ", "Binary Sensor", b.target);
  }
#endif
  if (this->is_failed()) {
    ESP_LOGE(TAG, "  Radio not found, check wiring and pin numbers");
  }
}

}  // namespace bresser_weather
}  // namespace esphome

#endif  // USE_ARDUINO
