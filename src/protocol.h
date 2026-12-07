// Lapidary Home Protocol (LHP) v1: JSON messages carried by painlessMesh.
// See docs/protocol.md for the message reference.
#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>

#include "config.h"

namespace lhp {

constexpr int VERSION = 1;

// Message types ("t" field).
constexpr char MSG_ANNOUNCE[] = "announce";
constexpr char MSG_STATE[] = "state";
constexpr char MSG_QUERY[] = "query";
constexpr char MSG_COMMAND[] = "cmd";
constexpr char MSG_RESULT[] = "result";

// Destination id that addresses every node.
constexpr uint32_t BROADCAST_ID = 0;

// One remote device as last reported by its announce/state messages.
struct DeviceEntry {
  bool used = false;
  uint32_t id = 0;
  String type;
  String name;
  String firmware;
  String state;  // raw JSON object
  String node;   // raw JSON object
  uint32_t lastSeen = 0;
};

class DeviceTable {
 public:
  // Applies an announce message (full description).
  void applyAnnounce(uint32_t id, JsonObjectConst msg);
  // Applies a state message. Returns false if the device is unknown, in
  // which case the caller should query it for a full announce.
  bool applyState(uint32_t id, JsonObjectConst msg);
  void touch(uint32_t id);
  // Drops devices that have been silent for DEVICE_FORGET_MS.
  void prune();
  bool isFresh(const DeviceEntry& entry) const;

  const DeviceEntry* begin() const { return entries_; }
  const DeviceEntry* end() const { return entries_ + MAX_DEVICES; }

 private:
  DeviceEntry* find(uint32_t id);
  DeviceEntry* findOrCreate(uint32_t id);
  DeviceEntry entries_[MAX_DEVICES];
};

// Results of commands sent to other nodes, kept briefly so the web UI can
// poll them.
struct CommandResult {
  uint32_t seq = 0;
  uint32_t target = 0;
  uint32_t sentAt = 0;
  bool done = false;
  bool ok = false;
  String error;
};

class ResultLog {
 public:
  void addPending(uint32_t seq, uint32_t target);
  void complete(uint32_t seq, uint32_t from, bool ok, const char* error);
  const CommandResult* find(uint32_t seq) const;

 private:
  static constexpr size_t SIZE = 8;
  CommandResult results_[SIZE];
  size_t next_ = 0;
};

}  // namespace lhp
