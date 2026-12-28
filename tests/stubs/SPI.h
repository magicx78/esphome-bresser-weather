#pragma once
struct FakeSPI {
  void begin(int, int, int, int) {}
};
static FakeSPI SPI;
