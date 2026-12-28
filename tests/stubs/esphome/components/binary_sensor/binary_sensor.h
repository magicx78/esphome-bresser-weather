#pragma once
#include <vector>
namespace esphome { namespace binary_sensor {
struct BinarySensor {
  std::vector<bool> values;
  void publish_state(bool v) { values.push_back(v); }
};
}}
