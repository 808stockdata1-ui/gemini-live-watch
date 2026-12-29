#pragma once

#include <Arduino.h>

struct TouchPoint {
  bool pressed = false;
  int16_t x = 0;
  int16_t y = 0;
};

class TouchFT3168 {
 public:
  bool begin(uint8_t addr, int8_t rstPin, int8_t intPin);
  TouchPoint read();

 private:
  uint8_t addr_ = 0x38;
  bool initialized_ = false;
  bool writeReg(uint8_t reg, uint8_t val);
  bool readRegs(uint8_t reg, uint8_t* buf, size_t len);
};
