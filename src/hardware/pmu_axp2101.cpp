#include "pmu_axp2101.h"

#include <Wire.h>
#include "XPowersLib.h"
#include "board_config.h"

namespace {
XPowersPMU gPmu;
}

bool PmuAXP2101::begin(int sdaPin, int sclPin) {
  if (!gPmu.begin(Wire, AXP2101_I2C_ADDR, sdaPin, sclPin)) {
    initialized_ = false;
    return false;
  }
  // Enable read-only ADC measurements without altering board rail or charge limits
  gPmu.enableBattDetection();
  gPmu.enableVbusVoltageMeasure();
  gPmu.enableBattVoltageMeasure();
  gPmu.enableSystemVoltageMeasure();
  initialized_ = true;
  return true;
}

int PmuAXP2101::getBatteryPercent() {
  if (!initialized_ || !gPmu.isBatteryConnect()) {
    return -1;
  }
  return gPmu.getBatteryPercent();
}

bool PmuAXP2101::isCharging() {
  if (!initialized_) return false;
  return gPmu.isCharging();
}

bool PmuAXP2101::isUsbConnected() {
  if (!initialized_) return false;
  return gPmu.isVbusIn();
}

uint16_t PmuAXP2101::getBatteryVoltageMv() {
  if (!initialized_ || !gPmu.isBatteryConnect()) return 0;
  return gPmu.getBattVoltage();
}
