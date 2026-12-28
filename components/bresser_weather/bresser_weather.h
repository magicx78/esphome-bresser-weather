#pragma once

#ifdef USE_ARDUINO

#include "esphome/core/component.h"
#include "esphome/core/defines.h"
#include "esphome/core/log.h"

#ifdef USE_SENSOR
#include "esphome/components/sensor/sensor.h"
#endif
#ifdef USE_BINARY_SENSOR
#include "esphome/components/binary_sensor/binary_sensor.h"
#endif

#include "extra_protocols.h"

#include <WeatherSensor.h>

#include <vector>

namespace esphome {
namespace bresser_weather {

enum BresserField : uint8_t {
  FIELD_TEMPERATURE = 0,
  FIELD_HUMIDITY,
  FIELD_WIND_SPEED,
  FIELD_WIND_GUST,
  FIELD_WIND_DIRECTION,
  FIELD_RAIN,
  FIELD_UV,
  FIELD_LIGHT,
  FIELD_RSSI,
  FIELD_BATTERY_OK,
  FIELD_GLOBE_TEMPERATURE,
  FIELD_SOIL_MOISTURE,
  FIELD_PM_1_0,
  FIELD_PM_2_5,
  FIELD_PM_10_0,
  FIELD_CO2,
  FIELD_FORMALDEHYDE,
  FIELD_VOC_LEVEL,
  FIELD_LIGHTNING_COUNT,
  FIELD_LIGHTNING_DISTANCE,
  // Binary sensors
  FIELD_BATTERY_LOW,
  FIELD_LEAK,
};

#ifdef USE_SENSOR
struct BresserSensorBinding {
  uint32_t sensor_id;
  BresserField field;
  sensor::Sensor *target;
};
#endif

#ifdef USE_BINARY_SENSOR
struct BresserBinarySensorBinding {
  uint32_t sensor_id;
  BresserField field;
  binary_sensor::BinarySensor *target;
};
#endif

/// Reception state of a transmitter that is used in the configuration.
struct BresserStation {
  uint32_t sensor_id;
  uint32_t last_seen_ms;
  bool online;
};

class BresserWeatherHub : public Component {
 public:
  void set_sck_pin(int pin) { sck_pin_ = pin; }
  void set_miso_pin(int pin) { miso_pin_ = pin; }
  void set_mosi_pin(int pin) { mosi_pin_ = pin; }
  void set_cs_pin(int pin) { cs_pin_ = pin; }
  /// Time without reception after which values become unknown, 0 = never.
  void set_timeout(uint32_t timeout_ms) { timeout_ms_ = timeout_ms; }
  void set_extra_protocols(uint8_t mask) { extra_protocols_ = mask; }
  void set_extra_listen_time(uint32_t ms) { extra_listen_ms_ = ms; }

#ifdef USE_SENSOR
  void register_sensor(uint32_t sensor_id, BresserField field, sensor::Sensor *target) {
    bindings_.push_back({sensor_id, field, target});
    this->add_station_(sensor_id);
  }
#endif
#ifdef USE_BINARY_SENSOR
  void register_binary_sensor(uint32_t sensor_id, BresserField field, binary_sensor::BinarySensor *target) {
    binary_bindings_.push_back({sensor_id, field, target});
    this->add_station_(sensor_id);
  }
#endif

  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::HARDWARE; }

 protected:
  void add_station_(uint32_t sensor_id);
  void mark_seen_(uint32_t sensor_id);
  void check_timeouts_();
  void check_radio_();
  /// Publish a value unless it is outside of what the hardware can measure.
  void publish_checked_(uint32_t sensor_id, BresserField field, float value, float min, float max);
  void publish_sensor_(uint32_t sensor_id, BresserField field, float value);
  void publish_binary_sensor_(uint32_t sensor_id, BresserField field, bool value);
  void process_decoded_();
  void publish_weather_(const WeatherSensor::Sensor &s);
  void publish_extra_(const ExtraReading &r, float rssi);
  void receive_();
  bool update_profile_();

  int sck_pin_{-1};
  int miso_pin_{-1};
  int mosi_pin_{-1};
  int cs_pin_{-1};

  WeatherSensor ws_;
  uint32_t timeout_ms_{0};
  uint32_t last_check_ms_{0};
  uint32_t last_packet_ms_{0};

  // Radio settings other than Bresser's. Profile 0 (Bresser) is not listed.
  struct RadioProfile {
    uint32_t bit_rate;
    uint8_t protocols;
  };
  std::vector<RadioProfile> extra_profiles_;
  ProfileScheduler scheduler_;
  uint8_t extra_protocols_{0};
  uint32_t extra_listen_ms_{8000};
  uint8_t profile_{0};
  bool switch_failed_{false};
  uint32_t last_switch_ms_{0};

  std::vector<BresserStation> stations_;
#ifdef USE_SENSOR
  std::vector<BresserSensorBinding> bindings_;
#endif
#ifdef USE_BINARY_SENSOR
  std::vector<BresserBinarySensorBinding> binary_bindings_;
#endif
};

}  // namespace bresser_weather
}  // namespace esphome

#endif  // USE_ARDUINO
