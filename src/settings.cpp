#include "settings.h"

#include <EEPROM.h>

#include "config.h"

Settings settings;

namespace {

constexpr uint32_t SETTINGS_MAGIC = 0x4C484D31;  // "LHM1"
Settings lastSaved;

uint32_t checksumOf(const Settings& s) {
  const uint8_t* p = reinterpret_cast<const uint8_t*>(&s);
  uint32_t sum = 2166136261u;  // FNV-1a
  for (size_t i = 0; i < offsetof(Settings, checksum); i++) {
    sum = (sum ^ p[i]) * 16777619u;
  }
  return sum;
}

void applyDefaults() {
  memset(&settings, 0, sizeof(settings));
  settings.magic = SETTINGS_MAGIC;
  copyString(settings.name, sizeof(settings.name), LH_DEFAULT_DEVICE_NAME);
  copyString(settings.meshSsid, sizeof(settings.meshSsid), LH_DEFAULT_MESH_SSID);
  copyString(settings.meshPassword, sizeof(settings.meshPassword), LH_DEFAULT_MESH_PASSWORD);
  settings.meshChannel = LH_DEFAULT_MESH_CHANNEL;
  settings.maxSpeed = SPEED_DEFAULT;
  settings.accel = ACCEL_DEFAULT;
  settings.lastDirection = -1;  // so the first button press opens
}

}  // namespace

void copyString(char* dest, size_t size, const char* src) {
  strncpy(dest, src ? src : "", size - 1);
  dest[size - 1] = '\0';
}

void loadSettings() {
  EEPROM.begin(sizeof(Settings));
  EEPROM.get(0, settings);
  if (settings.magic != SETTINGS_MAGIC || settings.checksum != checksumOf(settings)) {
    applyDefaults();
  }
  settings.name[sizeof(settings.name) - 1] = '\0';
  settings.meshSsid[sizeof(settings.meshSsid) - 1] = '\0';
  settings.meshPassword[sizeof(settings.meshPassword) - 1] = '\0';
  settings.bridgeSsid[sizeof(settings.bridgeSsid) - 1] = '\0';
  settings.bridgePassword[sizeof(settings.bridgePassword) - 1] = '\0';
  if (settings.meshChannel < 1 || settings.meshChannel > 13) settings.meshChannel = LH_DEFAULT_MESH_CHANNEL;
  settings.maxSpeed = constrain(settings.maxSpeed, SPEED_MIN, SPEED_MAX);
  settings.accel = constrain(settings.accel, ACCEL_MIN, ACCEL_MAX);
  if (settings.lastDirection != 1) settings.lastDirection = -1;
  settings.checksum = checksumOf(settings);
  lastSaved = settings;
}

void saveSettings() {
  settings.checksum = checksumOf(settings);
  if (memcmp(&settings, &lastSaved, sizeof(Settings)) == 0) return;  // spare the flash
  EEPROM.put(0, settings);
  EEPROM.commit();
  lastSaved = settings;
}
