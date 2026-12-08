#include "cloud.h"

#include <ArduinoJson.h>
#include <ESP8266WiFi.h>

#include "cloud_crypto.h"
#include "node.h"
#include "settings.h"
#include "ws_client.h"

namespace {

enum class State : uint8_t { Off, Wifi, Connecting, Online, Rejected };

constexpr uint32_t BACKOFF_MIN_MS = 5000;
constexpr uint32_t BACKOFF_MAX_MS = 60000;
constexpr uint32_t REJECTED_RETRY_MS = 30000;  // the app may claim the home a little later
constexpr uint32_t DIRTY_MIN_INTERVAL_MS = 500;
constexpr uint32_t KEEPALIVE_MS = 60000;
constexpr uint32_t COMMAND_TIMEOUT_MS = 10000;
constexpr uint32_t HANDSHAKE_TIMEOUT_MS = 15000;
constexpr uint32_t LOW_HEAP = 2500;

WsClient ws;
String host;
uint16_t port = 80;
uint32_t nextAttemptAt = 0;
uint32_t connectedAt = 0;
bool linkUp = false;  // TCP/WebSocket open (handshake may be pending)
State state = State::Off;
bool enabled = false;

uint8_t homeKey[32];
uint8_t sessionKey[32];
uint8_t sendKey[32];     // ChaCha20, bridge -> origin
uint8_t receiveKey[32];  // ChaCha20, origin -> bridge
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

// ---------- crypto ----------

using namespace cloudcrypto;

void randomNonce(char out[33]) {
  uint8_t bytes[16];
  ESP.random(bytes, sizeof(bytes));
  toHex(bytes, sizeof(bytes), out);
}


// ---------- sending ----------

// Encrypts `body` in place, tags it and sends it (docs/cloud.md §2). A frame
// that does not leave would desynchronise the counters, so a failed write
// drops the link; the next connection starts a fresh session.
bool sendSigned(String& body) {
  if (!authed) return false;
  uint8_t* data = reinterpret_cast<uint8_t*>(body.begin());
  uint32_t counter = sentFrames++;
  chacha(sendKey, counter, data, body.length());
  uint8_t tag[FRAME_TAG];
  frameTag(sessionKey, 'd', counter, data, body.length(), tag);
  if (ws.sendBinary(tag, sizeof(tag), data, body.length())) return true;
  Serial.printf("Cloud: send failed (%u bytes, heap %u)\n", (unsigned)body.length(),
                (unsigned)ESP.getFreeHeap());
  ws.stop();
  return false;
}

void sendDevices() {
  // Building the list needs ~2 KB; wait for the heap rather than fail a send.
  if (ESP.getFreeHeap() < LOW_HEAP) return;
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
    handshakeMac(homeKey, "lh1|dev|", serverNonce, deviceNonce, mac);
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
    ws.sendText(out);
  } else if (strcmp(type, "welcome") == 0) {
    uint8_t mac[32];
    handshakeMac(homeKey, "lh1|srv|", deviceNonce, serverNonce, mac);
    char expected[65];
    toHex(mac, sizeof(mac), expected);
    const char* got = doc["mac"] | "";
    if (strlen(got) != 64 || !equalConstantTime(got, expected, 64)) {
      Serial.println("Cloud: origin failed to authenticate");
      ws.stop();
      return;
    }
    handshakeMac(homeKey, "lh1|session|", serverNonce, deviceNonce, sessionKey);
    directionKey(sessionKey, 'd', sendKey);
    directionKey(sessionKey, 's', receiveKey);
    authed = true;
    sentFrames = receivedFrames = 0;
    backoff = BACKOFF_MIN_MS;
    state = State::Online;
    Serial.println("Cloud: online");
    sendDevices();
  } else if (strcmp(type, "reject") == 0) {
    Serial.printf("Cloud: rejected (%s)\n", (const char*)(doc["reason"] | "?"));
    state = State::Rejected;
    backoff = REJECTED_RETRY_MS;
    ws.stop();
  }
}

// Checks and decrypts a sealed frame from the origin (in place).
void handleFrame(String& frame) {
  size_t len = frame.length();
  uint8_t* data = reinterpret_cast<uint8_t*>(frame.begin());
  uint8_t tag[FRAME_TAG];
  if (len >= FRAME_TAG) frameTag(sessionKey, 's', receivedFrames, data + FRAME_TAG, len - FRAME_TAG, tag);
  if (len < FRAME_TAG ||
      !equalConstantTime(reinterpret_cast<const char*>(tag), reinterpret_cast<const char*>(data), FRAME_TAG)) {
    Serial.println("Cloud: bad frame signature");
    ws.stop();
    return;
  }
  chacha(receiveKey, receivedFrames++, data + FRAME_TAG, len - FRAME_TAG);
  JsonDocument doc;
  if (deserializeJson(doc, reinterpret_cast<const char*>(data + FRAME_TAG), len - FRAME_TAG)) return;
  JsonObjectConst m = doc.as<JsonObjectConst>();
  const char* type = m["t"] | "";
  if (strcmp(type, "cmd") == 0) {
    handleCommand(m);
  } else if (strcmp(type, "sync") == 0) {
    dirty = true;
  }
}

// The link went down (or a connect failed): forget the session, back off.
void linkDown() {
  if (authed) Serial.println("Cloud: disconnected");
  ws.stop();
  linkUp = false;
  authed = false;
  for (auto& p : pending) p.used = false;
  if (state == State::Online) state = State::Connecting;
  nextAttemptAt = millis() + backoff;
  if (state != State::Rejected) backoff = min(backoff * 2, BACKOFF_MAX_MS);
}

void attemptConnect() {
  uint32_t heap = ESP.getFreeHeap();
  uint32_t started = millis();
  if (!ws.connect(host, port, "/api/v1/hub")) {
    Serial.printf("Cloud: %s (heap %u, %u ms)\n", ws.lastError().c_str(), (unsigned)heap,
                  (unsigned)(millis() - started));
    linkDown();
    return;
  }
  Serial.printf("Cloud: connected in %u ms (heap %u before, %u now)\n", (unsigned)(millis() - started),
                (unsigned)heap, (unsigned)ESP.getFreeHeap());
  linkUp = true;
  authed = false;
  connectedAt = millis();
  if (state != State::Rejected) state = State::Connecting;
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
    if (cloudcrypto::hexValue(s[i]) < 0) return false;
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

  // The hub link is a plain WebSocket: TLS needs ~18 KB of heap that a mesh
  // bridge does not have. The protocol encrypts and authenticates every frame
  // itself. "https://host[:port]" → ws://host:80 (the origin answers the hub
  // path over HTTP too); "http://host[:port]" → that port (default 80).
  bool https = strncmp(settings.cloudOrigin, "https://", 8) == 0;
  String hostName(settings.cloudOrigin + (https ? 8 : 7));
  uint16_t portNumber = 80;
  int colon = hostName.indexOf(':');
  if (colon > 0) {
    if (!https) portNumber = (uint16_t)hostName.substring(colon + 1).toInt();
    hostName.remove(colon);
  }
  host = hostName;
  port = portNumber;
  state = State::Wifi;
  Serial.printf("Cloud: origin %s home %s\n", settings.cloudOrigin, settings.cloudHome);
}

void cloudLoop() {
  if (!enabled) return;
  if (WiFi.status() != WL_CONNECTED) {
    if (state != State::Rejected) state = State::Wifi;
    if (linkUp) linkDown();
    return;
  }
  if (state == State::Wifi) state = State::Connecting;
  if (!linkUp) {
    // A connect blocks for the TCP + TLS handshake (a few seconds); keep the
    // motor smooth by never starting one while it moves.
    if ((int32_t)(millis() - nextAttemptAt) < 0 || deviceActive()) return;
    attemptConnect();
    return;
  }
  if (!ws.connected()) {
    linkDown();
    return;
  }
  String message;
  bool binary = false;
  for (int i = 0; i < 4 && linkUp && ws.poll(message, binary); i++) {
    if (authed && binary) {
      handleFrame(message);
    } else if (!authed && !binary) {
      handleHandshake(message.c_str());
    } else {
      ws.stop();  // a text frame after the handshake, or binary before it
    }
  }
  if (!linkUp) return;
  if (!ws.connected()) {
    linkDown();
    return;
  }
  if (!authed) {
    if (millis() - connectedAt > HANDSHAKE_TIMEOUT_MS) {
      Serial.println("Cloud: handshake timed out");
      linkDown();
    }
    return;
  }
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
