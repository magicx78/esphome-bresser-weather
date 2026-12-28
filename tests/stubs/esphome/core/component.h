#pragma once
#include <Arduino.h>
namespace esphome {
namespace setup_priority { constexpr float HARDWARE = 800.0f; }
class Component {
 public:
  virtual void setup() {}
  virtual void loop() {}
  virtual void dump_config() {}
  virtual float get_setup_priority() const { return 0; }
  void mark_failed() { failed_ = true; }
  bool is_failed() const { return failed_; }
  void status_set_warning() {}
  void status_clear_warning() {}
 protected:
  bool failed_{false};
};
}  // namespace esphome
