#ifdef USE_ARDUINO

#include "bresser_weather.h"

#include <SPI.h>

// Interrupt handler of the vendored library (WeatherSensor.cpp).
extern void setFlag();

namespace esphome {
namespace bresser_weather {

static const char *const TAG = "bresser_weather";

static volatile bool extra_received = false;
static void IRAM_ATTR on_extra_received() { extra_received = true; }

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
  if (fast != 0)
    extra_profiles_.push_back({17.241f, fast});
  if (extra_protocols_ & EXTRA_LACROSSE_TX35)
    extra_profiles_.push_back({9.579f, EXTRA_LACROSSE_TX35});
  scheduler_.configure(extra_profiles_.size(), extra_listen_ms_);
}

void BresserWeatherHub::loop() {
  const uint32_t now = millis();
  const uint8_t wanted = scheduler_.update(now);
  if (wanted != profile_ && (last_switch_error_ms_ == 0 || now - last_switch_error_ms_ >= 1000)) {
    if (this->switch_profile_(wanted)) {
      profile_ = wanted;
      last_switch_error_ms_ = 0;
      this->status_clear_warning();
    } else {
      last_switch_error_ms_ = now | 1;  // 0 means "no error"
      this->status_set_warning();
    }
  }
  if (last_switch_error_ms_ != 0) {
    return;  // radio settings are undefined until a switch succeeds
  }
  if (profile_ != 0) {
    this->receive_extra_();
    return;
  }

  int status = ws_.getMessage();
  if (status != DECODE_OK) {
    return;
  }
  last_packet_ms_ = millis();
  scheduler_.on_bresser_packet(last_packet_ms_);
  this->process_decoded_();
}

bool BresserWeatherHub::switch_profile_(uint8_t profile) {
  auto &radio = WeatherSensorReceiver::radio;
  // Same carrier and receiver bandwidth for all profiles; begin() already set
  // them. Bresser values must match WeatherSensor::begin().
  uint8_t bresser_sync[] = {0xAA, 0x2D};
  uint8_t extra_sync[] = {0x2D, 0xD4};
  const bool bresser = profile == 0;

  int16_t state = radio.setBitRate(bresser ? 8.21f : extra_profiles_[profile - 1].bit_rate);
  if (state == RADIOLIB_ERR_NONE)
    state = radio.setSyncWord(bresser ? bresser_sync : extra_sync, 2);
  if (state == RADIOLIB_ERR_NONE)
    state = radio.fixedPacketLengthMode(bresser ? MSG_BUF_SIZE : EXTRA_PACKET_SIZE);
  if (state == RADIOLIB_ERR_NONE) {
    extra_received = false;
    radio.setPacketReceivedAction(bresser ? setFlag : on_extra_received);
    state = radio.startReceive();
  }
  if (state != RADIOLIB_ERR_NONE) {
    ESP_LOGW(TAG, "Switching radio to profile %u failed, code=%d", profile, state);
    return false;
  }
  ESP_LOGV(TAG, "Radio profile %u", profile);
  return true;
}

void BresserWeatherHub::receive_extra_() {
  if (!extra_received) {
    return;
  }
  extra_received = false;

  auto &radio = WeatherSensorReceiver::radio;
  uint8_t buf[EXTRA_PACKET_SIZE];
  // Read before anything restarts the receiver: FSK mode has no packet RSSI.
  const float rssi = radio.getRSSI(true, true);
  const int16_t state = radio.readData(buf, sizeof(buf));
  radio.startReceive();
  if (state != RADIOLIB_ERR_NONE) {
    return;
  }

  ExtraReading reading;
  if (decode_extra(buf, sizeof(buf), extra_profiles_[profile_ - 1].protocols, reading)) {
    this->publish_extra_(reading, rssi);
  }
}

void BresserWeatherHub::publish_extra_(const ExtraReading &r, float rssi) {
  ESP_LOGD(TAG, "RX id=0x%08X model=%s rssi=%.1f batt_ok=%d", (unsigned) r.id, r.model, rssi, r.battery_ok);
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
  this->publish_sensor_(r.id, FIELD_RSSI, rssi);
  this->publish_sensor_(r.id, FIELD_BATTERY_OK, r.battery_ok ? 1.0f : 0.0f);
}

// Fields shared by weather stations, thermo-/hygrometers and pool thermometers.
void BresserWeatherHub::publish_weather_(const WeatherSensor::Sensor &s) {
  if (s.w.temp_ok) {
    ESP_LOGD(TAG, "  temp=%.1f°C", s.w.temp_c);
    this->publish_sensor_(s.sensor_id, FIELD_TEMPERATURE, s.w.temp_c);
  }
  if (s.w.humidity_ok) {
    ESP_LOGD(TAG, "  humidity=%u%%", s.w.humidity);
    this->publish_sensor_(s.sensor_id, FIELD_HUMIDITY, (float) s.w.humidity);
  }
  if (s.w.wind_ok) {
    ESP_LOGD(TAG, "  wind avg=%.1f gust=%.1f dir=%.0f",
             s.w.wind_avg_meter_sec, s.w.wind_gust_meter_sec, s.w.wind_direction_deg);
    this->publish_sensor_(s.sensor_id, FIELD_WIND_SPEED, s.w.wind_avg_meter_sec);
    this->publish_sensor_(s.sensor_id, FIELD_WIND_GUST, s.w.wind_gust_meter_sec);
    this->publish_sensor_(s.sensor_id, FIELD_WIND_DIRECTION, s.w.wind_direction_deg);
  }
  if (s.w.rain_ok) {
    ESP_LOGD(TAG, "  rain=%.1fmm", s.w.rain_mm);
    this->publish_sensor_(s.sensor_id, FIELD_RAIN, s.w.rain_mm);
  }
  if (s.w.uv_ok) {
    this->publish_sensor_(s.sensor_id, FIELD_UV, s.w.uv);
  }
  if (s.w.light_ok) {
    this->publish_sensor_(s.sensor_id, FIELD_LIGHT, s.w.light_lux);
  }
  if (s.w.tglobe_ok) {
    this->publish_sensor_(s.sensor_id, FIELD_GLOBE_TEMPERATURE, s.w.tglobe_c);
  }
}

void BresserWeatherHub::process_decoded_() {
  for (size_t i = 0; i < ws_.sensor.size(); i++) {
    auto &s = ws_.sensor[i];
    if (!s.valid) {
      continue;
    }

    ESP_LOGD(TAG, "RX id=0x%08X type=%u chan=%u dec=%u rssi=%.1f batt_ok=%d",
             s.sensor_id, s.s_type, s.chan, s.decoder, s.rssi, s.battery_ok);

    // s.w, s.soil, s.pm, ... share memory: read only the member that belongs
    // to the sensor type. Type numbers overlap between decoders (9 is both a
    // rain gauge and a lightning sensor), so check the decoder as well.
    if (s.decoder == DECODER_LIGHTNING) {
      ESP_LOGD(TAG, "  lightning count=%u distance=%ukm", s.lgt.strike_count, s.lgt.distance_km);
      this->publish_sensor_(s.sensor_id, FIELD_LIGHTNING_COUNT, s.lgt.strike_count);
      this->publish_sensor_(s.sensor_id, FIELD_LIGHTNING_DISTANCE, s.lgt.distance_km);
    } else if (s.decoder == DECODER_LEAKAGE) {
      ESP_LOGD(TAG, "  leak=%d", s.leak.alarm);
      this->publish_sensor_(s.sensor_id, FIELD_LEAK, s.leak.alarm ? 1.0f : 0.0f);
    } else {
      switch (s.s_type) {
        case SENSOR_TYPE_WEATHER0:  // 5-in-1, professional rain gauge
        case SENSOR_TYPE_WEATHER1:  // 6-in-1, 7-in-1
        case SENSOR_TYPE_WEATHER3:  // 3-in-1
        case SENSOR_TYPE_WEATHER8:  // 8-in-1
          this->publish_weather_(s);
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
            this->publish_sensor_(s.sensor_id, FIELD_TEMPERATURE, s.soil.temp_c);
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

    this->publish_sensor_(s.sensor_id, FIELD_RSSI, s.rssi);
    this->publish_sensor_(s.sensor_id, FIELD_BATTERY_OK, s.battery_ok ? 1.0f : 0.0f);

    s.valid = false;
  }
}

void BresserWeatherHub::publish_sensor_(uint32_t sensor_id, BresserField field, float value) {
#ifdef USE_SENSOR
  for (auto &b : bindings_) {
    if (b.sensor_id == sensor_id && b.field == field && b.target != nullptr) {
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
  for (const auto &p : extra_profiles_) {
    ESP_LOGCONFIG(TAG, "  Extra protocols at %.3f kbps:%s%s%s, listening %u ms at a time", p.bit_rate,
                  (p.protocols & EXTRA_FINEOFFSET) ? " fineoffset" : "",
                  (p.protocols & EXTRA_LACROSSE_TX29) ? " lacrosse_tx29" : "",
                  (p.protocols & EXTRA_LACROSSE_TX35) ? " lacrosse_tx35" : "", (unsigned) extra_listen_ms_);
  }
#ifdef USE_SENSOR
  ESP_LOGCONFIG(TAG, "  Registered sensor bindings: %u", (unsigned) bindings_.size());
#endif
}

}  // namespace bresser_weather
}  // namespace esphome

#endif  // USE_ARDUINO
