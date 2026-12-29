#include "touch_ft3168.h"

#include <Wire.h>

namespace {
constexpr uint8_t kRegFingerNum = 0x02;
constexpr uint8_t kRegPowerMode = 0xA5;
constexpr uint8_t kRegDeviceId = 0xA0;
}  // namespace

bool TouchFT3168::begin(uint8_t addr, int8_t rstPin, int8_t intPin) {
  addr_ = addr;

  if (rstPin >= 0) {
    pinMode(rstPin, OUTPUT);
    digitalWrite(rstPin, HIGH);
    delay(2);
    digitalWrite(rstPin, LOW);
    delay(20);
    digitalWrite(rstPin, HIGH);
    delay(50);
  }
  if (intPin >= 0) {
    pinMode(intPin, INPUT_PULLUP);
  }

  // Probe device on I2C bus
  uint8_t chipId = 0;
  if (!readRegs(kRegDeviceId, &chipId, 1)) {
    initialized_ = false;
    return false;
  }

  // Put FT3168 in monitor power mode (matches Waveshare Arduino_FT3x68 init)
  writeReg(kRegPowerMode, 0x01);
  delay(20);

  initialized_ = true;
  return true;
}

TouchPoint TouchFT3168::read() {
  TouchPoint pt;
  if (!initialized_) return pt;

  uint8_t buf[5] = {0};
  if (!readRegs(kRegFingerNum, buf, sizeof(buf))) {
    return pt;
  }

  const uint8_t touches = buf[0] & 0x0F;
  if (touches > 0 && touches <= 2) {
    pt.pressed = true;
    pt.x = static_cast<int16_t>(((buf[1] & 0x0F) << 8) | buf[2]);
    pt.y = static_cast<int16_t>(((buf[3] & 0x0F) << 8) | buf[4]);
  }
  return pt;
}

bool TouchFT3168::writeReg(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(addr_);
  Wire.write(reg);
  Wire.write(val);
  return Wire.endTransmission() == 0;
}

bool TouchFT3168::readRegs(uint8_t reg, uint8_t* buf, size_t len) {
  Wire.beginTransmission(addr_);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) {
    return false;
  }
  const size_t got = Wire.requestFrom(static_cast<int>(addr_), static_cast<int>(len));
  if (got != len) {
    return false;
  }
  for (size_t i = 0; i < len; ++i) {
    buf[i] = static_cast<uint8_t>(Wire.read());
  }
  return true;
}
