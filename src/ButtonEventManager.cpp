#include "ButtonEventManager.h"

#include <cstddef>
#include <iterator>

#include "CrossPointSettings.h"
#include "util/DoubleActionWait.h"

// Required for constexpr array out-of-class definition (C++14).
constexpr ButtonEventManager::Button ButtonEventManager::ALL_BUTTONS[ButtonEventManager::NUM_BUTTONS];

int ButtonEventManager::buttonToIndex(const Button button) {
  for (int i = 0; i < NUM_BUTTONS; i++) {
    if (ALL_BUTTONS[i] == button) {
      return i;
    }
  }
  return -1;
}

ButtonEventManager::Button ButtonEventManager::pairedAlias(const Button button) {
  switch (button) {
    case Button::Up:
      return Button::PageBack;
    case Button::PageBack:
      return Button::Up;
    case Button::Down:
      return Button::PageForward;
    case Button::PageForward:
      return Button::Down;
    default:
      return button;
  }
}

// Both names of an aliased pair must answer the same, because they are one physical
// button driving two FSMs. If they disagreed, one name would fire Short immediately
// while the other waited out the double-click window, and an activity accepting either
// name would act on the un-delayed event — silently defeating the configured double
// action. That is why Up/Down resolve to the PageBack/PageForward settings (there are
// no separate btnDoubleUp/Down) and why the forced mask is tested across the pair.
bool ButtonEventManager::hasDoubleAction(const Button button) const {
  if (doubleForced(button)) {
    return true;
  }
  const uint8_t action = configuredDoubleAction(button);
  // On a screen that does not take it, a reader-only double action falls through as the press it is, so there is
  // nothing to wait for (the default PAGE_BACK_10 / PAGE_FORWARD_10 on Left/Right). Asked under the name the action
  // is set for, so both names of a pair get one answer.
  const Button named = button == Button::Up || button == Button::Down ? pairedAlias(button) : button;
  const bool screenTakes = readerActionQuery == nullptr || readerActionQuery(action, named);
  return doubleActionNeedsWait(action != CrossPointSettings::BTN_DEFAULT,
                               CrossPointSettings::isReaderScopedAction(action), screenTakes);
}

uint8_t ButtonEventManager::configuredAction(const Button button, const PressType type) {
  using S = CrossPointSettings;
  struct Row {
    Button button;
    uint8_t S::* press[3];  // by PressType: Short, Double, Long
  };
  // One row per Button, at its value.
  static constexpr Row ROWS[] = {
      {Button::Back, {&S::btnShortBack, &S::btnDoubleBack, &S::btnLongBack}},
      {Button::Confirm, {&S::btnShortConfirm, &S::btnDoubleConfirm, &S::btnLongConfirm}},
      {Button::Left, {&S::btnShortLeft, &S::btnDoubleLeft, &S::btnLongLeft}},
      {Button::Right, {&S::btnShortRight, &S::btnDoubleRight, &S::btnLongRight}},
      {Button::Up, {}},
      {Button::Down, {}},
      // No long press, on purpose. The power-hold timer in main.cpp sleeps the device at getPowerButtonDuration()
      // (400 ms), long before LONG_PRESS_MS (1000 ms) could emit a Long for Power. btnLongPower survives only as the
      // settings screen's way of stating "Long press: Sleep" (SettingsList.h gives it that single option and no
      // selector); dispatching it would imply it were configurable.
      {Button::Power, {&S::btnShortPower, &S::btnDoublePower, nullptr}},
      {Button::PageBack, {&S::btnShortPageBack, &S::btnDoublePageBack, &S::btnLongPageBack}},
      {Button::PageForward, {&S::btnShortPageForward, &S::btnDoublePageForward, &S::btnLongPageForward}},
  };
  static_assert(std::size(ROWS) == NUM_BUTTONS, "one row per Button");
  static_assert(
      [] {
        for (size_t i = 0; i < std::size(ROWS); ++i) {
          if (static_cast<size_t>(ROWS[i].button) != i) return false;
        }
        return true;
      }(),
      "ROWS must be in Button order: a button's row is read at its value");
  static_assert(static_cast<int>(PressType::Short) == 0 && static_cast<int>(PressType::Double) == 1 &&
                    static_cast<int>(PressType::Long) == 2,
                "Row::press is indexed by PressType");

  const auto row = static_cast<size_t>(button);
  if (row >= std::size(ROWS)) return S::BTN_DEFAULT;
  const auto field = ROWS[row].press[static_cast<int>(type)];
  return field != nullptr ? SETTINGS.*field : S::BTN_DEFAULT;
}

uint8_t ButtonEventManager::keyShortAction(const Button button) {
  const Button named = button == Button::Up || button == Button::Down ? pairedAlias(button) : button;
  return configuredAction(named, PressType::Short);
}

uint8_t ButtonEventManager::configuredDoubleAction(const Button button) {
  // Up and Down answer with their PageBack/PageForward twin's setting, which configuredAction() keeps for the twin.
  const Button named = button == Button::Up || button == Button::Down ? pairedAlias(button) : button;
  return configuredAction(named, PressType::Double);
}

ButtonEventManager::PressLog ButtonEventManager::pressLog(const Button button) const {
  const int idx = buttonToIndex(button);
  if (idx < 0) return {};
  const PerButton& s = buttons[idx];
  return {s.pressCount, s.loggedPressMs, s.priorLoggedPressMs};
}

void ButtonEventManager::pushEvent(const Button button, const PressType type, const unsigned long pressMs,
                                   const bool shortWentAhead) {
  const int next = (eventTail + 1) % EVENT_BUF;
  // Full means a screen that polls has left its events here. A press that waits on this queue to
  // reach that screen must not be the one given up (MappedInputManager::setConfirmWaitsForGesture).
  if (next == eventHead) eventHead = (eventHead + 1) % EVENT_BUF;
  eventBuf[eventTail] = {.button = button, .type = type, .pressMs = pressMs, .shortWentAhead = shortWentAhead};
  eventTail = next;
}

void ButtonEventManager::pushEventFront(const ButtonEvent& event) {
  const int prev = (eventHead - 1 + EVENT_BUF) % EVENT_BUF;
  if (prev == eventTail) return;  // buffer full
  eventHead = prev;
  eventBuf[eventHead] = event;
}

bool ButtonEventManager::isShortPending(const Button button) const {
  const int idx = buttonToIndex(button);
  if (idx < 0) return false;
  return buttons[idx].gesture.shortPending();
}

bool ButtonEventManager::isGestureInFlight() const { return eventHead != eventTail || isMidGesture(); }

bool ButtonEventManager::isMidGesture() const {
  for (const auto& b : buttons) {
    if (b.gesture.midGesture()) return true;
  }
  return false;
}

bool ButtonEventManager::consumeEvent(ButtonEvent& out) {
  if (eventHead == eventTail) return false;
  out = eventBuf[eventHead];
  eventHead = (eventHead + 1) % EVENT_BUF;
  return true;
}

void ButtonEventManager::drain() {
  for (auto& b : buttons) {
    b.gesture.reset();
    b.loggedPressMs = 0;
    b.priorLoggedPressMs = 0;
    b.pressCount = 0;
  }
  eventHead = eventTail = 0;
  // Drop edges the sampler queued for the outgoing activity so they don't bleed in.
  input.flushRawEdges();
  // Queued touch events go the same way and for the same reason. They are not
  // button events, so this class has no other business with them — but drain()
  // is the transition hook every caller already reaches for, and a tap or pinch
  // made on the screen being left must not fire on the one being entered. Inert
  // on boards without touch.
  input.flushTouchEvents();
}

namespace {

enum class PageStep : uint8_t { None, Back, Forward };

// The page a Short turns with `action` on `button` (named as the settings name it: PageBack, not Up): a page turn set
// on it, or the reader's own turn on a page key left at its default.
PageStep shortStep(const MappedInputManager::Button button, const uint8_t action) {
  using B = MappedInputManager::Button;
  switch (action) {
    case CrossPointSettings::BTN_PAGE_BACK:
      return PageStep::Back;
    case CrossPointSettings::BTN_PAGE_FORWARD:
      return PageStep::Forward;
    case CrossPointSettings::BTN_DEFAULT:
      if (button == B::Left || button == B::PageBack) return PageStep::Back;
      if (button == B::Right || button == B::PageForward) return PageStep::Forward;
      return PageStep::None;
    default:
      return PageStep::None;
  }
}

PageStep jumpStep(const uint8_t action) {
  switch (action) {
    case CrossPointSettings::BTN_PAGE_BACK_10:
      return PageStep::Back;
    case CrossPointSettings::BTN_PAGE_FORWARD_10:
      return PageStep::Forward;
    default:
      return PageStep::None;
  }
}

}  // namespace

bool ButtonEventManager::shortGoesAheadOfDouble(const Button button) {
  // Up and Down under their twins' names, as configuredDoubleAction() reads them: one physical key, one policy.
  const Button named = button == Button::Up || button == Button::Down ? pairedAlias(button) : button;
  const PageStep turns = shortStep(named, configuredAction(named, PressType::Short));
  return turns != PageStep::None && turns == jumpStep(configuredDoubleAction(named));
}

PressGesture::DoublePolicy ButtonEventManager::doublePolicy(const Button button) const {
  if (!hasDoubleAction(button)) return PressGesture::DoublePolicy::None;
  // A double forced on (forceDoubleAction) is the screen's own, whatever the settings say.
  if (!doubleForced(button) && shortGoesAheadOfDouble(button)) return PressGesture::DoublePolicy::ShortAhead;
  return PressGesture::DoublePolicy::WaitForDouble;
}

void ButtonEventManager::applyEdge(const int idx, const Button btn, const bool pressed, const unsigned long t) {
  PerButton& s = buttons[idx];
  // Count and time every press-down edge before the state machine has its say: pressLog() has to
  // answer for taps the FSM folds away (a second press inside the double window) or classifies
  // without recording (an immediate Short).
  if (pressed) {
    s.priorLoggedPressMs = s.loggedPressMs;
    s.loggedPressMs = t;
    s.pressCount++;
  }
  // onEdge() reads the policy at a first release only, so a press need not ask the settings for it.
  const auto policy = pressed ? PressGesture::DoublePolicy::None : doublePolicy(btn);
  pushEmitted(btn, s.gesture.onEdge(pressed, t, policy));
}

void ButtonEventManager::update() {
  // 1) Replay every debounced edge the sampler captured since the last tick, in
  //    order, each with its own timestamp. Processing edges discretely (rather
  //    than sampling instantaneous wasPressed/wasReleased) means a press+release
  //    that both landed inside one slow loop iteration is still classified.
  HalGPIO::ButtonEdge edge;
  while (input.popRawEdge(edge)) {
    for (int i = 0; i < NUM_BUTTONS; i++) {
      const Button btn = ALL_BUTTONS[i];
      if (input.rawIndex(btn) != edge.button) {
        continue;
      }
      applyEdge(i, btn, edge.pressed, edge.timeMs);
    }
  }

  // 2) Time-based transitions that no edge will deliver: long-press-while-held and
  //    double-click-window expiry.
  const unsigned long now = millis();
  for (int i = 0; i < NUM_BUTTONS; i++) {
    pushEmitted(ALL_BUTTONS[i], buttons[i].gesture.onTime(now, input.isPressed(ALL_BUTTONS[i])));
  }
}
