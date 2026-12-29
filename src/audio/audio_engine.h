#pragma once

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

// 100 ms of 16 kHz, 16-bit mono PCM = 1600 samples = 3200 bytes
constexpr size_t kMicChunkSamples = 1600;
constexpr size_t kMicChunkBytes = kMicChunkSamples * sizeof(int16_t);

struct MicChunk {
  int16_t pcm[kMicChunkSamples];
  size_t sampleCount;
};

class AudioEngine {
 public:
  bool begin();

  // Playback (Gemini Live outputs 24 kHz 16-bit signed LE mono PCM)
  void enqueuePlaybackPcm24k(const int16_t* samples, size_t sampleCount);
  void clearPlayback();
  bool isPlaying() const;
  size_t playbackBufferedSamples() const;

  // Capture (outputs 16 kHz 16-bit signed LE mono PCM chunks for Gemini Live)
  void setMicStreaming(bool enabled);
  bool isMicStreaming() const;
  bool popMicChunk(MicChunk* outChunk, TickType_t waitTicks = 0);
  void clearMicQueue();

  // Volume & telemetry
  void setVolume(int percent);  // 0..100
  int getVolume() const { return volume_; }
  float getMicLevel() const { return micLevel_; }       // 0.0 .. 1.0
  float getSpeakerLevel() const { return spkLevel_; }   // 0.0 .. 1.0

 private:
  static void txTaskEntry(void* arg);
  static void rxTaskEntry(void* arg);
  void txTaskLoop();
  void rxTaskLoop();

  // 256 KB PSRAM playback ring buffer (~5.46 seconds of 24 kHz mono PCM)
  static constexpr size_t kRingCapacitySamples = 131072;
  int16_t* ringBuf_ = nullptr;
  volatile size_t ringHead_ = 0;
  volatile size_t ringTail_ = 0;
  mutable portMUX_TYPE ringMux_ = portMUX_INITIALIZER_UNLOCKED;

  // Mic chunk pool in PSRAM + FreeRTOS queue of pointers (zero-copy handoff)
  static constexpr size_t kMicPoolCount = 12;
  MicChunk* micPool_ = nullptr;
  QueueHandle_t micFreeQueue_ = nullptr;
  QueueHandle_t micReadyQueue_ = nullptr;

  volatile bool micStreaming_ = false;
  volatile uint32_t lastPlaybackMs_ = 0;
  volatile float micLevel_ = 0.0f;
  volatile float spkLevel_ = 0.0f;
  int volume_ = 80;
  void* esHandle_ = nullptr;
};
