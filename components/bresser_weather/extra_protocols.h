#pragma once

// Decoders for non-Bresser 868 MHz FSK sensors, and the scheduler that shares
// one radio between them and Bresser. No Arduino or ESPHome dependencies, so
// tests/ can build this on the host.

#include <cmath>
#include <cstddef>
#include <cstdint>

namespace esphome {
namespace bresser_weather {

enum ExtraProtocol : uint8_t {
  EXTRA_FINEOFFSET = 1 << 0,     // Fine Offset / Ecowitt / Froggit, 17.24 kbps
  EXTRA_LACROSSE_TX29 = 1 << 1,  // LaCrosse IT+ TX29 family, 17.24 kbps
  EXTRA_LACROSSE_TX35 = 1 << 2,  // LaCrosse IT+ TX35 family, 9.58 kbps
};

// Bytes read after the 2D D4 sync word. Shorter messages are followed by noise.
static const size_t EXTRA_PACKET_SIZE = 32;

// NAN means "not transmitted by this sensor".
struct ExtraReading {
  // Family code in the top byte, device ID below, e.g. 0x80000A3B for a WS80.
  uint32_t id{0};
  const char *model{""};
  bool battery_ok{true};
  float temperature{NAN};
  float humidity{NAN};
  float wind_speed{NAN};
  float wind_gust{NAN};
  float wind_direction{NAN};
  float rain{NAN};
  float uv{NAN};
  float light{NAN};
  float soil_moisture{NAN};
};

/// Decode the bytes following the sync word. `protocols` is a mask of
/// ExtraProtocol values. Returns false unless a checksum matched.
bool decode_extra(const uint8_t *msg, size_t len, uint8_t protocols, ExtraReading &out);

/// Decides which radio profile to listen on. Profile 0 is Bresser.
///
/// Bresser stations transmit every ~12 s, so the safest time to listen
/// elsewhere is right after a Bresser packet. Leaving only after every second
/// packet keeps a second Bresser sensor from being hidden permanently.
class ProfileScheduler {
 public:
  void configure(uint8_t extra_profiles, uint32_t listen_ms, uint32_t now) {
    since_ = now;
    extra_profiles_ = extra_profiles;
    listen_ms_ = listen_ms;
  }
  void on_bresser_packet(uint32_t now);
  uint8_t update(uint32_t now);

  // Leave anyway after this long without two Bresser packets.
  static const uint32_t MAX_BRESSER_WAIT_MS = 30000;
  // Repeats of one transmission count once.
  static const uint32_t REPEAT_WINDOW_MS = 1000;

 protected:
  uint8_t extra_profiles_{0};
  uint8_t current_{0};
  uint8_t last_extra_{0};
  uint8_t packets_{0};
  uint32_t listen_ms_{8000};
  uint32_t since_{0};
  uint32_t last_packet_{0};
};

}  // namespace bresser_weather
}  // namespace esphome
