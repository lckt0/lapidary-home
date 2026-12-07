#include "protocol.h"

namespace lhp {

DeviceEntry* DeviceTable::find(uint32_t id) {
  for (auto& e : entries_) {
    if (e.used && e.id == id) return &e;
  }
  return nullptr;
}

DeviceEntry* DeviceTable::findOrCreate(uint32_t id) {
  if (DeviceEntry* e = find(id)) return e;
  DeviceEntry* oldest = nullptr;
  for (auto& e : entries_) {
    if (!e.used) {
      oldest = &e;
      break;
    }
    if (!oldest || (int32_t)(e.lastSeen - oldest->lastSeen) < 0) oldest = &e;
  }
  *oldest = DeviceEntry{};
  oldest->used = true;
  oldest->id = id;
  return oldest;
}

void DeviceTable::applyAnnounce(uint32_t id, JsonObjectConst msg) {
  DeviceEntry* e = findOrCreate(id);
  e->type = msg["type"] | "";
  e->name = msg["name"] | "";
  e->firmware = msg["fw"] | "";
  e->state = "";
  serializeJson(msg["state"], e->state);
  e->node = "";
  serializeJson(msg["node"], e->node);
  e->lastSeen = millis();
}

bool DeviceTable::applyState(uint32_t id, JsonObjectConst msg) {
  DeviceEntry* e = find(id);
  if (!e) return false;
  e->state = "";
  serializeJson(msg["state"], e->state);
  e->lastSeen = millis();
  return true;
}

void DeviceTable::touch(uint32_t id) {
  if (DeviceEntry* e = find(id)) e->lastSeen = millis();
}

void DeviceTable::prune() {
  uint32_t now = millis();
  for (auto& e : entries_) {
    if (e.used && now - e.lastSeen > DEVICE_FORGET_MS) e = DeviceEntry{};
  }
}

bool DeviceTable::isFresh(const DeviceEntry& entry) const {
  return millis() - entry.lastSeen < DEVICE_OFFLINE_MS;
}

void ResultLog::addPending(uint32_t seq, uint32_t target) {
  CommandResult& r = results_[next_];
  next_ = (next_ + 1) % SIZE;
  r = CommandResult{};
  r.seq = seq;
  r.target = target;
  r.sentAt = millis();
}

void ResultLog::complete(uint32_t seq, uint32_t from, bool ok, const char* error) {
  for (auto& r : results_) {
    if (r.seq == seq && r.target == from && !r.done) {
      r.done = true;
      r.ok = ok;
      r.error = error ? error : "";
      return;
    }
  }
}

const CommandResult* ResultLog::find(uint32_t seq) const {
  for (const auto& r : results_) {
    if (r.seq == seq && seq != 0) return &r;
  }
  return nullptr;
}

}  // namespace lhp
