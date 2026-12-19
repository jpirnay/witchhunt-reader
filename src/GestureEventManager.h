#pragma once

#include "CrossPointSettings.h"
#include "LongPressSpot.h"
#include "MappedInputManager.h"
#include "TouchGestures.h"

class GfxRenderer;

// Turns touch gestures into button actions, so a swipe or a pinch can carry any
// action a physical key can.
//
// The counterpart of ButtonEventManager, and deliberately shaped like it: both
// sit between an input source and main.cpp's action dispatch, and both read
// CrossPointSettings themselves rather than making the caller pass the mapping
// in.
//
// Two rules keep this from disturbing touch handling that is already
// device-validated:
//
//   * It only ever acts on a gesture the user has explicitly bound. With the
//     shipped defaults (every gesture BTN_DEFAULT) update() returns without
//     reading the contact at all, so the reader's tap zones, swipe page turns
//     and menu gesture behave exactly as they did before this class existed.
//   * When it does act, it calls suppressTouchContact() so the same contact
//     cannot ALSO reach the reader. Acting and leaving the contact live would
//     turn one tap into a gesture action plus a page turn.
//
// It reads the contact through MappedInputManager's peeks, which are pure const
// reads of state the SDK latched — nothing here consumes a tap merely by
// looking at it, which is what allows the "look, decide, then maybe suppress"
// order above.
class GestureEventManager {
 public:
  GestureEventManager(MappedInputManager& input, const GfxRenderer& renderer) : input(input), renderer(renderer) {}

  // Classify at most one gesture and report the action bound to it. Returns
  // false when nothing fired, when the board has no touch, or when the gesture
  // that fired is unbound — in the last case the contact is left untouched for
  // the activity to interpret.
  //
  // Call once per loop tick. `inReader` narrows what is considered:
  //
  //   in the reader   every gesture, because the page has no touch targets of
  //                   its own to compete with.
  //   anywhere else   swipes, two-finger gestures, and the four long-press
  //                   CORNERS. Plain taps and the five long-press ZONES belong to
  //                   the screen — a tap on a list row is that row, and a zone is
  //                   a third of the glass — but a corner is an eighth of the
  //                   shorter edge at an extremity, and outside the reader the
  //                   only other long-press consumer is the button hint strip
  //                   along the bottom. Everything else out there resolves on
  //                   taps, so the corners cost nothing and are what let the
  //                   reading light toggle mean the same thing on every screen.
  //
  // Outside the reader a gesture bound to a reader-scoped action is left
  // unclaimed rather than swallowed, exactly as the button path does.
  // mirrorLeftRight: the page reverses Left and Right, so the left/right swipe zones' directional actions swap.
  // spotAt: in the reader, what a long press off the corners lands on (Activity::longPressSpotAt()), in the held
  // orientation's logical pixels. A link stays the screen's, unclaimed; a word goes to "Long tap on text".
  // `at`: where that gesture landed, for an action that acts on what lies there; x < 0 for every other gesture.
  struct Point {
    int x = -1;
    int y = -1;
  };
  bool consumeAction(CrossPointSettings::BUTTON_ACTION& action, Point& at, bool inReader, bool mirrorLeftRight = false,
                     LongPressSpot (*spotAt)(int x, int y) = nullptr);
  bool consumeAction(CrossPointSettings::BUTTON_ACTION& action, bool inReader, bool mirrorLeftRight = false) {
    Point at;
    return consumeAction(action, at, inReader, mirrorLeftRight, nullptr);
  }

 private:
  MappedInputManager& input;
  const GfxRenderer& renderer;

  // Resolve `gesture` to its bound action. Returns false for BTN_DEFAULT, and
  // for a reader-scoped action outside the reader — both mean "not ours, leave
  // the contact alone".
  static bool boundAction(TouchGestures::Gesture gesture, CrossPointSettings::BUTTON_ACTION& action, bool inReader);
  // The "Long tap on text" binding, when it can act on a word: bound, and not to Dictionary with none chosen.
  static bool textActionApplies(CrossPointSettings::BUTTON_ACTION& action);
};
