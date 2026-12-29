#include "gemini_live_client.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <mbedtls/base64.h>
#include <string.h>

namespace {
constexpr const char* kGeminiHost = "generativelanguage.googleapis.com";
constexpr uint16_t kGeminiPort = 443;
constexpr const char* kCreateInteractionUrl =
    "https://generativelanguage.googleapis.com/v1beta/interactions";
constexpr const char* kLiveWsPath = "/v1beta/interactions/live";

// Route ArduinoJson allocations into 8 MB PSRAM so large audio JSON frames
// never exhaust internal SRAM.
struct PsramJsonAllocator : ArduinoJson::Allocator {
  void* allocate(size_t size) override { return ps_malloc(size); }
  void deallocate(void* ptr) override { free(ptr); }
  void* reallocate(void* ptr, size_t newSize) override {
    return ps_realloc(ptr, newSize);
  }
};

PsramJsonAllocator gPsramAllocator;

bool isTinyZeroChunk(const uint8_t* data, size_t len) {
  if (len == 0) return true;
  if (len > 4) return false;
  for (size_t i = 0; i < len; ++i) {
    if (data[i] != 0) return false;
  }
  return true;
}
}  // namespace

bool GeminiLiveClient::begin(const char* apiKey,
                             const char* model,
                             const char* voice,
                             const char* language,
                             const char* systemInstruction) {
  apiKey_ = apiKey ? apiKey : "";
  model_ = model ? model : "gemini-live-1";
  voice_ = voice ? voice : "Fola";
  language_ = language ? language : "en-US";
  systemInstruction_ = systemInstruction ? systemInstruction : "";

  if (!rxBuf_) rxBuf_ = static_cast<char*>(ps_malloc(kRxBufCapacity));
  if (!pcmDecodeBuf_) pcmDecodeBuf_ = static_cast<uint8_t*>(ps_malloc(kPcmBufCapacity));
  if (!txBuf_) txBuf_ = static_cast<char*>(ps_malloc(kTxBufCapacity));

  if (!rxBuf_ || !pcmDecodeBuf_ || !txBuf_) {
    lastError_ = "PSRAM alloc failed";
    state_ = LiveConnState::ERROR;
    return false;
  }

  ws_.onEvent([this](WStype_t type, uint8_t* payload, size_t length) {
    this->onWsEvent(type, payload, length);
  });
  ws_.enableHeartbeat(20000, 5000, 2);
  ws_.setReconnectInterval(4000);
  return true;
}

bool GeminiLiveClient::startNewSession() {
  if (WiFi.status() != WL_CONNECTED) {
    lastError_ = "No Wi-Fi";
    state_ = LiveConnState::DISCONNECTED;
    return false;
  }

  if (apiKey_.isEmpty() || apiKey_ == "YOUR_GEMINI_API_KEY_HERE") {
    lastError_ = "Set GEMINI_API_KEY in secrets.h";
    state_ = LiveConnState::ERROR;
    if (onError_) onError_(lastError_.c_str());
    return false;
  }

  disconnect(false);
  interactionId_ = "";
  reconnectSameSession_ = false;
  state_ = LiveConnState::CREATING_SESSION;

  if (!createInteractionRest()) {
    state_ = LiveConnState::ERROR;
    // Do not spam-retry non-retriable auth/billing errors (400/401/402/403)
    if (lastError_.indexOf("402") < 0 && lastError_.indexOf("401") < 0 &&
        lastError_.indexOf("403") < 0) {
      nextReconnectMs_ = millis() + 5000;
    }
    if (onError_) onError_(lastError_.c_str());
    return false;
  }

  connectWebSocket();
  return true;
}

void GeminiLiveClient::disconnect(bool completeSession) {
  if (ws_.isConnected()) {
    if (completeSession) {
      ws_.sendTXT("{\"event_type\":\"interaction.complete\"}");
    } else {
      ws_.sendTXT("{\"event_type\":\"interaction.disconnect\"}");
    }
    delay(20);
  }
  ws_.disconnect();
  rxLen_ = 0;
  state_ = LiveConnState::DISCONNECTED;
}

void GeminiLiveClient::loop() {
  ws_.loop();

  if (reconnectSameSession_ && !ws_.isConnected() && WiFi.status() == WL_CONNECTED) {
    reconnectSameSession_ = false;
    Serial.println("[Gemini] Reconnecting to active interaction...");
    connectWebSocket();
    return;
  }

  if (state_ == LiveConnState::ERROR && nextReconnectMs_ != 0 &&
      millis() >= nextReconnectMs_ && WiFi.status() == WL_CONNECTED) {
    nextReconnectMs_ = 0;
    if (apiKey_ != "YOUR_GEMINI_API_KEY_HERE") {
      startNewSession();
    }
  }
}

bool GeminiLiveClient::createInteractionRest() {
  WiFiClientSecure client;
  client.setInsecure();  // TLS encrypted; avoids firmware root-CA expiry
  client.setTimeout(15);

  HTTPClient http;
  if (!http.begin(client, kCreateInteractionUrl)) {
    lastError_ = "HTTP init failed";
    return false;
  }

  http.addHeader("Content-Type", "application/json");
  http.addHeader("x-goog-api-key", apiKey_);
  http.setTimeout(15000);

  // Live Interactions API (v1beta) create payload for gemini-live-1:
  // - store: false (required for Live Interactions)
  // - thinking_level: lowercase ("minimal" default on gemini-live-1)
  // - speech_config: must be an array
  JsonDocument req(&gPsramAllocator);
  req["model"] = model_;
  req["store"] = false;
  if (!systemInstruction_.isEmpty()) {
    req["system_instruction"] = systemInstruction_;
  }
  JsonObject genCfg = req["generation_config"].to<JsonObject>();
  genCfg["thinking_level"] = "minimal";
  JsonArray speechArr = genCfg["speech_config"].to<JsonArray>();
  JsonObject speechItem = speechArr.add<JsonObject>();
  speechItem["voice"] = voice_;
  speechItem["language"] = language_;

  JsonObject audioCfg = genCfg["audio_config"].to<JsonObject>();
  audioCfg["input_stream"] = "audio/pcm;rate=16000";
  audioCfg["vad_mode"] = "auto";

  String body;
  serializeJson(req, body);

  Serial.println("[Gemini] POST /v1beta/interactions...");
  const int httpCode = http.POST(body);
  const String respBody = http.getString();
  http.end();

  if (httpCode < 200 || httpCode >= 300) {
    Serial.printf("[Gemini] Create failed HTTP %d: %s\n", httpCode, respBody.c_str());
    lastError_ = "API HTTP " + String(httpCode);
    return false;
  }

  JsonDocument resp(&gPsramAllocator);
  const DeserializationError err = deserializeJson(resp, respBody);
  if (err || !resp["id"].is<const char*>()) {
    Serial.printf("[Gemini] Invalid create response: %s\n", respBody.c_str());
    lastError_ = "Invalid session response";
    return false;
  }

  interactionId_ = resp["id"].as<const char*>();
  Serial.printf("[Gemini] Created interaction id=%s\n", interactionId_.c_str());
  return true;
}

void GeminiLiveClient::connectWebSocket() {
  state_ = LiveConnState::CONNECTING_WS;
  rxLen_ = 0;

  // Omit default "arduino" subprotocol so the upgrade matches Google's Live endpoint cleanly
  ws_.beginSSL(kGeminiHost, kGeminiPort, kLiveWsPath, "", "");
  String extraHeaders = "x-goog-api-key: " + apiKey_;
  ws_.setExtraHeaders(extraHeaders.c_str());
  Serial.println("[Gemini] Connecting WSS /v1beta/interactions/live...");
}

bool GeminiLiveClient::sendAudioPcm16k(const int16_t* pcm, size_t sampleCount) {
  if (state_ != LiveConnState::READY || !ws_.isConnected() || !pcm || sampleCount == 0) {
    return false;
  }

  const size_t rawBytes = sampleCount * sizeof(int16_t);
  const char* prefix = "{\"event_type\":\"input.audio.append\",\"data\":\"";
  const char* suffix = "\"}";
  const size_t prefixLen = strlen(prefix);
  const size_t suffixLen = strlen(suffix);
  const size_t maxB64Len = ((rawBytes + 2) / 3) * 4 + 4;

  if (prefixLen + maxB64Len + suffixLen + 1 > kTxBufCapacity) {
    return false;
  }

  memcpy(txBuf_, prefix, prefixLen);
  size_t b64OutLen = 0;
  const int rc = mbedtls_base64_encode(
      reinterpret_cast<unsigned char*>(txBuf_ + prefixLen),
      kTxBufCapacity - prefixLen - suffixLen - 1,
      &b64OutLen,
      reinterpret_cast<const unsigned char*>(pcm),
      rawBytes);
  if (rc != 0) {
    return false;
  }

  memcpy(txBuf_ + prefixLen + b64OutLen, suffix, suffixLen);
  const size_t totalLen = prefixLen + b64OutLen + suffixLen;
  txBuf_[totalLen] = '\0';

  return ws_.sendTXT(txBuf_, totalLen);
}

bool GeminiLiveClient::sendAudioStop() {
  if (state_ != LiveConnState::READY || !ws_.isConnected()) return false;
  return ws_.sendTXT("{\"event_type\":\"input.audio.stop\"}");
}

bool GeminiLiveClient::sendTextImmediate(const char* text) {
  if (state_ != LiveConnState::READY || !ws_.isConnected() || !text) return false;

  JsonDocument doc(&gPsramAllocator);
  doc["event_type"] = "input";
  doc["mode"] = "immediate";
  JsonArray content = doc["content"].to<JsonArray>();
  JsonObject part = content.add<JsonObject>();
  part["type"] = "text";
  part["text"] = text;

  String out;
  serializeJson(doc, out);
  return ws_.sendTXT(out);
}

void GeminiLiveClient::onWsEvent(WStype_t type, uint8_t* payload, size_t length) {
  switch (type) {
    case WStype_CONNECTED: {
      Serial.println("[Gemini] WS connected, sending interaction.connect");
      String connectMsg =
          String("{\"event_type\":\"interaction.connect\",\"id\":\"") +
          interactionId_ + "\"}";
      ws_.sendTXT(connectMsg);
      break;
    }

    case WStype_DISCONNECTED:
      Serial.println("[Gemini] WS disconnected");
      rxLen_ = 0;
      if (state_ == LiveConnState::READY) {
        state_ = LiveConnState::DISCONNECTED;
        if (!reconnectSameSession_) {
          nextReconnectMs_ = millis() + 3000;
          state_ = LiveConnState::ERROR;
          lastError_ = "Disconnected (reconnecting)";
        }
      }
      break;

    // Gemini Live Interactions server sends UTF-8 JSON inside binary WS frames (opcode 0x2)
    // as well as text frames (opcode 0x1), so handle both identically.
    case WStype_TEXT:
    case WStype_BIN:
      handleServerFrame(reinterpret_cast<const char*>(payload), length);
      break;

    case WStype_FRAGMENT_TEXT_START:
    case WStype_FRAGMENT_BIN_START:
      rxLen_ = 0;
      if (length < kRxBufCapacity) {
        memcpy(rxBuf_, payload, length);
        rxLen_ = length;
      }
      break;

    case WStype_FRAGMENT:
      if (rxLen_ + length < kRxBufCapacity) {
        memcpy(rxBuf_ + rxLen_, payload, length);
        rxLen_ += length;
      } else {
        Serial.println("[Gemini] RX fragment overflow, dropping frame");
        rxLen_ = 0;
      }
      break;

    case WStype_FRAGMENT_FIN:
      if (rxLen_ + length < kRxBufCapacity) {
        memcpy(rxBuf_ + rxLen_, payload, length);
        rxLen_ += length;
        rxBuf_[rxLen_] = '\0';
        handleServerFrame(rxBuf_, rxLen_);
      }
      rxLen_ = 0;
      break;

    case WStype_ERROR:
      Serial.println("[Gemini] WS transport error");
      lastError_ = "WebSocket error";
      state_ = LiveConnState::ERROR;
      nextReconnectMs_ = millis() + 4000;
      if (onError_) onError_(lastError_.c_str());
      break;

    default:
      break;
  }
}

void GeminiLiveClient::handleServerFrame(const char* jsonText, size_t length) {
  if (!jsonText || length == 0) return;

  JsonDocument doc(&gPsramAllocator);
  const DeserializationError err = deserializeJson(doc, jsonText, length);
  if (err) {
    Serial.printf("[Gemini] JSON parse error (%s), len=%u\n",
                  err.c_str(), static_cast<unsigned>(length));
    return;
  }

  // Server frames can arrive either as a single event object or wrapped in {"events": [...]}
  if (doc["events"].is<JsonArray>()) {
    JsonArray events = doc["events"].as<JsonArray>();
    for (JsonVariant v : events) {
      if (v.is<JsonObject>()) {
        JsonObject ev = v.as<JsonObject>();
        handleSingleEvent(&ev);
      }
    }
  } else if (doc.is<JsonObject>()) {
    JsonObject ev = doc.as<JsonObject>();
    handleSingleEvent(&ev);
  }
}

void GeminiLiveClient::handleSingleEvent(const void* eventObjPtr) {
  const JsonObject& ev = *static_cast<const JsonObject*>(eventObjPtr);
  const char* eventType = ev["event_type"] | "";
  if (eventType[0] == '\0') return;
  if (strcmp(eventType, "output.audio.append") != 0) {
    Serial.printf("[Gemini] <- %s\n", eventType);
  }

  if (strcmp(eventType, "interaction.connected") == 0 ||
      strcmp(eventType, "interaction.created") == 0) {
    if (state_ != LiveConnState::READY) {
      state_ = LiveConnState::READY;
      lastError_ = "";
      Serial.println("[Gemini] Live session READY");
      if (onConnected_) onConnected_();
    }
    return;
  }

  if (strcmp(eventType, "output.audio.start") == 0) {
    leadingAudioChunk_ = true;
    if (onAudioStart_) onAudioStart_();
    return;
  }

  if (strcmp(eventType, "output.audio.append") == 0) {
    const char* b64 = ev["data"] | "";
    const size_t b64Len = strlen(b64);
    if (b64Len == 0) return;

    size_t decodedLen = 0;
    const int rc = mbedtls_base64_decode(
        pcmDecodeBuf_, kPcmBufCapacity, &decodedLen,
        reinterpret_cast<const unsigned char*>(b64), b64Len);
    if (rc != 0 || decodedLen < 2) return;

    // Best practice: filter empty or <=4-byte all-zero leading 24 kHz PCM chunks
    if (leadingAudioChunk_) {
      if (isTinyZeroChunk(pcmDecodeBuf_, decodedLen)) {
        return;
      }
      leadingAudioChunk_ = false;
    }

    if (onAudioOut_) {
      onAudioOut_(reinterpret_cast<const int16_t*>(pcmDecodeBuf_), decodedLen / 2);
    }
    return;
  }

  if (strcmp(eventType, "output.audio.stop") == 0) {
    if (onAudioStop_) onAudioStop_();
    return;
  }

  if (strcmp(eventType, "output.transcript.start") == 0) {
    const char* source = ev["source"] | "model";
    const bool isUser = (strcmp(source, "user") == 0);
    if (onTranscript_) onTranscript_(isUser, "", true);
    return;
  }

  if (strcmp(eventType, "output.transcript.delta") == 0) {
    const char* source = ev["source"] | "model";
    const char* text = ev["text"] | "";
    const bool isUser = (strcmp(source, "user") == 0);
    if (text[0] != '\0' && onTranscript_) {
      onTranscript_(isUser, text, false);
    }
    return;
  }

  if (strcmp(eventType, "output.interrupted") == 0) {
    Serial.println("[Gemini] Output interrupted (barge-in)");
    if (onInterrupted_) onInterrupted_();
    return;
  }

  if (strcmp(eventType, "interaction.status_update") == 0) {
    const char* status = ev["status"] | "";
    if (strcmp(status, "idle") == 0) {
      if (onTurnIdle_) onTurnIdle_();
    } else if (strcmp(status, "failed") == 0) {
      lastError_ = "Session failed";
      if (onError_) onError_(lastError_.c_str());
    }
    return;
  }

  if (strcmp(eventType, "interaction.requires_reconnection") == 0) {
    Serial.println("[Gemini] Server requested reconnection; detaching to reconnect");
    reconnectSameSession_ = true;
    ws_.sendTXT("{\"event_type\":\"interaction.disconnect\"}");
    ws_.disconnect();
    return;
  }

  if (strcmp(eventType, "error") == 0) {
    const char* msg = ev["error"]["message"] | "Gemini API error";
    const char* code = ev["error"]["code"] | "";
    Serial.printf("[Gemini] ERROR (%s): %s\n", code, msg);
    lastError_ = msg;
    if (onError_) onError_(msg);
    return;
  }
}
