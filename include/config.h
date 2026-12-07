// Build-time configuration for Lapidary Home nodes.
// Values marked "default" can be changed at run time from the web UI and are
// stored on the node; these are only used on first boot or after a reset.
#pragma once

#include <Arduino.h>

#define LH_FIRMWARE_VERSION "1.0.0"

// ---------- mesh defaults ----------
// Every node in one home must share SSID, password and channel.
#define LH_DEFAULT_MESH_SSID "LapidaryHome"
#define LH_DEFAULT_MESH_PASSWORD "lapidary-home"  // WPA2: 8..63 characters
#define LH_DEFAULT_MESH_CHANNEL 6
#define LH_MESH_PORT 5555

// ---------- device defaults ----------
#define LH_DEVICE_TYPE "curtain"
#define LH_DEFAULT_DEVICE_NAME "Perde"

// mDNS host names: the bridge node answers as LH_BRIDGE_HOSTNAME.local,
// every other node as lapidary-xxxx.local (last four hex digits of its id).
#define LH_BRIDGE_HOSTNAME "lapidary-home"
#define LH_HOSTNAME_PREFIX "lapidary-"

// ---------- protocol timing ----------
constexpr uint32_t HEARTBEAT_INTERVAL_MS = 15000;   // announce period
constexpr uint32_t DEVICE_OFFLINE_MS = 40000;       // no message for this long = offline
constexpr uint32_t DEVICE_FORGET_MS = 10UL * 60000; // drop from the table after this
constexpr uint32_t STATE_MIN_INTERVAL_MS = 1000;    // state broadcasts while moving
constexpr size_t MAX_DEVICES = 16;

// Channel hunting: an isolated node scans all channels for its mesh SSID.
constexpr uint32_t CHANNEL_HUNT_FIRST_MS = 90000;
constexpr uint32_t CHANNEL_HUNT_INTERVAL_MS = 5UL * 60000;
// A new bridge waits this long for neighbours before it moves the mesh to the
// router's channel.
constexpr uint32_t CHANNEL_MIGRATION_DELAY_MS = 20000;

// ---------- curtain hardware ----------
// ULN2003 IN1..IN4. D1/D2/D5/D6 are free of boot-strap duties.
constexpr uint8_t PIN_IN1 = D1;  // GPIO5
constexpr uint8_t PIN_IN2 = D2;  // GPIO4
constexpr uint8_t PIN_IN3 = D5;  // GPIO14
constexpr uint8_t PIN_IN4 = D6;  // GPIO12
// Push button to GND (internal pull-up).
constexpr uint8_t PIN_BUTTON = D7;  // GPIO13
constexpr uint32_t BUTTON_DEBOUNCE_MS = 40;

constexpr uint16_t SPEED_MIN = 100;
constexpr uint16_t SPEED_MAX = 1200;  // half-steps/s; above this the 28BYJ-48 stalls at 5 V
constexpr uint16_t SPEED_DEFAULT = 800;
constexpr uint16_t ACCEL_MIN = 100;
constexpr uint16_t ACCEL_MAX = 3000;
constexpr uint16_t ACCEL_DEFAULT = 600;
constexpr long JOG_LIMIT = 20000;
// Within this many steps of an end the curtain counts as "at that end".
constexpr long END_TOLERANCE = 20;
