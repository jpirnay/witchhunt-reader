#pragma once

#include "activities/Activity.h"

/// Says once, on the way to Home, that an update did not start and the firmware from before it is back
/// (update_trial::gaveWay()). Back or Confirm marks it read and goes Home.
class UpdateUndoneActivity final : public Activity {
 public:
  UpdateUndoneActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : Activity("UpdateUndone", renderer, mappedInput) {}

  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;
};
