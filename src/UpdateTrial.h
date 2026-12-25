#pragma once

/// A firmware update is on trial until its first screen is drawn. A crash, a hang or a power loss before that brings
/// the firmware from before the update back with the next start: ESP-IDF's bootloader starts a new app once and takes
/// the other slot when nobody confirmed it (CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE). Arduino's start-up code confirms
/// every app before setup() runs, which made that useless; verifyRollbackLater() (UpdateTrial.cpp) keeps it from doing
/// so.
///
/// What it cannot see: a screen that was drawn and does not show, or a fault that comes later.
namespace update_trial {

/// How many restarts and sleeps of the firmware's own (forgive(), below) one trial survives. An update that never gets
/// further, because it takes every start for an accidental one, would otherwise keep the old firmware away for good.
constexpr int kForgivenStops = 5;

/// Start of setup(): is the running firmware an update on trial? From here on a restart of the firmware's own puts the
/// update back to "not yet started", so only a crash, a hang or a power loss uses the trial up.
void begin();

/// Whether the running firmware still waits for confirm().
bool running();

/// The first screen is drawn: the update stays. Without a trial it does nothing.
void confirm();

/// Before deep sleep: like a restart of its own, no sign of a bad update. An X3 or X4 cuts its power there.
void beforeSleep();

/// The update cannot work here and says so itself: true when the next restart brings the old firmware back, which the
/// caller then makes. False without a trial.
bool giveUp();

/// Whether an update gave way to the running firmware; true until forgetGivenWay().
bool gaveWay();
void forgetGivenWay();

}  // namespace update_trial
