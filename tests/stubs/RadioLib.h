// Fake SX1276: readData() returns the frame placed in `frame`.
#pragma once
#include <Arduino.h>
#define RADIOLIB_ERR_NONE 0
#define RADIOLIB_ERR_RX_TIMEOUT (-6)
#define RADIOLIB_NC 0xFFFFFFFF
#define RADIOLIB_UNIT_KILO(x) ((x) * 1000)
#define RADIOLIB_UNIT_KILO_FLT(x) ((x) * 1000.0f)
#define RADIOLIB_SX127X_DIO1_PACK_FIFO_LEVEL 0
struct ConfigFSK_t {
  float frequency, bitRate, frequencyDeviation, receiverBandwidth;
  int power, preambleLength;
};
struct Module {
  Module(int, int, int, int) {}
};
struct SX1276 {
  SX1276(Module *) {}
  uint8_t frame[64]{};
  int begin_result{0};
  int begin_count{0};
  float level{-100.0f};
  void (*irq)(){nullptr};
  int beginFSK(const ConfigFSK_t &) { begin_count++; bit_rate = 8210; return begin_result; }
  uint32_t bit_rate{0};
  int packet_length{0};
  int switch_result{0};
  int setBitRate(uint32_t br) { bit_rate = br; return switch_result; }
  int fixedPacketLengthMode(int len) { packet_length = len; return 0; }
  int setCRC(bool) { return 0; }
  int setSyncWord(uint8_t *, int) { return 0; }
  void setFifoThreshold(int) {}
  int setDIOMapping(int, int) { return 0; }
  void setIrqAction(void (*f)()) { irq = f; }
  int startReceive() { return 0; }
  int readData(uint8_t *buf, size_t len) { memcpy(buf, frame, len); return 0; }
  float getRSSI(bool = true, bool = false) { return level; }
  void reset() {}
  void sleep() {}
  void standby() {}
};
