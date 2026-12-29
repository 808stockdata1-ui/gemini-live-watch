#include "audio_engine.h"

#include <ESP_I2S.h>
#include <math.h>
#include <string.h>

#include "board_config.h"
#include "es7210.h"

extern "C" {
#include "es8311.h"
}

namespace {
I2SClass gI2s;
CodecES7210 gEs7210;

float computeRmsNormalized(const int16_t* samples, size_t count) {
  if (count == 0) return 0.0f;
  double sumSq = 0.0;
  for (size_t i = 0; i < count; ++i) {
    const double s = static_cast<double>(samples[i]) / 32768.0;
    sumSq += s * s;
  }
  const float rms = static_cast<float>(sqrt(sumSq / static_cast<double>(count)));
  // Boost speech-range RMS so visual orb feels responsive
  const float boosted = rms * 4.5f;
  return boosted > 1.0f ? 1.0f : boosted;
}
}  // namespace

bool AudioEngine::begin() {
  // Allocate 256 KB playback ring buffer in PSRAM
  ringBuf_ = static_cast<int16_t*>(
      ps_malloc(kRingCapacitySamples * sizeof(int16_t)));
  if (!ringBuf_) {
    Serial.println("[Audio] Failed to allocate playback ring buffer in PSRAM");
    return false;
  }
  memset(ringBuf_, 0, kRingCapacitySamples * sizeof(int16_t));

  // Allocate mic chunk pool in PSRAM
  micPool_ = static_cast<MicChunk*>(ps_malloc(kMicPoolCount * sizeof(MicChunk)));
  if (!micPool_) {
    Serial.println("[Audio] Failed to allocate mic pool in PSRAM");
    return false;
  }
  micFreeQueue_ = xQueueCreate(kMicPoolCount, sizeof(MicChunk*));
  micReadyQueue_ = xQueueCreate(kMicPoolCount, sizeof(MicChunk*));
  for (size_t i = 0; i < kMicPoolCount; ++i) {
    MicChunk* ptr = &micPool_[i];
    xQueueSend(micFreeQueue_, &ptr, 0);
  }

  // Configure full-duplex I2S bus (shared MCLK/BCLK/WS for ES8311 TX and ES7210 RX)
  gI2s.setPins(I2S_BCLK_PIN, I2S_WS_PIN, I2S_DOUT_PIN, I2S_DIN_PIN, I2S_MCLK_PIN);
  if (!gI2s.begin(I2S_MODE_STD, AUDIO_I2S_RATE_HZ, I2S_DATA_BIT_WIDTH_16BIT,
                  I2S_SLOT_MODE_STEREO, I2S_STD_SLOT_BOTH)) {
    Serial.println("[Audio] Failed to initialize I2S bus");
    return false;
  }

  // Enable onboard speaker power amplifier
  pinMode(AUDIO_PA_PIN, OUTPUT);
  digitalWrite(AUDIO_PA_PIN, HIGH);

  // 1. Initialize ES8311 DAC codec for speaker output over shared I2C port 0
  es8311_handle_t handle = es8311_create(I2C_PORT_NUM, ES8311_ADDRRES_0);
  if (!handle) {
    Serial.println("[Audio] es8311_create failed");
    return false;
  }
  esHandle_ = handle;

  const es8311_clock_config_t clkCfg = {
      .mclk_inverted = false,
      .sclk_inverted = false,
      .mclk_from_mclk_pin = true,
      .mclk_frequency = AUDIO_I2S_RATE_HZ * 256,
      .sample_frequency = AUDIO_I2S_RATE_HZ,
  };

  if (es8311_init(handle, &clkCfg, ES8311_RESOLUTION_16, ES8311_RESOLUTION_16) != ESP_OK) {
    Serial.println("[Audio] es8311_init failed");
    return false;
  }
  es8311_sample_frequency_config(handle, clkCfg.mclk_frequency, clkCfg.sample_frequency);
  volume_ = AUDIO_DEFAULT_VOLUME;
  es8311_voice_volume_set(handle, volume_, nullptr);

  // 2. Initialize ES7210 dual-microphone ADC (Waveshare 2.06" SKU 31957 routes dual mics
  //    through ES7210 at 0x40 onto I2S_DIN GPIO 42). Falls back to ES8311 mic if absent.
  if (gEs7210.begin(ES7210_I2C_ADDR, AUDIO_ES7210_MIC_GAIN)) {
    Serial.printf("[Audio] ES7210 dual-mic ADC ready @ 0x%02X (MIC1+MIC2, gain step %d)\n",
                  ES7210_I2C_ADDR, AUDIO_ES7210_MIC_GAIN);
  } else {
    Serial.println("[Audio] ES7210 not detected; falling back to ES8311 analog mic");
    es8311_microphone_config(handle, false);
    es8311_microphone_gain_set(handle, static_cast<es8311_mic_gain_t>(AUDIO_DEFAULT_MIC_GAIN));
  }

  // Pin audio I/O tasks to Core 1 so Wi-Fi/TLS (Core 0) never starves I2S DMA
  xTaskCreatePinnedToCore(txTaskEntry, "audio_tx", 8192, this, 4, nullptr, 1);
  xTaskCreatePinnedToCore(rxTaskEntry, "audio_rx", 8192, this, 3, nullptr, 1);

  Serial.printf("[Audio] Audio engine ready @ %d Hz (mic->16kHz, spk=24kHz)\n",
                AUDIO_I2S_RATE_HZ);
  return true;
}

void AudioEngine::enqueuePlaybackPcm24k(const int16_t* samples, size_t sampleCount) {
  if (!ringBuf_ || !samples || sampleCount == 0) return;

  portENTER_CRITICAL(&ringMux_);
  size_t head = ringHead_;
  const size_t tail = ringTail_;
  for (size_t i = 0; i < sampleCount; ++i) {
    const size_t nextHead = (head + 1) % kRingCapacitySamples;
    if (nextHead == tail) {
      // Buffer full; drop oldest samples only if overflowed
      break;
    }
    ringBuf_[head] = samples[i];
    head = nextHead;
  }
  ringHead_ = head;
  portEXIT_CRITICAL(&ringMux_);
}

void AudioEngine::clearPlayback() {
  portENTER_CRITICAL(&ringMux_);
  ringTail_ = ringHead_;
  portEXIT_CRITICAL(&ringMux_);
  spkLevel_ = 0.0f;
}

size_t AudioEngine::playbackBufferedSamples() const {
  portENTER_CRITICAL(&ringMux_);
  const size_t head = ringHead_;
  const size_t tail = ringTail_;
  portEXIT_CRITICAL(&ringMux_);
  return (head >= tail) ? (head - tail) : (kRingCapacitySamples - tail + head);
}

bool AudioEngine::isPlaying() const {
  if (playbackBufferedSamples() > 0) return true;
  return (millis() - lastPlaybackMs_) < 180;
}

void AudioEngine::setMicStreaming(bool enabled) {
  micStreaming_ = enabled;
  if (!enabled) {
    clearMicQueue();
  }
}

bool AudioEngine::isMicStreaming() const { return micStreaming_; }

bool AudioEngine::popMicChunk(MicChunk* outChunk, TickType_t waitTicks) {
  if (!micReadyQueue_ || !outChunk) return false;
  MicChunk* ptr = nullptr;
  if (xQueueReceive(micReadyQueue_, &ptr, waitTicks) != pdTRUE || !ptr) {
    return false;
  }
  memcpy(outChunk, ptr, sizeof(MicChunk));
  xQueueSend(micFreeQueue_, &ptr, 0);
  return true;
}

void AudioEngine::clearMicQueue() {
  if (!micReadyQueue_) return;
  MicChunk* ptr = nullptr;
  while (xQueueReceive(micReadyQueue_, &ptr, 0) == pdTRUE) {
    if (ptr) xQueueSend(micFreeQueue_, &ptr, 0);
  }
}

void AudioEngine::setVolume(int percent) {
  if (percent < 0) percent = 0;
  if (percent > 100) percent = 100;
  volume_ = percent;
  if (esHandle_) {
    es8311_voice_volume_set(static_cast<es8311_handle_t>(esHandle_), volume_, nullptr);
  }
}

void AudioEngine::txTaskEntry(void* arg) {
  static_cast<AudioEngine*>(arg)->txTaskLoop();
}

void AudioEngine::rxTaskEntry(void* arg) {
  static_cast<AudioEngine*>(arg)->rxTaskLoop();
}

void AudioEngine::txTaskLoop() {
  // 20 ms frame @ 24 kHz mono = 480 samples -> 960 stereo int16 samples
  constexpr size_t kFrameMono = 480;
  constexpr size_t kStereoBytes = kFrameMono * 2 * sizeof(int16_t);
  int16_t* monoBuf = static_cast<int16_t*>(malloc(kFrameMono * sizeof(int16_t)));
  int16_t* stereoBuf = static_cast<int16_t*>(malloc(kStereoBytes));
  if (!monoBuf || !stereoBuf) {
    Serial.println("[Audio] txTaskLoop buffer alloc failed");
    vTaskDelete(nullptr);
    return;
  }

  while (true) {
    size_t popped = 0;
    portENTER_CRITICAL(&ringMux_);
    size_t tail = ringTail_;
    const size_t head = ringHead_;
    while (popped < kFrameMono && tail != head) {
      monoBuf[popped++] = ringBuf_[tail];
      tail = (tail + 1) % kRingCapacitySamples;
    }
    ringTail_ = tail;
    portEXIT_CRITICAL(&ringMux_);

    if (popped > 0) {
      lastPlaybackMs_ = millis();
      spkLevel_ = computeRmsNormalized(monoBuf, popped);
      for (size_t i = 0; i < popped; ++i) {
        stereoBuf[i * 2] = monoBuf[i];
        stereoBuf[i * 2 + 1] = monoBuf[i];
      }
      // Pad any short tail frame with silence
      if (popped < kFrameMono) {
        memset(&stereoBuf[popped * 2], 0, (kFrameMono - popped) * 2 * sizeof(int16_t));
      }
      gI2s.write(reinterpret_cast<const uint8_t*>(stereoBuf), kStereoBytes);
    } else {
      spkLevel_ *= 0.8f;
      memset(stereoBuf, 0, kStereoBytes);
      gI2s.write(reinterpret_cast<const uint8_t*>(stereoBuf), kStereoBytes);
    }
  }
}

void AudioEngine::rxTaskLoop() {
  // Read 30 ms @ 24 kHz stereo = 720 stereo frames (2880 bytes)
  // Downsample 3:2 (24 kHz -> 16 kHz) => 480 mono samples per read.
  constexpr size_t kReadFrames24k = 720;  // Must be multiple of 3
  constexpr size_t kStereoRxBytes = kReadFrames24k * 2 * sizeof(int16_t);
  int16_t* stereoRx = static_cast<int16_t*>(malloc(kStereoRxBytes));
  int16_t* mono24k = static_cast<int16_t*>(malloc(kReadFrames24k * sizeof(int16_t)));
  if (!stereoRx || !mono24k) {
    Serial.println("[Audio] rxTaskLoop buffer alloc failed");
    vTaskDelete(nullptr);
    return;
  }

  MicChunk* activeChunk = nullptr;
  size_t activeFill = 0;

  while (true) {
    const size_t bytesRead =
        gI2s.readBytes(reinterpret_cast<char*>(stereoRx), kStereoRxBytes);
    const size_t frames = bytesRead / (2 * sizeof(int16_t));
    if (frames < 3) {
      vTaskDelay(pdMS_TO_TICKS(5));
      continue;
    }

    // Mix stereo I2S RX (ES7210 MIC1=L, MIC2=R) to mono 24 kHz
    for (size_t i = 0; i < frames; ++i) {
      const int32_t l = stereoRx[i * 2];
      const int32_t r = stereoRx[i * 2 + 1];
      mono24k[i] = static_cast<int16_t>((l + r) >> 1);
    }

    const float rms = computeRmsNormalized(mono24k, frames);
    micLevel_ = micLevel_ * 0.45f + rms * 0.55f;

    if (!micStreaming_) {
      if (activeChunk) {
        xQueueSend(micFreeQueue_, &activeChunk, 0);
        activeChunk = nullptr;
        activeFill = 0;
      }
      continue;
    }

    // Downsample 24 kHz -> 16 kHz (3 input samples -> 2 output samples)
    // t=0 -> x[0], t=1.5 -> (x[1] + x[2]) / 2
    const size_t usable = (frames / 3) * 3;
    for (size_t i = 0; i < usable; i += 3) {
      const int16_t out0 = mono24k[i];
      const int16_t out1 =
          static_cast<int16_t>((static_cast<int32_t>(mono24k[i + 1]) +
                                static_cast<int32_t>(mono24k[i + 2])) >> 1);

      const int16_t pair[2] = {out0, out1};
      for (int k = 0; k < 2; ++k) {
        if (!activeChunk) {
          if (xQueueReceive(micFreeQueue_, &activeChunk, 0) != pdTRUE) {
            // Queue backed up (network slow); drop oldest queued chunk to stay low-latency
            MicChunk* dropped = nullptr;
            if (xQueueReceive(micReadyQueue_, &dropped, 0) == pdTRUE) {
              activeChunk = dropped;
            } else {
              break;
            }
          }
          activeFill = 0;
        }

        activeChunk->pcm[activeFill++] = pair[k];
        if (activeFill >= kMicChunkSamples) {
          activeChunk->sampleCount = activeFill;
          xQueueSend(micReadyQueue_, &activeChunk, 0);
          activeChunk = nullptr;
          activeFill = 0;
        }
      }
    }
  }
}
