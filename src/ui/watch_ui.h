#pragma once

#include <Arduino.h>

enum class WatchUiState {
  WIFI_CONNECTING,
  SESSION_CONNECTING,
  READY,
  LISTENING,
  THINKING,
  SPEAKING,
  ERROR
};

enum class TalkMode {
  TAP_TO_TALK,
  HOLD_TO_TALK
};

enum class UiButtonHit {
  NONE,
  WIFI_BAR,
  ORB,
  MODE_BTN,
  VOL_BTN,
  NEW_SESSION_BTN
};

struct WatchUiModel {
  WatchUiState state = WatchUiState::WIFI_CONNECTING;
  TalkMode talkMode = TalkMode::TAP_TO_TALK;
  String wifiSsid = "Connecting...";
  bool wifiConnected = false;
  int batteryPercent = -1;
  bool charging = false;
  int volumePercent = 80;
  float audioLevel = 0.0f;  // 0.0 .. 1.0
  String userTranscript;
  String modelTranscript;
  String statusNote;
};

class WatchUI {
 public:
  bool begin();
  void render(const WatchUiModel& model);
  UiButtonHit hitTest(int16_t x, int16_t y) const;

 private:
  void drawTopBar(const WatchUiModel& model);
  void drawOrb(const WatchUiModel& model);
  void drawCaptionCard(const WatchUiModel& model);
  void drawBottomBar(const WatchUiModel& model);
  void drawWrappedText(const String& text,
                       int16_t x,
                       int16_t y,
                       int16_t maxWidth,
                       int maxLines,
                       uint16_t color,
                       uint8_t textSize);

  uint32_t frameCount_ = 0;
};
