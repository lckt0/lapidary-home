#include "ws_client.h"

#include <base64.h>

#include "config.h"

namespace {

constexpr uint32_t HTTP_TIMEOUT_MS = 8000;

enum Opcode : uint8_t { CONT = 0x0, TEXT = 0x1, BINARY = 0x2, CLOSE = 0x8, PING = 0x9, PONG = 0xA };

}  // namespace

bool WsClient::connect(const String& host, uint16_t port, const char* path) {
  stop();
  lastError_ = "";
  client_ = new WiFiClient();
  client_->setTimeout(HTTP_TIMEOUT_MS);
  client_->setNoDelay(true);
  if (!client_->connect(host.c_str(), port)) {
    lastError_ = "connect failed";
    stop();
    return false;
  }

  uint8_t keyBytes[16];
  ESP.random(keyBytes, sizeof(keyBytes));
  String request;
  request.reserve(256);
  request += "GET ";
  request += path;
  request += " HTTP/1.1\r\nHost: ";
  request += host;
  request += "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Key: ";
  request += base64::encode(keyBytes, sizeof(keyBytes), false);
  request += "\r\nUser-Agent: LapidaryHome/" LH_FIRMWARE_VERSION "\r\n\r\n";
  if (client_->write(reinterpret_cast<const uint8_t*>(request.c_str()), request.length()) != request.length()) {
    lastError_ = "request write failed";
    stop();
    return false;
  }
  if (!readHttpResponse()) {
    stop();
    return false;
  }
  headerLen_ = 0;
  headerNeed_ = 2;
  inPayload_ = false;
  message_ = "";
  return true;
}

// Expects "HTTP/1.1 101" and skips the headers. The Sec-WebSocket-Accept
// value is not checked: the origin proves itself in the signed handshake.
bool WsClient::readHttpResponse() {
  String status = client_->readStringUntil('\n');
  if (!status.startsWith("HTTP/1.1 101")) {
    status.trim();
    lastError_ = "upgrade refused: " + (status.length() ? status : String("no answer"));
    return false;
  }
  for (int i = 0; i < 40; i++) {
    String line = client_->readStringUntil('\n');
    if (line == "\r" || line.length() == 0) return line == "\r";
  }
  lastError_ = "bad upgrade response";
  return false;
}

bool WsClient::connected() { return client_ && client_->connected(); }

void WsClient::stop() {
  if (client_) client_->stop();
  delete client_;
  client_ = nullptr;
  payload_ = "";
  message_ = "";
}

// Writes prefix+data as one masked frame, streamed through a small stack
// buffer: no heap copy of the message.
bool WsClient::writeFrame(uint8_t opcode, const uint8_t* prefix, size_t prefixLen, const uint8_t* data,
                          size_t dataLen) {
  if (!connected()) return false;
  size_t len = prefixLen + dataLen;
  if (len > 0xFFFF) return false;
  uint8_t buf[128];
  size_t n = 0;
  buf[n++] = 0x80 | opcode;  // FIN
  if (len < 126) {
    buf[n++] = 0x80 | (uint8_t)len;  // client frames are masked
  } else {
    buf[n++] = 0x80 | 126;
    buf[n++] = (uint8_t)(len >> 8);
    buf[n++] = (uint8_t)len;
  }
  uint8_t mask[4];
  ESP.random(mask, sizeof(mask));
  memcpy(buf + n, mask, 4);
  n += 4;
  for (size_t i = 0; i < len; i++) {
    uint8_t byte = i < prefixLen ? prefix[i] : data[i - prefixLen];
    buf[n++] = byte ^ mask[i & 3];
    if (n == sizeof(buf)) {
      if (client_->write(buf, n) != n) return false;
      n = 0;
    }
  }
  return n == 0 || client_->write(buf, n) == n;
}

bool WsClient::sendText(const String& text) {
  return writeFrame(TEXT, nullptr, 0, reinterpret_cast<const uint8_t*>(text.c_str()), text.length());
}

bool WsClient::sendBinary(const uint8_t* prefix, size_t prefixLen, const uint8_t* data, size_t len) {
  return writeFrame(BINARY, prefix, prefixLen, data, len);
}

bool WsClient::poll(String& out, bool& binary) {
  while (connected() && client_->available() > 0) {
    if (!inPayload_) {
      int c = client_->read();
      if (c < 0) break;
      header_[headerLen_++] = (uint8_t)c;
      if (headerLen_ == 2) {
        uint8_t len7 = header_[1] & 0x7F;
        if (header_[1] & 0x80) {  // servers never mask
          stop();
          return false;
        }
        headerNeed_ = 2 + (len7 == 126 ? 2 : len7 == 127 ? 8 : 0);
      }
      if (headerLen_ < headerNeed_) continue;

      fin_ = header_[0] & 0x80;
      opcode_ = header_[0] & 0x0F;
      uint8_t len7 = header_[1] & 0x7F;
      if (len7 < 126) {
        payloadLen_ = len7;
      } else if (len7 == 126) {
        payloadLen_ = (size_t)header_[2] << 8 | header_[3];
      } else {
        payloadLen_ = MAX_MESSAGE + 1;  // 64-bit lengths are never this small
      }
      headerLen_ = 0;
      headerNeed_ = 2;
      if (payloadLen_ > MAX_MESSAGE || message_.length() + payloadLen_ > MAX_MESSAGE) {
        stop();
        return false;
      }
      payload_ = "";
      payload_.reserve(payloadLen_);
      inPayload_ = true;
    }

    while (payload_.length() < payloadLen_ && client_->available() > 0) {
      uint8_t buf[128];
      size_t want = min(sizeof(buf), payloadLen_ - payload_.length());
      int got = client_->read(buf, want);
      if (got <= 0) break;
      payload_.concat(reinterpret_cast<const char*>(buf), got);
    }
    if (payload_.length() < payloadLen_) break;
    inPayload_ = false;

    switch (opcode_) {
      case PING:
        writeFrame(PONG, nullptr, 0, reinterpret_cast<const uint8_t*>(payload_.c_str()), payload_.length());
        break;
      case CLOSE:
        writeFrame(CLOSE, nullptr, 0, nullptr, 0);
        stop();
        return false;
      case TEXT:
      case BINARY:
      case CONT:
        if (opcode_ != CONT) messageOpcode_ = opcode_;
        message_.concat(payload_.c_str(), payload_.length());  // may hold zero bytes
        if (fin_) {
          out = message_;
          binary = messageOpcode_ == BINARY;
          message_ = "";
          payload_ = "";
          return true;
        }
        break;
      default:  // pongs are ignored
        break;
    }
    payload_ = "";
  }
  return false;
}
