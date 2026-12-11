#pragma once
#include <cstdint>
struct spi_t {};
class SPIClass;
struct FakeSpi {
  spi_t* bus() {
    static spi_t s;
    return &s;
  }
  int8_t pinSS() { return -1; }
  void end() {}
  bool begin(int8_t, int8_t, int8_t, int8_t) { return true; }
};
inline FakeSpi SPI;
inline void spiDetachSCK(spi_t*) {}
inline void spiDetachMOSI(spi_t*) {}
inline bool spiAttachSCK(spi_t*, int8_t) { return true; }
inline bool spiAttachMOSI(spi_t*, int8_t) { return true; }
