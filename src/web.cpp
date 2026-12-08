// HTTP API and web UI. Any node serves the same page and can control every
// device in the mesh: commands for other nodes travel as LHP "cmd" messages.

#include "web.h"

#include <DNSServer.h>
#include <ESPAsyncWebServer.h>
#include <Updater.h>

#include "cloud.h"
#include "node.h"
#include "settings.h"
#include "web_ui_gz.h"

namespace {

AsyncWebServer server(80);
DNSServer dns;

// Form fields copied into the command arguments, with their JSON kind.
struct ArgSpec {
  const char* name;
  char kind;  // 'i' integer, 'b' boolean, 's' string
};
constexpr ArgSpec ARG_SPECS[] = {
    {"percent", 'i'}, {"steps", 'i'},    {"speed", 'i'},    {"accel", 'i'},
    {"invert", 'b'},  {"name", 's'},     {"ssid", 's'},     {"password", 's'},
    {"channel", 'i'},  {"origin", 's'},   {"home", 's'},     {"key", 's'},
};

void sendJson(AsyncWebServerRequest* request, int code, const JsonDocument& doc) {
  String body;
  serializeJson(doc, body);
  request->send(code, "application/json", body);
}

void sendError(AsyncWebServerRequest* request, int code, const char* error) {
  JsonDocument doc;
  doc["ok"] = false;
  doc["error"] = error;
  sendJson(request, code, doc);
}

void handleDevices(AsyncWebServerRequest* request) {
  JsonDocument doc;
  buildDeviceList(doc);
  sendJson(request, 200, doc);
}

void handleCommand(AsyncWebServerRequest* request) {
  if (!request->hasParam("id", true) || !request->hasParam("cmd", true)) {
    return sendError(request, 400, "bad_args");
  }
  uint32_t id = strtoul(request->getParam("id", true)->value().c_str(), nullptr, 10);
  String cmd = request->getParam("cmd", true)->value();

  JsonDocument argsDoc;
  JsonObject args = argsDoc.to<JsonObject>();
  for (const auto& spec : ARG_SPECS) {
    if (!request->hasParam(spec.name, true)) continue;
    const String& value = request->getParam(spec.name, true)->value();
    switch (spec.kind) {
      case 'i': args[spec.name] = value.toInt(); break;
      case 'b': args[spec.name] = value == "1" || value == "true"; break;
      default: args[spec.name] = value; break;
    }
  }

  JsonDocument reply;
  if (id == selfId()) {
    const char* error = runLocalCommand(cmd, args);
    reply["ok"] = error == nullptr;
    if (error) reply["error"] = error;
    return sendJson(request, error ? 409 : 200, reply);
  }
  uint32_t seq = queueRemoteCommand(id, cmd, args);
  reply["ok"] = true;
  reply["pending"] = id != lhp::BROADCAST_ID;
  reply["seq"] = seq;
  sendJson(request, 202, reply);
}

void handleResult(AsyncWebServerRequest* request) {
  if (!request->hasParam("seq")) return sendError(request, 400, "bad_args");
  uint32_t seq = strtoul(request->getParam("seq")->value().c_str(), nullptr, 10);
  const lhp::CommandResult* result = findResult(seq);
  if (!result) return sendError(request, 404, "unknown_seq");
  JsonDocument doc;
  doc["seq"] = seq;
  doc["done"] = result->done;
  if (result->done) {
    doc["ok"] = result->ok;
    if (!result->ok) doc["error"] = result->error;
  } else if (millis() - result->sentAt > 10000) {
    doc["done"] = true;
    doc["ok"] = false;
    doc["error"] = "timeout";
  }
  sendJson(request, 200, doc);
}

// Cloud settings of this node. The key only goes to clients on the node's own
// mesh AP (they know the mesh password), never to the home network side.
void handleCloud(AsyncWebServerRequest* request) {
  JsonDocument doc;
  doc["bridge"] = bridgeMode();
  doc["ssid"] = settings.bridgeSsid;
  doc["origin"] = settings.cloudOrigin;
  doc["home"] = settings.cloudHome;
  if (request->client()->localIP() == apIp()) doc["key"] = settings.cloudKey;
  doc["cloud"] = cloudState();
  sendJson(request, 200, doc);
}

// ---------- firmware upload ----------

void handleUpdateDone(AsyncWebServerRequest* request) {
  bool ok = !Update.hasError();
  JsonDocument doc;
  doc["ok"] = ok;
  if (!ok) doc["error"] = "update_failed";
  sendJson(request, ok ? 200 : 500, doc);
  if (ok) scheduleRestart(1500);
}

void handleUpdateChunk(AsyncWebServerRequest*, const String&, size_t index, uint8_t* data,
                       size_t len, bool final) {
  if (index == 0) {
    haltDevice();
    Update.runAsync(true);
    uint32_t space = (ESP.getFreeSketchSpace() - 0x1000) & 0xFFFFF000;
    if (!Update.begin(space, U_FLASH)) Update.printError(Serial);
  }
  if (!Update.hasError() && Update.write(data, len) != len) Update.printError(Serial);
  if (final && !Update.end(true)) Update.printError(Serial);
}

// Phones that join the mesh AP probe for a captive portal; send them to the UI.
void handleNotFound(AsyncWebServerRequest* request) {
  if (request->client()->localIP() == apIp() && !request->url().startsWith("/api/")) {
    request->redirect("http://" + apIp().toString() + "/");
    return;
  }
  sendError(request, 404, "not_found");
}

}  // namespace

void setupWebServer() {
  server.on("/", HTTP_GET, [](AsyncWebServerRequest* request) {
    AsyncWebServerResponse* response = request->beginResponse(200, "text/html", WEB_UI_GZ, WEB_UI_GZ_LEN);
    response->addHeader("Content-Encoding", "gzip");
    request->send(response);
  });
  server.on("/api/devices", HTTP_GET, handleDevices);
  server.on("/api/cmd", HTTP_POST, handleCommand);
  server.on("/api/result", HTTP_GET, handleResult);
  server.on("/api/cloud", HTTP_GET, handleCloud);
  server.on("/api/update", HTTP_POST, handleUpdateDone, handleUpdateChunk);
  server.onNotFound(handleNotFound);
  server.begin();

  dns.setErrorReplyCode(DNSReplyCode::NoError);
  dns.start(53, "*", apIp());
}

void handleWebServer() { dns.processNextRequest(); }
