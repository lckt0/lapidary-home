#include "cloud.h"

#include <ArduinoJson.h>
#include <ESP8266WiFi.h>
#include <WebSocketsClient.h>
#include <bearssl/bearssl_hmac.h>

#include "node.h"
#include "settings.h"

namespace {

enum class State : uint8_t { Off, Wifi, Connecting, Online, Rejected };

constexpr uint32_t BACKOFF_MIN_MS = 5000;
constexpr uint32_t BACKOFF_MAX_MS = 60000;
constexpr uint32_t REJECTED_RETRY_MS = 30000;  // the app may claim the home a little later
constexpr uint32_t DIRTY_MIN_INTERVAL_MS = 500;
constexpr uint32_t KEEPALIVE_MS = 60000;
constexpr uint32_t COMMAND_TIMEOUT_MS = 10000;
constexpr size_t TAG_HEX = 32;

WebSocketsClient ws;
State state = State::Off;
bool enabled = false;

uint8_t homeKey[32];
uint8_t sessionKey[32];
char serverNonce[33];
char deviceNonce[33];
bool authed = false;
uint32_t sentFrames = 0;
uint32_t receivedFrames = 0;

uint32_t backoff = BACKOFF_MIN_MS;
bool dirty = true;
uint32_t lastSentAt = 0;

// Commands relayed to other nodes, waiting for their result.
struct Pending {
  bool used = false;
  uint32_t rid = 0;
  uint32_t seq = 0;
  uint32_t sentAt = 0;
};
Pending pending[6];

// Commands the origin may run; bridge/mesh/cloud changes stay local.
const char* const ALLOWED[] = {"open",     "close",   "stop",       "toggle", "move",    "jog",
                               "set_closed", "set_open", "settings", "rename", "restart"};

bool allowed(const char* cmd) {
  for (const char* a : ALLOWED) {
    if (strcmp(a, cmd) == 0) return true;
  }
  return false;
}

// ---------- crypto helpers ----------

class Hmac {
 public:
  Hmac(const uint8_t* key, size_t len) {
    br_hmac_key_init(&kc_, &br_sha256_vtable, key, len);
    br_hmac_init(&ctx_, &kc_, 0);
  }
  Hmac& add(const char* s) { return add(s, strlen(s)); }
  Hmac& add(const char* s, size_t len) {
    br_hmac_update(&ctx_, s, len);
    return *this;
  }
  void finish(uint8_t out[32]) { br_hmac_out(&ctx_, out); }

 private:
  br_hmac_key_context kc_;
  br_hmac_context ctx_;
};

void toHex(const uint8_t* data, size_t len, char* out) {
  static const char digits[] = "0123456789abcdef";
  for (size_t i = 0; i < len; i++) {
    out[2 * i] = digits[data[i] >> 4];
    out[2 * i + 1] = digits[data[i] & 15];
  }
  out[2 * len] = '\0';
}

int hexValue(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

bool fromHex(const char* hex, uint8_t* out, size_t len) {
  for (size_t i = 0; i < len; i++) {
    int hi = hexValue(hex[2 * i]), lo = hexValue(hex[2 * i + 1]);
    if (hi < 0 || lo < 0) return false;
    out[i] = (uint8_t)(hi << 4 | lo);
  }
  return true;
}

bool equalConstantTime(const char* a, const char* b, size_t len) {
  uint8_t diff = 0;
  for (size_t i = 0; i < len; i++) diff |= (uint8_t)(a[i] ^ b[i]);
  return diff == 0;
}

void randomNonce(char out[33]) {
  uint8_t bytes[16];
  ESP.random(bytes, sizeof(bytes));
  toHex(bytes, sizeof(bytes), out);
}

// Frame tag: first 16 bytes of HMAC(session, dir ":" counter ":" body), hex.
void frameTag(char dir, uint32_t counter, const char* body, size_t len, char out[TAG_HEX + 1]) {
  char prefix[16];
  snprintf(prefix, sizeof(prefix), "%c:%u:", dir, (unsigned)counter);
  uint8_t mac[32];
  Hmac(sessionKey, sizeof(sessionKey)).add(prefix).add(body, len).finish(mac);
  toHex(mac, TAG_HEX / 2, out);
}

// ---------- sending ----------

void sendSigned(const String& body) {
  char tag[TAG_HEX + 1];
  frameTag('d', sentFrames++, body.c_str(), body.length(), tag);
  String frame;
  frame.reserve(TAG_HEX + body.length());
  frame += tag;
  frame += body;
  ws.sendTXT(frame);
}

void sendDevices() {
  String body;
  {
    JsonDocument doc;
    doc["t"] = "devices";
    buildDeviceList(doc);
    serializeJson(doc, body);
  }
  sendSigned(body);
  lastSentAt = millis();
  dirty = false;
}

void sendResult(uint32_t rid, const char* error) {
  JsonDocument doc;
  doc["t"] = "result";
  doc["rid"] = rid;
  doc["ok"] = error == nullptr;
  if (error) doc["error"] = error;
  String body;
  serializeJson(doc, body);
  sendSigned(body);
}

// ---------- receiving ----------

void handleCommand(JsonObjectConst m) {
  uint32_t rid = m["rid"] | 0u;
  uint32_t id = m["id"] | 0u;
  const char* cmd = m["cmd"] | "";
  if (id == 0 || !allowed(cmd)) {
    sendResult(rid, "forbidden");
    return;
  }
  if (id == selfId()) {
    const char* error = runLocalCommand(cmd, m["args"].as<JsonObjectConst>());
    sendResult(rid, error);
    dirty = true;
    return;
  }
  uint32_t seq = queueRemoteCommand(id, cmd, m["args"].as<JsonObjectConst>());
  for (auto& p : pending) {
    if (!p.used) {
      p = Pending{true, rid, seq, millis()};
      return;
    }
  }
  sendResult(rid, "busy");  // too many commands in flight
}

void handleHandshake(const char* text) {
  JsonDocument doc;
  if (deserializeJson(doc, text)) return;
  const char* type = doc["t"] | "";

  if (strcmp(type, "challenge") == 0) {
    const char* sn = doc["nonce"] | "";
    if (strlen(sn) != 32) return;
    copyString(serverNonce, sizeof(serverNonce), sn);
    randomNonce(deviceNonce);
    uint8_t mac[32];
    Hmac(homeKey, sizeof(homeKey)).add("lh1|dev|").add(serverNonce).add("|").add(deviceNonce).finish(mac);
    char macHex[65];
    toHex(mac, sizeof(mac), macHex);
    JsonDocument hello;
    hello["t"] = "hello";
    hello["home"] = settings.cloudHome;
    hello["nonce"] = deviceNonce;
    hello["fw"] = LH_FIRMWARE_VERSION;
    hello["mac"] = macHex;
    String out;
    serializeJson(hello, out);
    ws.sendTXT(out);
  } else if (strcmp(type, "welcome") == 0) {
    uint8_t mac[32];
    Hmac(homeKey, sizeof(homeKey)).add("lh1|srv|").add(deviceNonce).add("|").add(serverNonce).finish(mac);
    char expected[65];
    toHex(mac, sizeof(mac), expected);
    const char* got = doc["mac"] | "";
    if (strlen(got) != 64 || !equalConstantTime(got, expected, 64)) {
      Serial.println("Cloud: origin failed to authenticate");
      ws.disconnect();
      return;
    }
    Hmac(homeKey, sizeof(homeKey))
        .add("lh1|session|")
        .add(serverNonce)
        .add("|")
        .add(deviceNonce)
        .finish(sessionKey);
    authed = true;
    sentFrames = receivedFrames = 0;
    backoff = BACKOFF_MIN_MS;
    ws.setReconnectInterval(backoff);
    state = State::Online;
    Serial.println("Cloud: online");
    sendDevices();
  } else if (strcmp(type, "reject") == 0) {
    Serial.printf("Cloud: rejected (%s)\n", (const char*)(doc["reason"] | "?"));
    state = State::Rejected;
    backoff = REJECTED_RETRY_MS;
    ws.setReconnectInterval(backoff);
    ws.disconnect();
  }
}

void handleFrame(const char* text, size_t len) {
  if (len < TAG_HEX) {
    ws.disconnect();
    return;
  }
  char tag[TAG_HEX + 1];
  frameTag('s', receivedFrames, text + TAG_HEX, len - TAG_HEX, tag);
  if (!equalConstantTime(tag, text, TAG_HEX)) {
    Serial.println("Cloud: bad frame signature");
    ws.disconnect();
    return;
  }
  receivedFrames++;
  JsonDocument doc;
  if (deserializeJson(doc, text + TAG_HEX, len - TAG_HEX)) return;
  JsonObjectConst m = doc.as<JsonObjectConst>();
  const char* type = m["t"] | "";
  if (strcmp(type, "cmd") == 0) {
    handleCommand(m);
  } else if (strcmp(type, "sync") == 0) {
    dirty = true;
  }
}

void onEvent(WStype_t type, uint8_t* payload, size_t length) {
  switch (type) {
    case WStype_CONNECTED:
      authed = false;
      if (state != State::Rejected) state = State::Connecting;
      break;
    case WStype_DISCONNECTED:
      if (authed) Serial.println("Cloud: disconnected");
      authed = false;
      for (auto& p : pending) p.used = false;
      if (state == State::Online) state = State::Connecting;
      if (state != State::Rejected) {
        backoff = min(backoff * 2, BACKOFF_MAX_MS);
        ws.setReconnectInterval(backoff);
      }
      break;
    case WStype_TEXT:
      if (authed) {
        handleFrame(reinterpret_cast<const char*>(payload), length);
      } else {
        handleHandshake(reinterpret_cast<const char*>(payload));
      }
      break;
    default:
      break;
  }
}

void checkPending() {
  for (auto& p : pending) {
    if (!p.used) continue;
    const lhp::CommandResult* r = findResult(p.seq);
    if (r && r->done) {
      sendResult(p.rid, r->ok ? nullptr : r->error.c_str());
      p.used = false;
    } else if (!r || millis() - p.sentAt > COMMAND_TIMEOUT_MS) {
      sendResult(p.rid, "timeout");
      p.used = false;
    }
  }
}

}  // namespace

bool validHex(const char* s, size_t len) {
  if (!s || strlen(s) != len) return false;
  for (size_t i = 0; i < len; i++) {
    if (hexValue(s[i]) < 0) return false;
  }
  return true;
}

bool validCloudOrigin(const char* origin) {
  if (!origin) return false;
  size_t len = strlen(origin);
  if (len >= sizeof(settings.cloudOrigin)) return false;
  const char* host = nullptr;
  if (strncmp(origin, "https://", 8) == 0) host = origin + 8;
  else if (strncmp(origin, "http://", 7) == 0) host = origin + 7;
  else return false;
  if (*host == '\0' || *host == ':') return false;
  for (const char* p = host; *p; p++) {
    if (*p == '/' || *p == '?' || *p == '#' || *p == '@' || *p <= ' ') return false;
  }
  return true;
}

void cloudBegin() {
  enabled = bridgeMode() && settings.cloudOrigin[0] != '\0' && validHex(settings.cloudHome, 16) &&
            validHex(settings.cloudKey, 64) && validCloudOrigin(settings.cloudOrigin);
  if (!enabled) {
    state = State::Off;
    return;
  }
  fromHex(settings.cloudKey, homeKey, sizeof(homeKey));

  bool tls = strncmp(settings.cloudOrigin, "https://", 8) == 0;
  String host(settings.cloudOrigin + (tls ? 8 : 7));
  uint16_t port = tls ? 443 : 80;
  int colon = host.indexOf(':');
  if (colon > 0) {
    port = (uint16_t)host.substring(colon + 1).toInt();
    host.remove(colon);
  }
  if (tls) {
    // The ESP8266 does not check the certificate (no CA store, Cloudflare
    // rotates issuers); the HMAC handshake and frame signatures authenticate
    // both ends instead, TLS only hides the traffic.
    ws.beginSSL(host.c_str(), port, "/api/v1/hub");
  } else {
    ws.begin(host.c_str(), port, "/api/v1/hub");
  }
  ws.onEvent(onEvent);
  ws.setReconnectInterval(backoff);
  // Library heartbeat off: the origin pings every 30 s and we answer.
  state = State::Wifi;
  Serial.printf("Cloud: origin %s home %s\n", settings.cloudOrigin, settings.cloudHome);
}

void cloudLoop() {
  if (!enabled) return;
  if (WiFi.status() != WL_CONNECTED) {
    if (state != State::Rejected) state = State::Wifi;
    if (ws.isConnected()) ws.disconnect();
    return;
  }
  if (state == State::Wifi) state = State::Connecting;
  // A connect blocks for the TCP + TLS handshake (a few seconds); keep the
  // motor smooth by never starting one while it moves.
  if (!ws.isConnected() && deviceActive()) return;
  ws.loop();
  if (!authed) return;
  checkPending();
  uint32_t now = millis();
  if ((dirty && now - lastSentAt >= DIRTY_MIN_INTERVAL_MS) || now - lastSentAt >= KEEPALIVE_MS) {
    sendDevices();
  }
}

void cloudMarkDirty() { dirty = true; }

const char* cloudState() {
  switch (state) {
    case State::Wifi: return "wifi";
    case State::Connecting: return "connecting";
    case State::Online: return "online";
    case State::Rejected: return "rejected";
    default: return "off";
  }
}
