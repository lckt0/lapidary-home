#include "curtain.h"

#include "config.h"
#include "settings.h"

const char* Curtain::type() const { return LH_DEVICE_TYPE; }

void Curtain::begin() {
  pinMode(PIN_BUTTON, INPUT_PULLUP);
  buttonLevel_ = digitalRead(PIN_BUTTON);
  createStepper(settings.position);
}

void Curtain::createStepper(long position) {
  delete stepper_;
  // HALF4WIRE wants the coil order IN1, IN3, IN2, IN4. Reversing it flips the direction.
  if (settings.invert) {
    stepper_ = new AccelStepper(AccelStepper::HALF4WIRE, PIN_IN4, PIN_IN2, PIN_IN3, PIN_IN1, false);
  } else {
    stepper_ = new AccelStepper(AccelStepper::HALF4WIRE, PIN_IN1, PIN_IN3, PIN_IN2, PIN_IN4, false);
  }
  stepper_->setMaxSpeed(settings.maxSpeed);
  stepper_->setAcceleration(settings.accel);
  stepper_->setCurrentPosition(position);
  stepper_->disableOutputs();
}

void Curtain::update() {
  stepper_->run();

  if (outputsOn_ && !stepper_->isRunning()) {
    // No holding current: the gearbox holds the curtain and the coils stay cool.
    stepper_->disableOutputs();
    outputsOn_ = false;
    settings.position = stepper_->currentPosition();
    saveSettings();  // only writes if position or direction changed
    changed_ = true;
  }

  pollButton();
}

bool Curtain::isCalibrated() const { return settings.travel > 0; }

int Curtain::percentOpen() const {
  if (!isCalibrated()) return -1;
  long pos = constrain(stepper_->currentPosition(), 0L, (long)settings.travel);
  return (int)((pos * 100 + settings.travel / 2) / settings.travel);
}

void Curtain::moveTo(long target, bool clampToLimits) {
  if (clampToLimits && isCalibrated()) {
    target = constrain(target, 0L, (long)settings.travel);
  }
  long from = stepper_->currentPosition();
  if (target != from) settings.lastDirection = target > from ? 1 : -1;
  stepper_->enableOutputs();
  outputsOn_ = true;
  stepper_->moveTo(target);
  changed_ = true;
}

void Curtain::stop() {
  stepper_->stop();  // decelerates; update() releases the coils when it settles
  changed_ = true;
}

void Curtain::halt() {
  stepper_->setCurrentPosition(stepper_->currentPosition());  // stops at once
  stepper_->disableOutputs();
  outputsOn_ = false;
  settings.position = stepper_->currentPosition();
  saveSettings();
}

bool Curtain::isActive() const { return stepper_->isRunning(); }

bool Curtain::takeStateChanged() {
  bool c = changed_;
  changed_ = false;
  return c;
}

// ---------- push button ----------
//
// Moving: stop. Idle: move opposite to the last movement; if the curtain
// already sits at that end, move the other way.

void Curtain::onButtonPress() {
  if (stepper_->isRunning()) {
    stop();
    return;
  }
  if (!isCalibrated()) return;
  long pos = stepper_->currentPosition();
  int dir = -settings.lastDirection;
  long target = dir > 0 ? settings.travel : 0;
  if (labs(pos - target) <= END_TOLERANCE) {
    dir = -dir;
    target = dir > 0 ? settings.travel : 0;
  }
  moveTo(target);
}

void Curtain::pollButton() {
  bool level = digitalRead(PIN_BUTTON);
  uint32_t now = millis();
  if (level != buttonLevel_) {
    buttonLevel_ = level;
    buttonChangedAt_ = now;
    buttonHandled_ = false;
    return;
  }
  if (level == LOW && !buttonHandled_ && now - buttonChangedAt_ > BUTTON_DEBOUNCE_MS) {
    buttonHandled_ = true;
    onButtonPress();
  }
}

// ---------- commands ----------

const char* Curtain::setClosed() {
  if (stepper_->isRunning()) return "busy";
  // Keep the open end where it is physically: shift travel by the zero offset.
  long offset = stepper_->currentPosition();
  if (isCalibrated()) settings.travel -= offset;
  if (settings.travel < 0) settings.travel = 0;
  stepper_->setCurrentPosition(0);
  settings.position = 0;
  saveSettings();
  return nullptr;
}

const char* Curtain::setOpen() {
  if (stepper_->isRunning()) return "busy";
  long pos = stepper_->currentPosition();
  if (pos <= 0) return "open_not_positive";
  settings.travel = pos;
  settings.position = pos;
  saveSettings();
  return nullptr;
}

const char* Curtain::applySettings(JsonObjectConst args) {
  if (stepper_->isRunning()) return "busy";
  if (!args["speed"].isNull()) {
    settings.maxSpeed = constrain(args["speed"].as<long>(), (long)SPEED_MIN, (long)SPEED_MAX);
  }
  if (!args["accel"].isNull()) {
    settings.accel = constrain(args["accel"].as<long>(), (long)ACCEL_MIN, (long)ACCEL_MAX);
  }
  bool recreate = false;
  if (!args["invert"].isNull()) {
    uint8_t invert = args["invert"].as<bool>() ? 1 : 0;
    if (invert != settings.invert) {
      settings.invert = invert;
      // Calibration was made with the old direction, so it no longer holds.
      settings.travel = 0;
      settings.position = 0;
      recreate = true;
    }
  }
  if (recreate) {
    createStepper(0);
  } else {
    stepper_->setMaxSpeed(settings.maxSpeed);
    stepper_->setAcceleration(settings.accel);
  }
  saveSettings();
  return nullptr;
}

const char* Curtain::command(const String& cmd, JsonObjectConst args, bool& known) {
  known = true;
  const char* error = nullptr;
  if (cmd == "open") {
    if (!isCalibrated()) return "not_calibrated";
    moveTo(settings.travel);
  } else if (cmd == "close") {
    if (!isCalibrated()) return "not_calibrated";
    moveTo(0);
  } else if (cmd == "stop") {
    stop();
  } else if (cmd == "toggle") {
    onButtonPress();
  } else if (cmd == "move") {
    if (!isCalibrated()) return "not_calibrated";
    if (!args["percent"].is<long>()) return "bad_args";
    long percent = constrain(args["percent"].as<long>(), 0L, 100L);
    moveTo(settings.travel * percent / 100);
  } else if (cmd == "jog") {
    if (!args["steps"].is<long>()) return "bad_args";
    long steps = constrain(args["steps"].as<long>(), -JOG_LIMIT, JOG_LIMIT);
    // Jog is not clamped so the ends can be moved during recalibration.
    moveTo(stepper_->targetPosition() + steps, false);
  } else if (cmd == "set_closed") {
    error = setClosed();
  } else if (cmd == "set_open") {
    error = setOpen();
  } else if (cmd == "settings") {
    error = applySettings(args);
  } else {
    known = false;
    return "unknown_cmd";
  }
  changed_ = true;
  return error;
}

void Curtain::fillState(JsonObject state) const {
  state["position"] = stepper_->currentPosition();
  state["target"] = stepper_->targetPosition();
  state["travel"] = settings.travel;
  state["percent"] = percentOpen();
  state["moving"] = stepper_->isRunning();
  state["calibrated"] = isCalibrated();
  state["lastDirection"] = settings.lastDirection;
  state["speed"] = settings.maxSpeed;
  state["accel"] = settings.accel;
  state["invert"] = settings.invert != 0;
}
