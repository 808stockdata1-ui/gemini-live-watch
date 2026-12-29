# Gemini Live Watch (`ESP32-S3-Touch-AMOLED-2.06`)

Standalone real-time voice chat with **Gemini Live (`gemini-live-1`)** running directly on the **Waveshare ESP32-S3-Touch-AMOLED-2.06** smartwatch over Wi-Fi (supporting both your Home Wi-Fi and Phone Hotspot automatically).

## Features

- **Gemini Live Interactions API (`v1beta`, `gemini-live-1`)**: Connects directly over TLS WebSocket (`WSS /v1beta/interactions/live`), streams 16 kHz PCM microphone audio in, plays native 24 kHz PCM voice responses out, and displays real-time captions on the AMOLED screen.
- **Home Wi-Fi + Phone Hotspot roaming**: Uses `WiFiMulti` so the watch automatically connects to your home Wi-Fi or your phone's hotspot when you're away from home.
- **Waveshare 2.06" (SKU 31957) Hardware Support**:
  - 410×502 QSPI AMOLED (`CO5300`) with PSRAM double-buffering (zero flicker)
  - `FT3168` (`0x38`) / `CST820B` (`0x15`) auto-detected capacitive touch + physical side `BOOT` button (`GPIO 0`)
  - `ES7210` (`0x40`) dual-microphone ADC array (`MIC1 + MIC2` on `I2S_DIN GPIO 42`) + `ES8311` (`0x18`) speaker DAC & power amp (`GPIO 46`)
  - `AXP2101` PMU battery percentage & charging status
- **Two Talk Modes + Instant Barge-In**:
  - **Tap-to-Talk (`MODE:TAP`)**: Tap the Gemini orb (or press `BOOT`) to speak; tap again to finish early or let Gemini's automatic voice-activity detection respond. Tap while Gemini is speaking to interrupt immediately.
  - **Hold-to-Talk (`MODE:HLD`)**: Press and hold the orb (or `BOOT`) like a walkie-talkie, then release to hear Gemini reply.

## Quick Start (Flash with PlatformIO)

### 1. Configure Wi-Fi & Gemini API Key

Copy `include/secrets.h.example` to `include/secrets.h`:

```bash
cp include/secrets.h.example include/secrets.h
```

Edit `include/secrets.h` and fill in:
- `GEMINI_API_KEY` — get a free or paid key from [Google AI Studio](https://aistudio.google.com/apikey)
- `WIFI_NETWORKS` — add your **Home Wi-Fi** and **Phone Hotspot** SSID/passwords

> **iPhone Hotspot Tip:** ESP32-S3 uses 2.4 GHz Wi-Fi. On iPhone, go to **Settings → Personal Hotspot** and enable **Maximize Compatibility** so your hotspot broadcasts on 2.4 GHz.

### 2. Build & Flash to Your Watch

Connect the Waveshare ESP32-S3-Touch-AMOLED-2.06 (SKU 31957) to your computer via USB-C.

**Option A — VS Code PlatformIO Extension:**
1. Open the `gemini-live-watch` folder in VS Code.
2. Click the **Upload** (`→`) button in the bottom PlatformIO toolbar.
3. Click **Serial Monitor** (115200 baud) to view connection logs.

**Option B — PlatformIO CLI:**
```bash
pio run -t upload
pio device monitor -b 115200
```

> **If flashing doesn't start automatically:** Hold the side **BOOT** button while plugging in USB-C (or tapping reset), then run `pio run -t upload` again.

## Controls on the Watch

| Control | Action |
| :--- | :--- |
| **Center Gemini Orb** (or side **BOOT** button) | Tap to talk / tap again to interrupt (in `TAP` mode), or hold while talking (in `HOLD` mode) |
| **`MODE:TAP` / `MODE:HLD`** | Switch between Tap-to-Talk and Hold-to-Talk |
| **`VOL 80`** | Cycle speaker volume (`60%` → `80%` → `95%`) |
| **`NEW CHAT`** | Start a fresh Gemini Live conversation |

## Pinout Reference (Waveshare ESP32-S3-Touch-AMOLED-2.06, SKU 31957)

- **AMOLED CO5300 (QSPI)**: `CS=12`, `SCLK=11`, `SDIO0..3=4,5,6,7`, `RST=8`, `col_offset1=22`
- **I2C Shared Bus**: `SDA=15`, `SCL=14` (`FT3168=0x38` / `CST820B=0x15`, `AXP2101=0x34`, `ES8311=0x18`, `ES7210=0x40`)
- **Touch**: `RST=9`, `INT=38`
- **Audio (I2S)**: `BCLK=41`, `WS=45`, `DOUT=40` (ES8311 speaker), `DIN=42` (ES7210 dual mics), `MCLK=16`, `PA_EN=46`
- **Side Button**: `BOOT=0`
