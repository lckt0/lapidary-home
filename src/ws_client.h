// Minimal WebSocket client (RFC 6455) for the origin link: text and binary
// messages, ping/pong and close, over plain TCP.
//
// No TLS on purpose: BearSSL costs ~18 KB of heap (its own stack, record
// buffers, engine), and a bridge running the mesh and the web server has
// ~20 KB free; measured on hardware it ran out of memory and aborted. The cloud
// protocol encrypts (ChaCha20) and authenticates (HMAC) every frame instead,
// which costs a few hundred bytes. See docs/cloud.md §2.
#pragma once

#include <Arduino.h>
#include <WiFiClient.h>

class WsClient {
 public:
  static constexpr size_t MAX_MESSAGE = 4096;

  // Connects and upgrades; blocks for the TCP and HTTP handshakes.
  bool connect(const String& host, uint16_t port, const char* path);
  bool connected();
  void stop();
  bool sendText(const String& text);
  // Sends prefix followed by data as one binary message.
  bool sendBinary(const uint8_t* prefix, size_t prefixLen, const uint8_t* data, size_t len);
  // Processes incoming bytes; returns true with `out` (and `binary`) set when
  // a complete message has arrived. Answers pings by itself.
  bool poll(String& out, bool& binary);
  // Why the last connect failed, for the serial log.
  const String& lastError() const { return lastError_; }

 private:
  bool writeFrame(uint8_t opcode, const uint8_t* prefix, size_t prefixLen, const uint8_t* data, size_t len);
  bool readHttpResponse();

  WiFiClient* client_ = nullptr;
  String lastError_;

  // Incoming frame parser.
  uint8_t header_[14];
  size_t headerLen_ = 0;
  size_t headerNeed_ = 2;
  uint8_t opcode_ = 0;
  uint8_t messageOpcode_ = 0;  // opcode of the first fragment
  bool fin_ = false;
  size_t payloadLen_ = 0;
  String payload_;
  String message_;  // message being assembled from fragments
  bool inPayload_ = false;
};
