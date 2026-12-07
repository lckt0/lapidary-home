// Interface every Lapidary Home device type implements. The node layer
// (mesh, web, protocol) only talks to this interface, so a new device type
// (light, relay, sensor...) is a new class plus one line in main.cpp.
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>

class Device {
 public:
  virtual ~Device() = default;

  // Protocol "type" string, e.g. "curtain".
  virtual const char* type() const = 0;

  virtual void begin() = 0;
  // Called on every loop pass; must never block.
  virtual void update() = 0;

  // Runs a device command. Sets `known` to false for commands this device
  // does not understand. Returns nullptr on success, otherwise an error code
  // from docs/protocol.md.
  virtual const char* command(const String& cmd, JsonObjectConst args, bool& known) = 0;

  // Writes the device state object of announce/state messages.
  virtual void fillState(JsonObject state) const = 0;

  // True once after the state changed in a way other nodes should see.
  virtual bool takeStateChanged() = 0;
  // True while the device is moving and should send periodic updates.
  virtual bool isActive() const = 0;
  // Brings the device to a safe stop (before OTA, restart, Wi-Fi scans).
  virtual void halt() = 0;
};
