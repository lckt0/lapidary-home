#include "settings.h"

#include <EEPROM.h>

#include "config.h"

Settings settings;

namespace {

constexpr uint32_t SETTINGS_MAGIC = 0x4C484D32;     // "LHM2"
constexpr uint32_t SETTINGS_MAGIC_V1 = 0x4C484D31;  // "LHM1", firmware 1.0.x
Settings lastSaved;

// Layout written by firmware 1.0.x; read once and migrated.
struct SettingsV1 {
  uint32_t magic;
  char name[33];
  char meshSsid[33];
  char meshPassword[64];
  uint8_t meshChannel;
  char bridgeSsid[33];
  char bridgePassword[65];
  int32_t position;
  int32_t travel;
  uint16_t maxSpeed;
  uint16_t accel;
  uint8_t invert;
  int8_t lastDirection;
  uint8_t reserved[6];
  uint32_t checksum;
};

uint32_t fnv1a(const void* data, size_t len) {
  const uint8_t* p = static_cast<const uint8_t*>(data);
  uint32_t sum = 2166136261u;
  for (size_t i = 0; i < len; i++) sum = (sum ^ p[i]) * 16777619u;
  return sum;
}

uint32_t checksumOf(const Settings& s) { return fnv1a(&s, offsetof(Settings, checksum)); }

bool migrateV1() {
  SettingsV1 old;
  EEPROM.get(0, old);
  if (old.magic != SETTINGS_MAGIC_V1 || old.checksum != fnv1a(&old, offsetof(SettingsV1, checksum))) {
    return false;
  }
  memset(&settings, 0, sizeof(settings));
  settings.magic = SETTINGS_MAGIC;
  memcpy(settings.name, old.name, sizeof(old.name));
  memcpy(settings.meshSsid, old.meshSsid, sizeof(old.meshSsid));
  memcpy(settings.meshPassword, old.meshPassword, sizeof(old.meshPassword));
  settings.meshChannel = old.meshChannel;
  memcpy(settings.bridgeSsid, old.bridgeSsid, sizeof(old.bridgeSsid));
  memcpy(settings.bridgePassword, old.bridgePassword, sizeof(old.bridgePassword));
  settings.position = old.position;
  settings.travel = old.travel;
  settings.maxSpeed = old.maxSpeed;
  settings.accel = old.accel;
  settings.invert = old.invert;
  settings.lastDirection = old.lastDirection;
  return true;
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
  static_assert(sizeof(Settings) >= sizeof(SettingsV1), "EEPROM area must cover the old layout");
  EEPROM.begin(sizeof(Settings));
  EEPROM.get(0, settings);
  if (settings.magic != SETTINGS_MAGIC || settings.checksum != checksumOf(settings)) {
    if (!migrateV1()) applyDefaults();
  }
  settings.name[sizeof(settings.name) - 1] = '\0';
  settings.meshSsid[sizeof(settings.meshSsid) - 1] = '\0';
  settings.meshPassword[sizeof(settings.meshPassword) - 1] = '\0';
  settings.bridgeSsid[sizeof(settings.bridgeSsid) - 1] = '\0';
  settings.bridgePassword[sizeof(settings.bridgePassword) - 1] = '\0';
  settings.cloudOrigin[sizeof(settings.cloudOrigin) - 1] = '\0';
  settings.cloudHome[sizeof(settings.cloudHome) - 1] = '\0';
  settings.cloudKey[sizeof(settings.cloudKey) - 1] = '\0';
  if (settings.meshChannel < 1 || settings.meshChannel > 13) settings.meshChannel = LH_DEFAULT_MESH_CHANNEL;
  settings.maxSpeed = constrain(settings.maxSpeed, SPEED_MIN, SPEED_MAX);
  settings.accel = constrain(settings.accel, ACCEL_MIN, ACCEL_MAX);
  if (settings.lastDirection != 1) settings.lastDirection = -1;
  settings.checksum = checksumOf(settings);
  // A migrated sector is rewritten in the current layout right away.
  uint32_t storedMagic;
  EEPROM.get(0, storedMagic);
  if (storedMagic == SETTINGS_MAGIC_V1) {
    EEPROM.put(0, settings);
    EEPROM.commit();
  }
  lastSaved = settings;
}

void saveSettings() {
  settings.checksum = checksumOf(settings);
  if (memcmp(&settings, &lastSaved, sizeof(Settings)) == 0) return;  // spare the flash
  EEPROM.put(0, settings);
  EEPROM.commit();
  lastSaved = settings;
}
