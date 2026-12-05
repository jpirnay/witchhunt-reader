#pragma once

#include <cstdint>

#include "WakeGate.h"

// The power-button watch of the X3/X4 sleep-events boot: a WakeWatch fed from an esp_timer every
// WakeGate::POLL_INTERVAL_MS, so a press is judged as it happens while the boot blocks in a connect or a request.
// Without the timer (it could not be created) the pin is read whenever accepted() is asked, as the boot watched before.
// The pin is read as setup()'s wake gate configured it (HalGPIO::verifyPowerButtonWakeup()).
namespace PowerWatch {

// Starts watching. releasedAtStart: the button was up when the boot began, so any press is new (FreshPress). False
// when the timer could not start (then accepted() reads the pin itself).
bool start(WakeGate::Gestures gestures, uint16_t requiredMs, bool releasedAtStart);

// Stops the timer. What was seen stays readable; nothing more is read.
void stop();

// True once a press the gestures accept was made. Cheap enough for a wait loop, and safe from any task.
bool accepted();

// The accepted press's verdict; NotPressed before one.
WakeGate::Verdict verdict();

// Presses the gestures refused so far, and the last one's verdict.
unsigned refusals();
WakeGate::Verdict lastRefusal();

}  // namespace PowerWatch
