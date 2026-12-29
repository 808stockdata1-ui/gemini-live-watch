#include "es7210.h"

#include <Wire.h>

namespace {
// ES7210 register addresses (Espressif esp_codec_dev es7210_reg.h)
constexpr uint8_t kRegReset       = 0x00;
constexpr uint8_t kRegClockOff    = 0x01;
constexpr uint8_t kRegMainClk     = 0x02;
constexpr uint8_t kRegPowerDown   = 0x06;
constexpr uint8_t kRegOsr         = 0x07;
constexpr uint8_t kRegModeConfig  = 0x08;
constexpr uint8_t kRegTimeCtrl0   = 0x09;
constexpr uint8_t kRegTimeCtrl1   = 0x0A;
constexpr uint8_t kRegSdpIface1   = 0x11;
constexpr uint8_t kRegSdpIface2   = 0x12;
constexpr uint8_t kRegAdc34Hpf2   = 0x20;
constexpr uint8_t kRegAdc34Hpf1   = 0x21;
constexpr uint8_t kRegAdc12Hpf1   = 0x22;
constexpr uint8_t kRegAdc12Hpf2   = 0x23;
constexpr uint8_t kRegAnalog      = 0x40;
constexpr uint8_t kRegMic12Bias   = 0x41;
constexpr uint8_t kRegMic34Bias   = 0x42;
constexpr uint8_t kRegMic1Gain    = 0x43;
constexpr uint8_t kRegMic2Gain    = 0x44;
constexpr uint8_t kRegMic3Gain    = 0x45;
constexpr uint8_t kRegMic4Gain    = 0x46;
constexpr uint8_t kRegMic1Power   = 0x47;
constexpr uint8_t kRegMic2Power   = 0x48;
constexpr uint8_t kRegMic3Power   = 0x49;
constexpr uint8_t kRegMic4Power   = 0x4A;
constexpr uint8_t kRegMic12Power  = 0x4B;
constexpr uint8_t kRegMic34Power  = 0x4C;
}  // namespace

bool CodecES7210::begin(uint8_t i2cAddr7Bit, uint8_t gainStep) {
  addr_ = i2cAddr7Bit;
  if (gainStep > 14) gainStep = 14;

  // Probe ES7210 on I2C bus
  Wire.beginTransmission(addr_);
  if (Wire.endTransmission() != 0) {
    initialized_ = false;
    return false;
  }

  // Exact initialization sequence from Espressif esp_codec_dev es7210.c
  // configured in Slave mode, 16-bit Philips I2S stereo (MIC1=L, MIC2=R)
  bool ok = true;
  ok &= writeReg(kRegReset, 0xFF);
  delay(10);
  ok &= writeReg(kRegReset, 0x41);
  ok &= writeReg(kRegClockOff, 0x3F);
  ok &= writeReg(kRegTimeCtrl0, 0x30);
  ok &= writeReg(kRegTimeCtrl1, 0x30);

  // Enable high-pass filters to remove DC offset / handling rumble
  ok &= writeReg(kRegAdc12Hpf2, 0x2A);
  ok &= writeReg(kRegAdc12Hpf1, 0x0A);
  ok &= writeReg(kRegAdc34Hpf2, 0x0A);
  ok &= writeReg(kRegAdc34Hpf1, 0x2A);

  // Slave mode (tracks ESP32-S3 MCLK/BCLK/WS directly)
  ok &= updateBits(kRegModeConfig, 0x01, 0x00);

  // Analog power (3.3V VDDA), 2.87V mic bias, OSR, DLL clock
  ok &= writeReg(kRegAnalog, 0x43);
  ok &= writeReg(kRegMic12Bias, 0x70);
  ok &= writeReg(kRegMic34Bias, 0x70);
  ok &= writeReg(kRegOsr, 0x20);
  ok &= writeReg(kRegMainClk, 0xC1);

  // 16-bit word length (0x60), standard Philips I2S format (0x00), non-TDM 2-ch stereo
  ok &= writeReg(kRegSdpIface1, 0x60);
  ok &= writeReg(kRegSdpIface2, 0x00);

  // Power up ADC1 + ADC2 (dual onboard microphones MIC1 & MIC2)
  ok &= writeReg(kRegClockOff, 0x34);  // 0x3F & ~0x0B -> enable ADC12 + MCLK/BCLK
  ok &= writeReg(kRegPowerDown, 0x00);
  ok &= writeReg(kRegAnalog, 0x43);
  ok &= writeReg(kRegMic1Power, 0x08);
  ok &= writeReg(kRegMic2Power, 0x08);
  ok &= writeReg(kRegMic3Power, 0xFF);
  ok &= writeReg(kRegMic4Power, 0xFF);
  ok &= writeReg(kRegMic12Power, 0x00);  // Power ON MIC1/MIC2 bias, ADC, PGA
  ok &= writeReg(kRegMic34Power, 0xFF);  // Keep unused channels powered down

  // Enable MIC1 & MIC2 PGA (bit 4) + gain
  ok &= writeReg(kRegMic1Gain, static_cast<uint8_t>(0x10 | gainStep));
  ok &= writeReg(kRegMic2Gain, static_cast<uint8_t>(0x10 | gainStep));
  ok &= writeReg(kRegMic3Gain, 0x00);
  ok &= writeReg(kRegMic4Gain, 0x00);

  // Start ES7210 state machine
  ok &= writeReg(kRegAnalog, 0x43);
  ok &= writeReg(kRegReset, 0x71);
  ok &= writeReg(kRegReset, 0x41);

  initialized_ = ok;
  return ok;
}

bool CodecES7210::setGain(uint8_t gainStep) {
  if (!initialized_) return false;
  if (gainStep > 14) gainStep = 14;
  bool ok = true;
  ok &= updateBits(kRegMic1Gain, 0x0F, gainStep);
  ok &= updateBits(kRegMic2Gain, 0x0F, gainStep);
  return ok;
}

bool CodecES7210::writeReg(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(addr_);
  Wire.write(reg);
  Wire.write(val);
  return Wire.endTransmission() == 0;
}

bool CodecES7210::readReg(uint8_t reg, uint8_t* val) {
  Wire.beginTransmission(addr_);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(static_cast<int>(addr_), 1) != 1) return false;
  *val = static_cast<uint8_t>(Wire.read());
  return true;
}

bool CodecES7210::updateBits(uint8_t reg, uint8_t mask, uint8_t data) {
  uint8_t cur = 0;
  if (!readReg(reg, &cur)) return false;
  cur = static_cast<uint8_t>((cur & ~mask) | (data & mask));
  return writeReg(reg, cur);
}
