// Node layer shared by main.cpp and the web server.
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>
#include <IPAddress.h>

#include "protocol.h"

uint32_t selfId();
IPAddress apIp();

// Fills `doc` with this node's and every known remote device's description.
void buildDeviceList(JsonDocument& doc);

// Runs a node or device command on this node. Returns nullptr on success,
// otherwise an error code.
const char* runLocalCommand(const String& cmd, JsonObjectConst args);

// Queues a command for another node (or BROADCAST_ID for all nodes). It is
// sent from the main loop. Returns the sequence number to poll.
uint32_t queueRemoteCommand(uint32_t to, const String& cmd, JsonObjectConst args);

const lhp::CommandResult* findResult(uint32_t seq);

void scheduleRestart(uint32_t delayMs);
// True if this node is configured as the home Wi-Fi bridge.
bool bridgeMode();
// True while the device moves (no blocking work then).
bool deviceActive();
// Stops the device right away (before a firmware update).
void haltDevice();
