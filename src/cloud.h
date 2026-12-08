// Origin link of the bridge node (docs/cloud.md §2): one WebSocket to the
// origin that carries the device list up and commands down. Every frame after
// the handshake is signed with a per-connection key derived from the home key.
#pragma once

#include <Arduino.h>

// Starts the link if this node is a bridge with an origin configured.
void cloudBegin();
// Called from loop(); never starts a (blocking) connect while a motor moves.
void cloudLoop();
// Something in the device list changed; the origin gets a fresh list soon.
void cloudMarkDirty();
// "off", "wifi", "connecting", "online" or "rejected".
const char* cloudState();

bool validCloudOrigin(const char* origin);
bool validHex(const char* s, size_t len);
