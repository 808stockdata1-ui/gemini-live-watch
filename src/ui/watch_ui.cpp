#include "watch_ui.h"

#include <Arduino_GFX_Library.h>
#include <math.h>

#include "board_config.h"

namespace {
// Hardware QSPI bus + CO5300 AMOLED panel (410x502, col_offset1 = 22)
Arduino_DataBus* gBus = nullptr;
Arduino_GFX* gPanel = nullptr;
Arduino_Canvas* gCanvas = nullptr;

// RGB565 dark AMOLED palette
constexpr uint16_t kColBg        = 0x0000;  // True AMOLED black
constexpr uint16_t kColCard      = 0x10A3;  // Deep slate card
constexpr uint16_t kColCardEdge  = 0x2967;  // Subtle border
constexpr uint16_t kColBtnBg     = 0x18E5;  // Pill button background
constexpr uint16_t kColBtnActive = 0x2A78;  // Active pill highlight
constexpr uint16_t kColTextMain  = 0xFFFF;  // Pure white
constexpr uint16_t kColTextMuted = 0x9CF3;  // Soft gray
constexpr uint16_t kColGeminiBlu = 0x3C7F;  // Gemini blue
constexpr uint16_t kColCyan      = 0x07FF;  // Listening cyan
constexpr uint16_t kColViolet    = 0xB39F;  // Speaking violet
constexpr uint16_t kColAmber     = 0xFD60;  // Connecting amber
constexpr uint16_t kColGreen     = 0x274A;  // Online / charging green
constexpr uint16_t kColRed       = 0xF9A6;  // Error coral

// Layout coordinates (410 x 502)
constexpr int16_t kOrbCx = 205;
constexpr int16_t kOrbCy = 168;
constexpr int16_t kOrbHitR = 88;

constexpr int16_t kBtnY = 434;
constexpr int16_t kBtnH = 48;
constexpr int16_t kBtn1X = 18;
constexpr int16_t kBtn1W = 122;
constexpr int16_t kBtn2X = 148;
constexpr int16_t kBtn2W = 114;
constexpr int16_t kBtn3X = 270;
constexpr int16_t kBtn3W = 122;

uint16_t dim565(uint16_t color, float factor) {
  const uint8_t r = static_cast<uint8_t>(((color >> 11) & 0x1F) * factor);
  const uint8_t g = static_cast<uint8_t>(((color >> 5) & 0x3F) * factor);
  const uint8_t b = static_cast<uint8_t>((color & 0x1F) * factor);
  return static_cast<uint16_t>((r << 11) | (g << 5) | b);
}

void drawCenteredText(Arduino_GFX* gfx,
                      const char* text,
                      int16_t cx,
                      int16_t y,
                      uint8_t size,
                      uint16_t color) {
  gfx->setTextSize(size);
  gfx->setTextColor(color);
  int16_t x1 = 0, y1 = 0;
  uint16_t w = 0, h = 0;
  gfx->getTextBounds(text, 0, 0, &x1, &y1, &w, &h);
  gfx->setCursor(cx - static_cast<int16_t>(w) / 2, y);
  gfx->print(text);
}
}  // namespace

bool WatchUI::begin() {
  gBus = new Arduino_ESP32QSPI(LCD_CS, LCD_SCLK, LCD_SDIO0, LCD_SDIO1, LCD_SDIO2, LCD_SDIO3);
  gPanel = new Arduino_CO5300(gBus, LCD_RESET, 0 /* rotation */,
                              LCD_WIDTH, LCD_HEIGHT,
                              LCD_COL_OFFSET1, LCD_ROW_OFFSET1,
                              LCD_COL_OFFSET2, LCD_ROW_OFFSET2);

  // Full-frame double buffer in 8 MB PSRAM (410 * 502 * 2 = 411 KB) -> zero flicker
  gCanvas = new Arduino_Canvas(LCD_WIDTH, LCD_HEIGHT, gPanel);
  if (!gCanvas->begin()) {
    Serial.println("[UI] Canvas/CO5300 begin() failed");
    return false;
  }

  static_cast<Arduino_CO5300*>(gPanel)->setBrightness(220);
  gCanvas->fillScreen(kColBg);
  gCanvas->flush();
  return true;
}

void WatchUI::render(const WatchUiModel& model) {
  if (!gCanvas) return;
  frameCount_++;

  gCanvas->fillScreen(kColBg);
  drawTopBar(model);
  drawOrb(model);
  drawCaptionCard(model);
  drawBottomBar(model);
  gCanvas->flush();
}

void WatchUI::drawTopBar(const WatchUiModel& model) {
  // Subtle rounded top status pill
  gCanvas->fillRoundRect(16, 12, LCD_WIDTH - 32, 38, 19, kColCard);

  // Wi-Fi status dot + SSID
  const uint16_t dotCol = model.wifiConnected ? kColGreen : kColAmber;
  gCanvas->fillCircle(34, 31, 5, dotCol);

  String ssidDisplay = model.wifiConnected ? model.wifiSsid : "Connecting Wi-Fi";
  if (ssidDisplay.length() > 16) {
    ssidDisplay = ssidDisplay.substring(0, 15) + ".";
  }
  gCanvas->setTextSize(2);
  gCanvas->setTextColor(kColTextMain);
  gCanvas->setCursor(48, 24);
  gCanvas->print(ssidDisplay);

  // Battery indicator (right side)
  String batStr;
  uint16_t batCol = kColTextMuted;
  if (model.batteryPercent >= 0) {
    batStr = String(model.batteryPercent) + "%";
    if (model.charging) {
      batStr = "+" + batStr;
      batCol = kColGreen;
    } else if (model.batteryPercent <= 20) {
      batCol = kColRed;
    } else {
      batCol = kColTextMain;
    }
  } else {
    batStr = "USB";
    batCol = kColCyan;
  }
  gCanvas->setTextColor(batCol);
  gCanvas->setCursor(LCD_WIDTH - 28 - static_cast<int16_t>(batStr.length()) * 12, 24);
  gCanvas->print(batStr);
}

void WatchUI::drawOrb(const WatchUiModel& model) {
  uint16_t primary = kColGeminiBlu;
  const char* label = "TAP TO TALK";

  switch (model.state) {
    case WatchUiState::WIFI_CONNECTING:
      primary = kColAmber;
      label = "CONNECTING WI-FI";
      break;
    case WatchUiState::SESSION_CONNECTING:
      primary = kColAmber;
      label = "LINKING GEMINI";
      break;
    case WatchUiState::READY:
      primary = kColGeminiBlu;
      label = (model.talkMode == TalkMode::HOLD_TO_TALK) ? "HOLD TO TALK" : "TAP TO TALK";
      break;
    case WatchUiState::LISTENING:
      primary = kColCyan;
      label = (model.talkMode == TalkMode::HOLD_TO_TALK) ? "LISTENING (RELEASE)" : "LISTENING...";
      break;
    case WatchUiState::THINKING:
      primary = kColViolet;
      label = "GEMINI THINKING";
      break;
    case WatchUiState::SPEAKING:
      primary = kColViolet;
      label = "TAP TO INTERRUPT";
      break;
    case WatchUiState::ERROR:
      primary = kColRed;
      label = "TAP TO RETRY";
      break;
  }

  const float phase = static_cast<float>(frameCount_) * 0.14f;
  const float breath = 0.5f + 0.5f * sinf(phase);
  const float reactive = (model.state == WatchUiState::LISTENING ||
                          model.state == WatchUiState::SPEAKING)
                             ? model.audioLevel
                             : breath * 0.25f;

  // Outer ambient halo rings
  const int16_t outerR = 68 + static_cast<int16_t>(reactive * 22.0f);
  const int16_t midR = 54 + static_cast<int16_t>(reactive * 12.0f);
  const int16_t coreR = 42 + static_cast<int16_t>(reactive * 6.0f);

  gCanvas->fillCircle(kOrbCx, kOrbCy, outerR, dim565(primary, 0.22f));
  gCanvas->drawCircle(kOrbCx, kOrbCy, outerR, dim565(primary, 0.45f));
  gCanvas->fillCircle(kOrbCx, kOrbCy, midR, dim565(primary, 0.55f));
  gCanvas->fillCircle(kOrbCx, kOrbCy, coreR, primary);

  // Inner specular highlight & Gemini 4-point star motif
  gCanvas->fillCircle(kOrbCx - 12, kOrbCy - 14, 10, dim565(kColTextMain, 0.35f));

  // Crisp 4-point sparkle in the center of the orb
  const int16_t s = 18 + static_cast<int16_t>(breath * 4.0f);
  gCanvas->fillTriangle(kOrbCx, kOrbCy - s, kOrbCx - 5, kOrbCy, kOrbCx + 5, kOrbCy, kColTextMain);
  gCanvas->fillTriangle(kOrbCx, kOrbCy + s, kOrbCx - 5, kOrbCy, kOrbCx + 5, kOrbCy, kColTextMain);
  gCanvas->fillTriangle(kOrbCx - s, kOrbCy, kOrbCx, kOrbCy - 5, kOrbCx, kOrbCy + 5, kColTextMain);
  gCanvas->fillTriangle(kOrbCx + s, kOrbCy, kOrbCx, kOrbCy - 5, kOrbCx, kOrbCy + 5, kColTextMain);

  // Rotating indicator dot when connecting or thinking
  if (model.state == WatchUiState::WIFI_CONNECTING ||
      model.state == WatchUiState::SESSION_CONNECTING ||
      model.state == WatchUiState::THINKING) {
    const float angle = static_cast<float>(frameCount_) * 0.22f;
    const int16_t dx = kOrbCx + static_cast<int16_t>(cosf(angle) * 76.0f);
    const int16_t dy = kOrbCy + static_cast<int16_t>(sinf(angle) * 76.0f);
    gCanvas->fillCircle(dx, dy, 6, kColTextMain);
  }

  // State caption directly beneath the orb
  drawCenteredText(gCanvas, label, kOrbCx, 264, 2, primary);
}

void WatchUI::drawCaptionCard(const WatchUiModel& model) {
  const int16_t cardX = 18;
  const int16_t cardY = 294;
  const int16_t cardW = LCD_WIDTH - 36;
  const int16_t cardH = 124;

  gCanvas->fillRoundRect(cardX, cardY, cardW, cardH, 20, kColCard);
  gCanvas->drawRoundRect(cardX, cardY, cardW, cardH, 20, kColCardEdge);

  if (!model.statusNote.isEmpty() && model.state == WatchUiState::ERROR) {
    drawWrappedText(model.statusNote, cardX + 14, cardY + 14, cardW - 28, 5, kColRed, 2);
    return;
  }

  if (!model.modelTranscript.isEmpty()) {
    gCanvas->setTextSize(1);
    gCanvas->setTextColor(kColViolet);
    gCanvas->setCursor(cardX + 14, cardY + 12);
    gCanvas->print("GEMINI");
    drawWrappedText(model.modelTranscript, cardX + 14, cardY + 26, cardW - 28, 4, kColTextMain, 2);
  } else if (!model.userTranscript.isEmpty()) {
    gCanvas->setTextSize(1);
    gCanvas->setTextColor(kColCyan);
    gCanvas->setCursor(cardX + 14, cardY + 12);
    gCanvas->print("YOU");
    drawWrappedText(model.userTranscript, cardX + 14, cardY + 26, cardW - 28, 4, kColTextMain, 2);
  } else {
    const String hint = model.statusNote.isEmpty()
                            ? "Gemini Live 1 ready. Tap the orb or press BOOT to talk."
                            : model.statusNote;
    drawWrappedText(hint, cardX + 14, cardY + 22, cardW - 28, 4, kColTextMuted, 2);
  }
}

void WatchUI::drawBottomBar(const WatchUiModel& model) {
  // Button 1: Tap vs Hold Mode
  const char* modeLbl = (model.talkMode == TalkMode::TAP_TO_TALK) ? "MODE:TAP" : "MODE:HLD";
  gCanvas->fillRoundRect(kBtn1X, kBtnY, kBtn1W, kBtnH, 16,
                         model.talkMode == TalkMode::HOLD_TO_TALK ? kColBtnActive : kColBtnBg);
  gCanvas->drawRoundRect(kBtn1X, kBtnY, kBtn1W, kBtnH, 16, kColCardEdge);
  drawCenteredText(gCanvas, modeLbl, kBtn1X + kBtn1W / 2, kBtnY + 16, 2, kColTextMain);

  // Button 2: Volume cycle
  String volLbl = "VOL " + String(model.volumePercent);
  gCanvas->fillRoundRect(kBtn2X, kBtnY, kBtn2W, kBtnH, 16, kColBtnBg);
  gCanvas->drawRoundRect(kBtn2X, kBtnY, kBtn2W, kBtnH, 16, kColCardEdge);
  drawCenteredText(gCanvas, volLbl.c_str(), kBtn2X + kBtn2W / 2, kBtnY + 16, 2, kColTextMain);

  // Button 3: New Chat / Reconnect
  gCanvas->fillRoundRect(kBtn3X, kBtnY, kBtn3W, kBtnH, 16, kColBtnBg);
  gCanvas->drawRoundRect(kBtn3X, kBtnY, kBtn3W, kBtnH, 16, kColCardEdge);
  drawCenteredText(gCanvas, "NEW CHAT", kBtn3X + kBtn3W / 2, kBtnY + 16, 2, kColCyan);
}

void WatchUI::drawWrappedText(const String& text,
                              int16_t x,
                              int16_t y,
                              int16_t maxWidth,
                              int maxLines,
                              uint16_t color,
                              uint8_t textSize) {
  if (text.isEmpty() || maxLines <= 0) return;
  const int charW = 6 * textSize;
  const int lineH = 10 * textSize + 2;
  const int maxChars = maxWidth / charW;
  if (maxChars <= 2) return;

  // Keep only the tail if text is long so live captions always show newest words
  const int maxTotal = maxChars * maxLines;
  String src = text;
  if (static_cast<int>(src.length()) > maxTotal) {
    src = "..." + src.substring(src.length() - (maxTotal - 3));
  }

  gCanvas->setTextSize(textSize);
  gCanvas->setTextColor(color);

  int line = 0;
  int idx = 0;
  const int len = src.length();
  while (idx < len && line < maxLines) {
    while (idx < len && src[idx] == ' ') idx++;
    if (idx >= len) break;

    int end = idx + maxChars;
    if (end >= len) {
      end = len;
    } else {
      int sp = src.lastIndexOf(' ', end);
      if (sp > idx) end = sp;
    }

    String seg = src.substring(idx, end);
    gCanvas->setCursor(x, y + line * lineH);
    gCanvas->print(seg);
    idx = end;
    line++;
  }
}

UiButtonHit WatchUI::hitTest(int16_t x, int16_t y) const {
  // Top status bar: tap to switch between saved Wi-Fi networks (Home <-> Hotspot)
  if (y >= 0 && y <= 60) {
    return UiButtonHit::WIFI_BAR;
  }

  // Bottom bar buttons
  if (y >= kBtnY - 8 && y <= kBtnY + kBtnH + 10) {
    if (x >= kBtn1X && x <= kBtn1X + kBtn1W) return UiButtonHit::MODE_BTN;
    if (x >= kBtn2X && x <= kBtn2X + kBtn2W) return UiButtonHit::VOL_BTN;
    if (x >= kBtn3X && x <= kBtn3X + kBtn3W) return UiButtonHit::NEW_SESSION_BTN;
  }

  // Center orb (generous touch target for a wrist watch)
  const int32_t dx = x - kOrbCx;
  const int32_t dy = y - kOrbCy;
  if (dx * dx + dy * dy <= static_cast<int32_t>(kOrbHitR) * kOrbHitR) {
    return UiButtonHit::ORB;
  }
  return UiButtonHit::NONE;
}
