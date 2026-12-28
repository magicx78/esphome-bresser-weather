// Minimal Arduino stand-in, just enough to build the receiver on a PC.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
using std::isnan;
using std::max;
#define LOW 0
#define HIGH 1
#define log_v(...) do {} while (0)
#define log_d(...) do {} while (0)
#define log_i(...) do {} while (0)
#define log_w(...) do {} while (0)
#define log_e(...) do {} while (0)
class String : public std::string {
 public:
  using std::string::string;
};
extern uint32_t fake_millis;
extern int fake_dio1;
inline uint32_t millis() { return fake_millis; }
inline int digitalRead(int) { return fake_dio1; }
