// Motorised curtain: 28BYJ-48 stepper on a ULN2003 board plus a push button.
//
// Position model: 0 steps = fully closed, `travel` steps = fully open.
// Travel is calibrated by jogging to each end and saving it.
#pragma once

#include <AccelStepper.h>

#include "device.h"

class Curtain : public Device {
 public:
  const char* type() const override;
  void begin() override;
  void update() override;
  const char* command(const String& cmd, JsonObjectConst args, bool& known) override;
  void fillState(JsonObject state) const override;
  bool takeStateChanged() override;
  bool isActive() const override;
  void halt() override;

 private:
  void createStepper(long position);
  bool isCalibrated() const;
  int percentOpen() const;
  void moveTo(long target, bool clampToLimits = true);
  void stop();
  void onButtonPress();
  void pollButton();

  const char* setClosed();
  const char* setOpen();
  const char* applySettings(JsonObjectConst args);

  AccelStepper* stepper_ = nullptr;
  bool outputsOn_ = false;
  bool changed_ = true;

  bool buttonLevel_ = HIGH;
  uint32_t buttonChangedAt_ = 0;
  bool buttonHandled_ = true;
};
