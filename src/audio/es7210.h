#pragma once

#include <Arduino.h>

// Lightweight Arduino-ESP32 Wire driver for the ES7210 quad/dual-mic ADC
// used on Waveshare ESP32-S3-Touch-AMOLED-2.06 (SKU 31957).
// Configures ES7210 in I2S Slave mode (16-bit Philips stereo: MIC1=L, MIC2=R)
// sharing MCLK/BCLK/WS with ES8311 on I2S_DIN (GPIO 42).
class CodecES7210 {
 public:
  // gainStep: 0..14 (0=0dB, 6=18dB, 8=24dB, 9=27dB, 10=30dB, 14=37.5dB)
  bool begin(uint8_t i2cAddr7Bit = 0x40, uint8_t gainStep = 9);
  bool setGain(uint8_t gainStep);
  bool isInitialized() const { return initialized_; }

 private:
  bool writeReg(uint8_t reg, uint8_t val);
  bool readReg(uint8_t reg, uint8_t* val);
  bool updateBits(uint8_t reg, uint8_t mask, uint8_t data);

  uint8_t addr_ = 0x40;
  bool initialized_ = false;
};
