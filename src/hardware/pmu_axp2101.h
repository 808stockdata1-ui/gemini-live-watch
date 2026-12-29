#pragma once

#include <Arduino.h>

class PmuAXP2101 {
 public:
  bool begin(int sdaPin, int sclPin);
  int getBatteryPercent();  // 0..100, or -1 if no battery connected
  bool isCharging();
  bool isUsbConnected();
  uint16_t getBatteryVoltageMv();

 private:
  bool initialized_ = false;
};
