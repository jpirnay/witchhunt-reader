#pragma once

#include <atomic>

#include "MappedInputManager.h"
#include "components/UITheme.h"

// A message over a list screen, until the next key press, tap or selection change. The loop task puts it up and takes
// it down, the render task draws it.
class ListMessage {
 public:
  // `message` comes from the string table. The caller asks for the repaint.
  void show(const char* message) { message_.store(message); }
  void takeDown() { message_.store(nullptr); }

  // For handleCustomInput(). A press that moves nothing (the only row) and a tap beside the rows take the message down
  // too. True when it did, and the caller asks for the repaint. Neither is claimed: the list handles them as ever.
  bool takeDownOnInput(const MappedInputManager& mappedInput) {
    int x = 0;
    int y = 0;
    if (message_.load() == nullptr ||
        !(mappedInput.wasAnyPressed() || mappedInput.peekScreenTapIn(touchtransform::Portrait, x, y))) {
      return false;
    }
    takeDown();
    return true;
  }

  // For drawFooter(): over the finished frame, which render() ships after it (as OpdsSettingsActivity::drawFooter()).
  void draw(const GfxRenderer& renderer) const {
    if (const char* message = message_.load()) {
      GUI.drawPopup(renderer, message, /*overlayDisplayedFrame=*/false, PopupShip::Caller);
    }
  }

 private:
  std::atomic<const char*> message_{nullptr};
};
