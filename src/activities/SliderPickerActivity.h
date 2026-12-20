#pragma once

#include <I18nKeys.h>

#include <functional>
#include <string>

#include "MappedInputManager.h"
#include "activities/Activity.h"
#include "util/ButtonNavigator.h"

// Generic slider picker (0–N range, configurable label, suffix, zero label).
// Returns a PercentResult containing the selected value.
class SliderPickerActivity : public Activity {
 public:
  struct Config {
    StrId titleId;  // Heading shown at top
    StrId hintId;   // Step hint shown below slider
    int minValue = 0;
    int maxValue = 100;
    int initialValue = 0;
    // Suffix appended after the numeric display (e.g. " min", " pages").
    std::string suffix;
    // Label used instead of the numeric value when value == minValue.
    // Empty string = show numeric value even at min.
    std::string zeroLabel;
    // Same idea as zeroLabel, just for the max value
    std::string maxLabel;
    // Applied as the value moves, so a setting the reader can SEE is judged by looking at it
    // rather than by reading a number and guessing. Empty for settings with nothing to show
    // (a sleep timeout has no preview).
    //
    // The picker never persists what it previews: the caller still applies-and-saves on
    // confirm, and undoes the preview on cancel. Keeping it that way is what makes Back a
    // real cancel rather than a save of whatever the value happened to be.
    std::function<void(int)> onPreview;
    // A bar that runs right to left (a book whose pages turn that way): the fill and knob grow from the right, Left
    // steps +1 and Right -1 with the hints swapped to match, and a finger at x means the value at its mirror.
    bool reversed = false;
  };

  explicit SliderPickerActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, Config config)
      : Activity("SliderPicker", renderer, mappedInput),
        value(std::max(config.minValue, std::min(config.maxValue, config.initialValue))),
        cfg(std::move(config)) {}

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
#if CP_TOUCH_UI
  // The slider follows a finger sideways, from the left edge too.
  bool backsOutOnEdgeSwipe() const override { return false; }
  // The slider follows a finger: a drag along it is not the swipe a gesture is bound to.
  bool keepsTouchContacts() const override { return true; }
#endif

 private:
  int value;
  Config cfg;
  ButtonNavigator buttonNavigator;

  void finishSelection(bool confirm);
  void adjustValue(int delta);
  // Move straight to `newValue` (a tap or drag names a value outright rather than a step).
  // Repaints only when the value actually changed — see handleSliderTouch().
  void setValue(int newValue);

  // Tap or drag on the bar. Returns true when the touch was consumed. Inert on non-touch boards.
  bool handleSliderTouch();
};
