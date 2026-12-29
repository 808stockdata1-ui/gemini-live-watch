#pragma once

#include <Arduino.h>
#include <WebSocketsClient.h>
#include <functional>

enum class LiveConnState {
  DISCONNECTED,
  CREATING_SESSION,
  CONNECTING_WS,
  READY,
  ERROR
};

class GeminiLiveClient {
 public:
  using AudioOutCallback = std::function<void(const int16_t* pcm24k, size_t sampleCount)>;
  using TranscriptCallback = std::function<void(bool isUser, const char* text, bool isNewTurn)>;
  using VoidCallback = std::function<void()>;
  using ErrorCallback = std::function<void(const char* message)>;

  bool begin(const char* apiKey,
             const char* model,
             const char* voice,
             const char* language,
             const char* systemInstruction);

  void loop();

  // Session lifecycle
  bool startNewSession();
  void disconnect(bool completeSession = false);
  bool isReady() const { return state_ == LiveConnState::READY; }
  LiveConnState state() const { return state_; }
  const String& lastError() const { return lastError_; }

  // Streaming inputs (16 kHz, 16-bit signed LE mono PCM)
  bool sendAudioPcm16k(const int16_t* pcm, size_t sampleCount);
  bool sendAudioStop();
  bool sendTextImmediate(const char* text);

  // Event callbacks
  void onAudioOutput(AudioOutCallback cb) { onAudioOut_ = std::move(cb); }
  void onTranscript(TranscriptCallback cb) { onTranscript_ = std::move(cb); }
  void onModelAudioStart(VoidCallback cb) { onAudioStart_ = std::move(cb); }
  void onModelAudioStop(VoidCallback cb) { onAudioStop_ = std::move(cb); }
  void onModelTurnIdle(VoidCallback cb) { onTurnIdle_ = std::move(cb); }
  void onInterrupted(VoidCallback cb) { onInterrupted_ = std::move(cb); }
  void onConnected(VoidCallback cb) { onConnected_ = std::move(cb); }
  void onError(ErrorCallback cb) { onError_ = std::move(cb); }

 private:
  bool createInteractionRest();
  void connectWebSocket();
  void onWsEvent(WStype_t type, uint8_t* payload, size_t length);
  void handleServerFrame(const char* jsonText, size_t length);
  void handleSingleEvent(const void* eventObjPtr);

  String apiKey_;
  String model_;
  String voice_;
  String language_;
  String systemInstruction_;
  String interactionId_;
  String lastError_;

  WebSocketsClient ws_;
  LiveConnState state_ = LiveConnState::DISCONNECTED;
  bool reconnectSameSession_ = false;
  bool leadingAudioChunk_ = true;
  uint32_t nextReconnectMs_ = 0;

  // Preallocated PSRAM buffers for zero-fragmentation base64 + WS frame reassembly
  static constexpr size_t kRxBufCapacity = 131072;   // 128 KB WS frame reassembly
  static constexpr size_t kPcmBufCapacity = 65536;   // 64 KB decoded PCM output
  static constexpr size_t kTxBufCapacity = 16384;    // 16 KB outgoing JSON + base64
  char* rxBuf_ = nullptr;
  size_t rxLen_ = 0;
  uint8_t* pcmDecodeBuf_ = nullptr;
  char* txBuf_ = nullptr;

  AudioOutCallback onAudioOut_;
  TranscriptCallback onTranscript_;
  VoidCallback onAudioStart_;
  VoidCallback onAudioStop_;
  VoidCallback onTurnIdle_;
  VoidCallback onInterrupted_;
  VoidCallback onConnected_;
  ErrorCallback onError_;
};
