// Persistent node settings, stored in the emulated EEPROM sector.
#pragma once

#include <Arduino.h>

struct Settings {
  uint32_t magic;
  // node / mesh
  char name[33];            // user-editable device name, UTF-8
  char meshSsid[33];
  char meshPassword[64];
  uint8_t meshChannel;
  char bridgeSsid[33];      // empty = not a bridge
  char bridgePassword[65];
  // curtain
  int32_t position;         // last known position, saved when the motor stops
  int32_t travel;           // steps from closed to open; 0 = not calibrated
  uint16_t maxSpeed;        // half-steps per second
  uint16_t accel;           // half-steps per second^2
  uint8_t invert;           // reverse the motor direction
  int8_t lastDirection;     // +1 = last move was opening, -1 = closing
  uint8_t reserved[6];
  // cloud (bridge node only), see docs/cloud.md
  char cloudOrigin[96];     // "https://host[:port]", empty = cloud off
  char cloudHome[17];       // 16 lowercase hex
  char cloudKey[65];        // 64 lowercase hex
  uint32_t checksum;
};

extern Settings settings;

void loadSettings();
// Writes the sector only if something changed since the last save.
void saveSettings();
// Copies a string into a fixed buffer, always NUL-terminated.
void copyString(char* dest, size_t size, const char* src);
