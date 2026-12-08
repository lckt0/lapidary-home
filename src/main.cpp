// Lapidary Home node firmware: NodeMCU (ESP8266) on a painlessMesh network.
// This build carries one device, a motorised curtain.

#include <Arduino.h>
#include <ArduinoJson.h>
#include <ArduinoOTA.h>
#include <ESP8266WiFi.h>
#include <ESP8266mDNS.h>
#include <painlessMesh.h>

#include <vector>

#include "cloud.h"
#include "config.h"
#include "curtain.h"
#include "node.h"
#include "protocol.h"
#include "settings.h"
#include "web.h"

namespace {

Scheduler scheduler;
painlessMesh mesh;

Curtain curtain;
Device& device = curtain;  // the single device this node carries

lhp::DeviceTable deviceTable;
lhp::ResultLog resultLog;

struct OutgoingCommand {
  uint32_t to;
  uint32_t seq;
  String json;  // complete cmd message
  bool alsoLocal;
  String cmd;
  String argsJson;
};
std::vector<OutgoingCommand> outbox;  // filled by the web server, sent by loop()
uint32_t nextSeq = 1;

bool isBridge = false;
uint8_t migrationChannel = 0;  // non-zero: bridge moves the mesh to this channel
uint32_t restartAt = 0;
uint32_t nextHuntAt = CHANNEL_HUNT_FIRST_MS;
uint32_t lastAnnounceAt = 0;
uint32_t lastStateAt = 0;
bool stateDirty = true;
bool announceRequested = true;
bool queryRequested = true;
String hostName;

// ---------- message helpers ----------

void beginMessage(JsonDocument& doc, const char* type) {
  doc["lhp"] = lhp::VERSION;
  doc["t"] = type;
  doc["from"] = mesh.getNodeId();
}

String toJson(const JsonDocument& doc) {
  String out;
  serializeJson(doc, out);
  return out;
}

void fillNodeInfo(JsonObject node) {
  node["bridge"] = isBridge;
  node["bridgeSsid"] = settings.bridgeSsid;
  node["bridgeUp"] = isBridge && WiFi.status() == WL_CONNECTED;
  node["ap"] = mesh.getAPIP().toString();
  node["sta"] = isBridge ? WiFi.localIP().toString() : String();
  node["host"] = hostName;
  node["channel"] = WiFi.channel();
  node["meshChannel"] = settings.meshChannel;
  node["meshSsid"] = settings.meshSsid;
  node["peers"] = (uint32_t)mesh.getNodeList().size();
  node["uptime"] = millis() / 1000;
  node["heap"] = ESP.getFreeHeap();
  node["origin"] = settings.cloudOrigin;
  node["home"] = settings.cloudHome;
  node["cloud"] = cloudState();
}

void fillAnnounce(JsonDocument& doc) {
  beginMessage(doc, lhp::MSG_ANNOUNCE);
  doc["id"] = mesh.getNodeId();
  doc["type"] = device.type();
  doc["name"] = settings.name;
  doc["fw"] = LH_FIRMWARE_VERSION;
  device.fillState(doc["state"].to<JsonObject>());
  fillNodeInfo(doc["node"].to<JsonObject>());
}

void broadcastAnnounce() {
  JsonDocument doc;
  fillAnnounce(doc);
  mesh.sendBroadcast(toJson(doc));
  cloudMarkDirty();
  lastAnnounceAt = millis();
  lastStateAt = lastAnnounceAt;
  stateDirty = false;
}

void sendAnnounceTo(uint32_t to) {
  JsonDocument doc;
  fillAnnounce(doc);
  mesh.sendSingle(to, toJson(doc));
}

void broadcastState() {
  JsonDocument doc;
  beginMessage(doc, lhp::MSG_STATE);
  doc["id"] = mesh.getNodeId();
  device.fillState(doc["state"].to<JsonObject>());
  mesh.sendBroadcast(toJson(doc));
  cloudMarkDirty();
  lastStateAt = millis();
  stateDirty = false;
}

void broadcastQuery() {
  JsonDocument doc;
  beginMessage(doc, lhp::MSG_QUERY);
  mesh.sendBroadcast(toJson(doc));
}

void sendResult(uint32_t to, uint32_t seq, const char* error) {
  JsonDocument doc;
  beginMessage(doc, lhp::MSG_RESULT);
  doc["to"] = to;
  doc["seq"] = seq;
  doc["ok"] = error == nullptr;
  if (error) doc["error"] = error;
  mesh.sendSingle(to, toJson(doc));
}

// ---------- node commands ----------

bool validSsid(const char* s) { return s && strlen(s) >= 1 && strlen(s) <= 32; }
bool validPassword(const char* s) { return s && strlen(s) >= 8 && strlen(s) <= 63; }

const char* commandRename(JsonObjectConst args) {
  const char* name = args["name"] | "";
  size_t len = strlen(name);
  if (len == 0 || len >= sizeof(settings.name)) return "bad_args";
  copyString(settings.name, sizeof(settings.name), name);
  saveSettings();
  announceRequested = true;
  return nullptr;
}

// Home Wi-Fi bridge and, optionally, its origin link (docs/cloud.md §1).
const char* commandBridge(JsonObjectConst args) {
  const char* ssid = args["ssid"] | "";
  const char* password = args["password"] | "";
  if (ssid[0] != '\0') {
    if (!validSsid(ssid)) return "bad_args";
    if (strlen(password) > 64 || (password[0] != '\0' && strlen(password) < 8)) return "bad_args";
  }
  String origin;
  bool cloudGiven = !args["origin"].isNull();
  if (cloudGiven) {
    origin = args["origin"] | "";
    origin.trim();
    while (origin.endsWith("/")) origin.remove(origin.length() - 1);
    if (origin.length() > 0) {
      if (!validCloudOrigin(origin.c_str())) return "bad_args";
      if (!validHex(args["home"] | "", 16) || !validHex(args["key"] | "", 64)) return "bad_args";
    }
  }
  copyString(settings.bridgeSsid, sizeof(settings.bridgeSsid), ssid);
  copyString(settings.bridgePassword, sizeof(settings.bridgePassword), ssid[0] ? password : "");
  if (cloudGiven && origin.length() > 0) {
    copyString(settings.cloudOrigin, sizeof(settings.cloudOrigin), origin.c_str());
    copyString(settings.cloudHome, sizeof(settings.cloudHome), args["home"] | "");
    copyString(settings.cloudKey, sizeof(settings.cloudKey), args["key"] | "");
  } else if ((cloudGiven && origin.length() == 0) || ssid[0] == '\0') {
    settings.cloudOrigin[0] = settings.cloudHome[0] = settings.cloudKey[0] = '\0';
  }
  saveSettings();
  scheduleRestart(2000);
  return nullptr;
}

const char* commandMesh(JsonObjectConst args) {
  Settings next = settings;
  if (!args["ssid"].isNull()) {
    const char* ssid = args["ssid"] | "";
    if (!validSsid(ssid)) return "bad_args";
    copyString(next.meshSsid, sizeof(next.meshSsid), ssid);
  }
  if (!args["password"].isNull()) {
    const char* password = args["password"] | "";
    if (!validPassword(password)) return "bad_args";
    copyString(next.meshPassword, sizeof(next.meshPassword), password);
  }
  if (!args["channel"].isNull()) {
    long channel = args["channel"].as<long>();
    if (channel < 1 || channel > 13) return "bad_args";
    next.meshChannel = (uint8_t)channel;
  }
  settings = next;
  saveSettings();
  // Give the broadcast time to leave before the radio restarts.
  scheduleRestart(3000);
  return nullptr;
}

const char* executeCommand(const String& cmd, JsonObjectConst args) {
  if (cmd == "rename") return commandRename(args);
  if (cmd == "bridge") return commandBridge(args);
  if (cmd == "mesh") return commandMesh(args);
  if (cmd == "restart") {
    scheduleRestart(1000);
    return nullptr;
  }
  bool known = false;
  const char* error = device.command(cmd, args, known);
  stateDirty = true;
  return error;
}

// ---------- mesh callbacks ----------

void onMeshMessage(uint32_t from, String& msg) {
  JsonDocument doc;
  if (deserializeJson(doc, msg)) return;
  if ((doc["lhp"] | 0) != lhp::VERSION) return;
  JsonObjectConst m = doc.as<JsonObjectConst>();
  const char* type = m["t"] | "";

  if (strcmp(type, lhp::MSG_ANNOUNCE) == 0) {
    deviceTable.applyAnnounce(from, m);
    cloudMarkDirty();
  } else if (strcmp(type, lhp::MSG_STATE) == 0) {
    if (!deviceTable.applyState(from, m)) queryRequested = true;
    cloudMarkDirty();
  } else if (strcmp(type, lhp::MSG_QUERY) == 0) {
    deviceTable.touch(from);
    sendAnnounceTo(from);
  } else if (strcmp(type, lhp::MSG_COMMAND) == 0) {
    uint32_t to = m["to"] | 0u;
    if (to != lhp::BROADCAST_ID && to != mesh.getNodeId()) return;
    const char* error = executeCommand(m["cmd"] | "", m["args"].as<JsonObjectConst>());
    if (to != lhp::BROADCAST_ID) sendResult(from, m["seq"] | 0u, error);
  } else if (strcmp(type, lhp::MSG_RESULT) == 0) {
    if ((m["to"] | 0u) != mesh.getNodeId()) return;
    resultLog.complete(m["seq"] | 0u, from, m["ok"] | false, m["error"] | "");
  }
}

// ---------- Wi-Fi channel handling ----------

// Blocking scan for `ssid`; returns the channel of the strongest match or 0.
uint8_t findChannelOf(const char* ssid) {
  int8_t count = WiFi.scanNetworks(false, true);
  uint8_t channel = 0;
  int32_t bestRssi = -1000;
  for (int8_t i = 0; i < count; i++) {
    if (WiFi.SSID(i) == ssid && WiFi.RSSI(i) > bestRssi) {
      bestRssi = WiFi.RSSI(i);
      channel = WiFi.channel(i);
    }
  }
  WiFi.scanDelete();
  return channel;
}

// A node with no mesh peers and no phone attached looks for its mesh on
// other channels, e.g. after a bridge moved the mesh while it was off.
void huntChannel() {
  uint32_t now = millis();
  if (isBridge || (int32_t)(now - nextHuntAt) < 0) return;
  nextHuntAt = now + CHANNEL_HUNT_INTERVAL_MS;
  if (!mesh.getNodeList().empty() || WiFi.softAPgetStationNum() > 0) return;
  if (device.isActive() || WiFi.scanComplete() == WIFI_SCAN_RUNNING) return;
  uint8_t channel = findChannelOf(settings.meshSsid);
  if (channel != 0 && channel != settings.meshChannel) {
    Serial.printf("Mesh found on channel %u, switching\n", channel);
    settings.meshChannel = channel;
    saveSettings();
    scheduleRestart(500);
  }
}

// A bridge must share the router's channel. When it differs from the mesh
// channel the bridge first tells every node to move, then moves itself.
void migrateChannel() {
  if (migrationChannel == 0 || millis() < CHANNEL_MIGRATION_DELAY_MS) return;
  JsonDocument doc;
  beginMessage(doc, lhp::MSG_COMMAND);
  doc["to"] = lhp::BROADCAST_ID;
  doc["seq"] = nextSeq++;
  doc["cmd"] = "mesh";
  doc["args"]["channel"] = migrationChannel;
  mesh.sendBroadcast(toJson(doc));
  Serial.printf("Moving mesh to router channel %u\n", migrationChannel);
  settings.meshChannel = migrationChannel;
  saveSettings();
  migrationChannel = 0;
  scheduleRestart(3000);
}

// ---------- serial console ----------
// Setup and debugging over USB without joining the mesh AP (115200 baud):
//   status                                   device list and cloud state
//   {"cmd":"bridge","args":{"ssid":"..."}}   any node/device command on this node

String consoleLine;

void runConsoleLine(const String& line) {
  if (line == "status") {
    JsonDocument doc;
    buildDeviceList(doc);
    serializeJson(doc, Serial);
    Serial.println();
    return;
  }
  JsonDocument doc;
  if (deserializeJson(doc, line)) {
    Serial.println("console: expected \"status\" or {\"cmd\":...,\"args\":{...}}");
    return;
  }
  const char* error = executeCommand(doc["cmd"] | "", doc["args"].as<JsonObjectConst>());
  Serial.printf("console: %s\n", error ? error : "ok");
}

void pollConsole() {
  while (Serial.available()) {
    char c = (char)Serial.read();
    if (c == '\r') continue;
    if (c == '\n') {
      consoleLine.trim();
      if (consoleLine.length()) runConsoleLine(consoleLine);
      consoleLine = "";
    } else if (consoleLine.length() < 512) {
      consoleLine += c;
    }
  }
}

// ---------- setup ----------

void setupMesh() {
  isBridge = settings.bridgeSsid[0] != '\0';
  if (isBridge) {
    WiFi.mode(WIFI_STA);
    uint8_t routerChannel = findChannelOf(settings.bridgeSsid);
    if (routerChannel != 0 && routerChannel != settings.meshChannel) {
      migrationChannel = routerChannel;
    }
    Serial.printf("Bridge to '%s' (router channel %u)\n", settings.bridgeSsid, routerChannel);
  }

  mesh.setDebugMsgTypes(ERROR | STARTUP);
  mesh.init(settings.meshSsid, settings.meshPassword, &scheduler, LH_MESH_PORT, WIFI_AP_STA,
            settings.meshChannel);
  mesh.onReceive(&onMeshMessage);
  mesh.onNewConnection([](uint32_t) {
    announceRequested = true;
    queryRequested = true;
  });
  mesh.onChangedConnections([] { queryRequested = true; });

  char suffix[5];
  snprintf(suffix, sizeof(suffix), "%04x", (unsigned)(mesh.getNodeId() & 0xFFFF));
  hostName = isBridge ? String(LH_BRIDGE_HOSTNAME) : String(LH_HOSTNAME_PREFIX) + suffix;

  if (isBridge && migrationChannel == 0) {
    // The station joins the home router; the other nodes join this AP.
    mesh.stationManual(settings.bridgeSsid, settings.bridgePassword);
    mesh.setRoot(true);
    mesh.setContainsRoot(true);
  }
  mesh.setHostname(hostName.c_str());
}

void setupOta() {
  ArduinoOTA.setHostname(hostName.c_str());
  ArduinoOTA.setPassword(settings.meshPassword);
  ArduinoOTA.onStart([] { device.halt(); });
  ArduinoOTA.begin();  // also starts mDNS under the same host name
  MDNS.addService("http", "tcp", 80);
  MDNS.addServiceTxt("http", "tcp", "lhp", String(lhp::VERSION));
}

}  // namespace

// ---------- node.h ----------

uint32_t selfId() { return mesh.getNodeId(); }
IPAddress apIp() { return mesh.getAPIP(); }

void scheduleRestart(uint32_t delayMs) {
  restartAt = millis() + delayMs;
  if (restartAt == 0) restartAt = 1;
}

void haltDevice() { device.halt(); }

bool bridgeMode() { return isBridge; }

bool deviceActive() { return device.isActive(); }

const char* runLocalCommand(const String& cmd, JsonObjectConst args) {
  return executeCommand(cmd, args);
}

uint32_t queueRemoteCommand(uint32_t to, const String& cmd, JsonObjectConst args) {
  uint32_t seq = nextSeq++;
  JsonDocument doc;
  beginMessage(doc, lhp::MSG_COMMAND);
  doc["to"] = to;
  doc["seq"] = seq;
  doc["cmd"] = cmd;
  doc["args"] = args;
  OutgoingCommand out{to, seq, toJson(doc), to == lhp::BROADCAST_ID, cmd, String()};
  serializeJson(args, out.argsJson);
  if (to != lhp::BROADCAST_ID) resultLog.addPending(seq, to);
  outbox.push_back(std::move(out));
  return seq;
}

const lhp::CommandResult* findResult(uint32_t seq) { return resultLog.find(seq); }

void buildDeviceList(JsonDocument& doc) {
  doc["self"] = mesh.getNodeId();
  JsonArray list = doc["devices"].to<JsonArray>();

  JsonObject self = list.add<JsonObject>();
  self["id"] = mesh.getNodeId();
  self["type"] = device.type();
  self["name"] = settings.name;
  self["fw"] = LH_FIRMWARE_VERSION;
  self["online"] = true;
  self["local"] = true;
  device.fillState(self["state"].to<JsonObject>());
  fillNodeInfo(self["node"].to<JsonObject>());

  auto nodes = mesh.getNodeList();
  for (const auto& e : deviceTable) {
    if (!e.used) continue;
    bool reachable = std::find(nodes.begin(), nodes.end(), e.id) != nodes.end();
    JsonObject d = list.add<JsonObject>();
    d["id"] = e.id;
    d["type"] = e.type;
    d["name"] = e.name;
    d["fw"] = e.firmware;
    d["online"] = reachable && deviceTable.isFresh(e);
    d["local"] = false;
    d["age"] = (millis() - e.lastSeen) / 1000;
    d["state"] = serialized(e.state);
    d["node"] = serialized(e.node);
  }
}

// ---------- Arduino entry points ----------

void setup() {
  Serial.begin(115200);
  Serial.println();
  Serial.println("Lapidary Home " LH_FIRMWARE_VERSION);

  loadSettings();
  device.begin();
  setupMesh();
  setupOta();
  setupWebServer();
  cloudBegin();

  Serial.printf("Node %u, mesh '%s' channel %u, AP %s, http://%s.local\n", mesh.getNodeId(),
                settings.meshSsid, settings.meshChannel, mesh.getAPIP().toString().c_str(),
                hostName.c_str());
}

void loop() {
  // The stepper is serviced between every potentially slow step.
  device.update();
  mesh.update();
  device.update();

  uint32_t now = millis();

  for (auto& out : outbox) {
    if (out.to == lhp::BROADCAST_ID) {
      mesh.sendBroadcast(out.json);
    } else {
      mesh.sendSingle(out.to, out.json);
    }
    if (out.alsoLocal) {
      JsonDocument args;
      deserializeJson(args, out.argsJson);
      executeCommand(out.cmd, args.as<JsonObjectConst>());
    }
    device.update();
  }
  outbox.clear();

  if (device.takeStateChanged()) stateDirty = true;
  if (device.isActive() && now - lastStateAt >= STATE_MIN_INTERVAL_MS) stateDirty = true;

  if (announceRequested || now - lastAnnounceAt >= HEARTBEAT_INTERVAL_MS) {
    announceRequested = false;
    broadcastAnnounce();
    deviceTable.prune();
  } else if (stateDirty && now - lastStateAt >= 150) {
    broadcastState();
  }
  if (queryRequested) {
    queryRequested = false;
    broadcastQuery();
  }
  device.update();

  handleWebServer();
  ArduinoOTA.handle();
  device.update();

  cloudLoop();
  device.update();
  pollConsole();

  migrateChannel();
  huntChannel();

  if (restartAt != 0 && (int32_t)(now - restartAt) >= 0) {
    device.halt();
    ESP.restart();
  }
}
