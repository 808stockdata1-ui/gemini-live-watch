#include <Arduino.h>
#include <WiFi.h>
#include <WiFiMulti.h>
#include <Wire.h>

#include "audio/audio_engine.h"
#include "board_config.h"
#include "gemini/gemini_live_client.h"
#include "hardware/pmu_axp2101.h"
#include "hardware/touch_ft3168.h"
#include "secrets.h"
#include "ui/watch_ui.h"

namespace {
WiFiMulti gWifiMulti;
WatchUI gUi;
TouchFT3168 gTouch;
PmuAXP2101 gPmu;
AudioEngine gAudio;
GeminiLiveClient gGemini;

WatchUiModel gUiModel;
MicChunk* gTxMicChunk = nullptr;  // Allocated in PSRAM

bool gWasTouchPressed = false;
UiButtonHit gActiveTouchHit = UiButtonHit::NONE;
bool gWasBootPressed = false;

bool gModelStreamingAudio = false;
uint32_t gLastWifiCheckMs = 0;
uint32_t gLastPmuReadMs = 0;
uint32_t gLastUiDrawMs = 0;

// Manual Wi-Fi switch state (-1 = AUTO via WiFiMulti across all saved networks)
int gManualWifiIndex = -1;
uint32_t gManualWifiStartMs = 0;

String normalizeSsidForCompare(const char* raw) {
  String s = raw ? raw : "";
  // Treat iOS curly apostrophe (UTF-8 E2 80 99) and ASCII ' as identical
  s.replace("\xE2\x80\x99", "'");
  return s;
}

void rebuildWifiMulti(int onlyIndex) {
  gWifiMulti.APlistClean();
  if (onlyIndex >= 0 && onlyIndex < static_cast<int>(WIFI_NETWORK_COUNT)) {
    const String targetNorm = normalizeSsidForCompare(WIFI_NETWORKS[onlyIndex].ssid);
    for (size_t i = 0; i < WIFI_NETWORK_COUNT; ++i) {
      if (WIFI_NETWORKS[i].ssid && WIFI_NETWORKS[i].ssid[0] != '\0' &&
          normalizeSsidForCompare(WIFI_NETWORKS[i].ssid) == targetNorm) {
        gWifiMulti.addAP(WIFI_NETWORKS[i].ssid, WIFI_NETWORKS[i].password);
      }
    }
  } else {
    for (size_t i = 0; i < WIFI_NETWORK_COUNT; ++i) {
      if (WIFI_NETWORKS[i].ssid && WIFI_NETWORKS[i].ssid[0] != '\0') {
        gWifiMulti.addAP(WIFI_NETWORKS[i].ssid, WIFI_NETWORKS[i].password);
      }
    }
  }
}

void switchToNextWifiNetwork() {
  if (WIFI_NETWORK_COUNT <= 1) {
    gUiModel.statusNote = "Add Home Wi-Fi in secrets.h to switch";
    return;
  }

  // Find current logical network name so we jump to a DIFFERENT network
  const String curNorm =
      (WiFi.status() == WL_CONNECTED)
          ? normalizeSsidForCompare(WiFi.SSID().c_str())
          : ((gManualWifiIndex >= 0 &&
              gManualWifiIndex < static_cast<int>(WIFI_NETWORK_COUNT))
                 ? normalizeSsidForCompare(WIFI_NETWORKS[gManualWifiIndex].ssid)
                 : "");

  int startIdx = (gManualWifiIndex >= 0) ? (gManualWifiIndex + 1) : 0;
  int nextIdx = -1;
  for (size_t step = 0; step < WIFI_NETWORK_COUNT; ++step) {
    const int idx = (startIdx + static_cast<int>(step)) % static_cast<int>(WIFI_NETWORK_COUNT);
    if (!WIFI_NETWORKS[idx].ssid || WIFI_NETWORKS[idx].ssid[0] == '\0') continue;
    if (normalizeSsidForCompare(WIFI_NETWORKS[idx].ssid) != curNorm) {
      nextIdx = idx;
      break;
    }
  }

  if (nextIdx < 0) {
    gUiModel.statusNote = "Only 1 Wi-Fi configured in secrets.h";
    return;
  }

  gAudio.setMicStreaming(false);
  gAudio.clearPlayback();
  gGemini.disconnect(false);
  WiFi.disconnect(true, false);

  gManualWifiIndex = nextIdx;
  gManualWifiStartMs = millis();
  gUiModel.wifiConnected = false;
  gUiModel.wifiSsid = WIFI_NETWORKS[nextIdx].ssid;
  gUiModel.state = WatchUiState::WIFI_CONNECTING;
  gUiModel.statusNote = String("Switching to ") + WIFI_NETWORKS[nextIdx].ssid + "...";
  Serial.printf("[WiFi] Switching to %s\n", WIFI_NETWORKS[nextIdx].ssid);

  rebuildWifiMulti(nextIdx);
  gLastWifiCheckMs = 0;  // Trigger immediate connect attempt
}

void startListening() {
  if (!gGemini.isReady()) {
    gUiModel.state = WatchUiState::SESSION_CONNECTING;
    gUiModel.statusNote = "Connecting to Gemini Live...";
    gGemini.startNewSession();
    return;
  }

  // Instant barge-in if Gemini is currently speaking
  if (gUiModel.state == WatchUiState::SPEAKING || gAudio.isPlaying()) {
    gAudio.clearPlayback();
    gModelStreamingAudio = false;
  }

  gUiModel.userTranscript = "";
  gUiModel.state = WatchUiState::LISTENING;
  gAudio.clearMicQueue();
  gAudio.setMicStreaming(true);
  Serial.println("[Watch] Mic streaming ON");
}

void stopListeningAndSendTurn() {
  if (gAudio.isMicStreaming()) {
    gAudio.setMicStreaming(false);
    gGemini.sendAudioStop();
    Serial.println("[Watch] Mic streaming OFF -> audio stop sent");
  }
  if (gUiModel.state == WatchUiState::LISTENING) {
    gUiModel.state = WatchUiState::THINKING;
  }
}

void handleOrbTapOrPress(bool isPressEdge) {
  if (gUiModel.state == WatchUiState::ERROR) {
    if (isPressEdge) {
      gUiModel.state = WatchUiState::SESSION_CONNECTING;
      gUiModel.statusNote = "Reconnecting...";
      gGemini.startNewSession();
    }
    return;
  }

  if (gUiModel.talkMode == TalkMode::HOLD_TO_TALK) {
    if (isPressEdge) {
      startListening();
    } else {
      stopListeningAndSendTurn();
    }
    return;
  }

  // TAP_TO_TALK mode (act on press edge)
  if (!isPressEdge) return;

  if (gUiModel.state == WatchUiState::LISTENING) {
    stopListeningAndSendTurn();
  } else if (gUiModel.state == WatchUiState::SPEAKING) {
    // Barge-in: flush speaker immediately and start listening
    startListening();
  } else if (gUiModel.state == WatchUiState::READY ||
             gUiModel.state == WatchUiState::THINKING) {
    startListening();
  }
}

void cycleVolume() {
  int nextVol = 80;
  if (gAudio.getVolume() < 70) {
    nextVol = 80;
  } else if (gAudio.getVolume() < 90) {
    nextVol = 95;
  } else {
    nextVol = 60;
  }
  gAudio.setVolume(nextVol);
  gUiModel.volumePercent = nextVol;
  Serial.printf("[Watch] Volume set to %d%%\n", nextVol);
}

void setupGeminiCallbacks() {
  gGemini.onConnected([]() {
    gUiModel.state = WatchUiState::READY;
    gUiModel.statusNote = "";
  });

  gGemini.onModelAudioStart([]() {
    gModelStreamingAudio = true;
    // Pause mic streaming while speaker plays so watch speaker cannot trigger echo barge-in
    if (gAudio.isMicStreaming()) {
      gAudio.setMicStreaming(false);
    }
    gUiModel.state = WatchUiState::SPEAKING;
  });

  gGemini.onAudioOutput([](const int16_t* pcm24k, size_t sampleCount) {
    gAudio.enqueuePlaybackPcm24k(pcm24k, sampleCount);
  });

  gGemini.onModelAudioStop([]() {
    gModelStreamingAudio = false;
  });

  gGemini.onModelTurnIdle([]() {
    gModelStreamingAudio = false;
    if (!gAudio.isPlaying() && !gAudio.isMicStreaming()) {
      gUiModel.state = WatchUiState::READY;
    }
  });

  gGemini.onInterrupted([]() {
    gModelStreamingAudio = false;
    gAudio.clearPlayback();
  });

  gGemini.onTranscript([](bool isUser, const char* text, bool isNewTurn) {
    if (isUser) {
      if (isNewTurn) {
        gUiModel.userTranscript = "";
      } else {
        gUiModel.userTranscript += text;
      }
    } else {
      if (isNewTurn) {
        gUiModel.modelTranscript = "";
      } else {
        gUiModel.modelTranscript += text;
      }
    }
  });

  gGemini.onError([](const char* msg) {
    gAudio.setMicStreaming(false);
    gModelStreamingAudio = false;
    gUiModel.state = WatchUiState::ERROR;
    gUiModel.statusNote = msg ? msg : "Gemini error";
  });
}

void pollWifi() {
  const uint32_t now = millis();
  if (now - gLastWifiCheckMs < 1500) return;
  gLastWifiCheckMs = now;

  if (WiFi.status() == WL_CONNECTED) {
    if (!gUiModel.wifiConnected) {
      gUiModel.wifiConnected = true;
      gUiModel.wifiSsid = WiFi.SSID();
      Serial.printf("[WiFi] Connected to %s (%s)\n",
                    gUiModel.wifiSsid.c_str(), WiFi.localIP().toString().c_str());

      gUiModel.state = WatchUiState::SESSION_CONNECTING;
      gUiModel.statusNote = "Connecting to Gemini Live...";
      gGemini.startNewSession();
    }
    return;
  }

  // If a manual target network wasn't found within 12s, fall back to AUTO across all saved networks
  if (gManualWifiIndex >= 0 && (now - gManualWifiStartMs) > 12000) {
    Serial.println("[WiFi] Target network unavailable; returning to auto-roam");
    gManualWifiIndex = -1;
    rebuildWifiMulti(-1);
  }

  // Not connected: scan & join saved network(s)
  if (gUiModel.wifiConnected) {
    Serial.println("[WiFi] Connection lost; searching saved networks...");
    gUiModel.wifiConnected = false;
    gAudio.setMicStreaming(false);
    gGemini.disconnect(false);
    if (gManualWifiIndex >= 0) {
      gManualWifiIndex = -1;
      rebuildWifiMulti(-1);
    }
  }
  gUiModel.state = WatchUiState::WIFI_CONNECTING;
  if (gManualWifiIndex >= 0 && gManualWifiIndex < static_cast<int>(WIFI_NETWORK_COUNT)) {
    gUiModel.statusNote = String("Joining ") + WIFI_NETWORKS[gManualWifiIndex].ssid + "...";
  } else {
    gUiModel.statusNote = "Joining Home Wi-Fi or Phone Hotspot...";
  }
  gWifiMulti.run(4000);
}

void pollInputs() {
  // 1. Capacitive touchscreen (FT3168)
  const TouchPoint pt = gTouch.read();
  if (pt.pressed && !gWasTouchPressed) {
    gWasTouchPressed = true;
    gActiveTouchHit = gUi.hitTest(pt.x, pt.y);

    switch (gActiveTouchHit) {
      case UiButtonHit::WIFI_BAR:
        switchToNextWifiNetwork();
        break;
      case UiButtonHit::ORB:
        handleOrbTapOrPress(true);
        break;
      case UiButtonHit::MODE_BTN:
        gUiModel.talkMode = (gUiModel.talkMode == TalkMode::TAP_TO_TALK)
                                ? TalkMode::HOLD_TO_TALK
                                : TalkMode::TAP_TO_TALK;
        if (gAudio.isMicStreaming()) {
          stopListeningAndSendTurn();
        }
        Serial.printf("[Watch] Talk mode -> %s\n",
                      gUiModel.talkMode == TalkMode::HOLD_TO_TALK ? "HOLD" : "TAP");
        break;
      case UiButtonHit::VOL_BTN:
        cycleVolume();
        break;
      case UiButtonHit::NEW_SESSION_BTN:
        gAudio.setMicStreaming(false);
        gAudio.clearPlayback();
        gUiModel.userTranscript = "";
        gUiModel.modelTranscript = "";
        gUiModel.state = WatchUiState::SESSION_CONNECTING;
        gUiModel.statusNote = "Starting fresh chat...";
        gGemini.startNewSession();
        break;
      case UiButtonHit::NONE:
        break;
    }
  } else if (!pt.pressed && gWasTouchPressed) {
    gWasTouchPressed = false;
    if (gActiveTouchHit == UiButtonHit::ORB) {
      handleOrbTapOrPress(false);
    }
    gActiveTouchHit = UiButtonHit::NONE;
  }

  // 2. Physical side BOOT button (GPIO 0, active LOW)
  const bool bootPressed = (digitalRead(BTN_BOOT_PIN) == LOW);
  if (bootPressed && !gWasBootPressed) {
    gWasBootPressed = true;
    handleOrbTapOrPress(true);
  } else if (!bootPressed && gWasBootPressed) {
    gWasBootPressed = false;
    handleOrbTapOrPress(false);
  }
}

void pumpMicToGemini() {
  if (!gAudio.isMicStreaming() || !gGemini.isReady() || !gTxMicChunk) return;

  // Send up to 2 buffered 100 ms chunks per loop tick
  for (int i = 0; i < 2; ++i) {
    if (!gAudio.popMicChunk(gTxMicChunk, 0)) break;
    gGemini.sendAudioPcm16k(gTxMicChunk->pcm, gTxMicChunk->sampleCount);
  }
}

void updatePlaybackState() {
  if (gUiModel.state == WatchUiState::SPEAKING && !gModelStreamingAudio && !gAudio.isPlaying()) {
    gUiModel.state = WatchUiState::READY;
  }
}

void pollBattery() {
  const uint32_t now = millis();
  if (now - gLastPmuReadMs < 5000) return;
  gLastPmuReadMs = now;
  gUiModel.batteryPercent = gPmu.getBatteryPercent();
  gUiModel.charging = gPmu.isCharging();
}
}  // namespace

void setup() {
  Serial.begin(115200);
  delay(250);
  Serial.println("\n=== Gemini Live Watch (Waveshare ESP32-S3-Touch-AMOLED-2.06) ===");

  pinMode(BTN_BOOT_PIN, INPUT_PULLUP);

  // Shared I2C bus for FT3168 touch, AXP2101 PMU, and ES8311 audio codec
  Wire.begin(IIC_SDA, IIC_SCL);
  Wire.setClock(400000);

  // 1. Initialize AMOLED display immediately so user sees startup progress
  gUi.begin();
  gUiModel.state = WatchUiState::WIFI_CONNECTING;
  gUiModel.statusNote = "Booting hardware...";
  gUi.render(gUiModel);

  // 2. Touch & PMU
  if (gTouch.begin(TP_I2C_ADDR, TP_RESET, TP_INT)) {
    Serial.println("[Touch] FT3168 ready");
  } else {
    Serial.println("[Touch] FT3168 not detected (BOOT button still works)");
  }

  if (gPmu.begin(IIC_SDA, IIC_SCL)) {
    gUiModel.batteryPercent = gPmu.getBatteryPercent();
    gUiModel.charging = gPmu.isCharging();
    Serial.printf("[PMU] AXP2101 ready (bat=%d%%, chg=%d)\n",
                  gUiModel.batteryPercent, gUiModel.charging);
  }

  // 3. Audio codec + full-duplex I2S tasks on Core 1
  if (!gAudio.begin()) {
    gUiModel.state = WatchUiState::ERROR;
    gUiModel.statusNote = "Audio ES8311 init failed";
    gUi.render(gUiModel);
  }
  gUiModel.volumePercent = gAudio.getVolume();

  gTxMicChunk = static_cast<MicChunk*>(ps_malloc(sizeof(MicChunk)));

  // 4. Configure Gemini Live Interactions client (v1beta, gemini-live-1)
  gGemini.begin(GEMINI_API_KEY, GEMINI_LIVE_MODEL, GEMINI_LIVE_VOICE,
                GEMINI_LIVE_LANG, GEMINI_SYSTEM_INSTRUCTION);
  setupGeminiCallbacks();

  // 5. Register all Wi-Fi networks (Home Wi-Fi + Phone Hotspot)
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);  // Disable modem sleep for low-latency WebSocket audio
  for (size_t i = 0; i < WIFI_NETWORK_COUNT; ++i) {
    if (WIFI_NETWORKS[i].ssid && WIFI_NETWORKS[i].ssid[0] != '\0') {
      gWifiMulti.addAP(WIFI_NETWORKS[i].ssid, WIFI_NETWORKS[i].password);
      Serial.printf("[WiFi] Added AP: %s\n", WIFI_NETWORKS[i].ssid);
    }
  }

  gUiModel.statusNote = "Connecting to Wi-Fi...";
  gUi.render(gUiModel);
}

void loop() {
  pollWifi();
  gGemini.loop();
  pollInputs();
  pumpMicToGemini();
  updatePlaybackState();
  pollBattery();

  // Smooth ~25 FPS AMOLED refresh
  const uint32_t now = millis();
  if (now - gLastUiDrawMs >= 40) {
    gLastUiDrawMs = now;
    if (gUiModel.state == WatchUiState::LISTENING) {
      gUiModel.audioLevel = gAudio.getMicLevel();
    } else if (gUiModel.state == WatchUiState::SPEAKING) {
      gUiModel.audioLevel = gAudio.getSpeakerLevel();
    } else {
      gUiModel.audioLevel = 0.0f;
    }
    gUi.render(gUiModel);
  }

  delay(2);
}
