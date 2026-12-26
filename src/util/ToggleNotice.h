#pragma once

#include <I18n.h>

#include <cstdint>

class GfxRenderer;

// A short message over the screen after a key or a gesture switched something on or off that the screen does not
// show: "Touch Lock: On". Only for those (Touch Lock, Touch Navigation, Auto Page Turn, which turns nothing until its
// interval has run). A switch whose effect is in plain sight (the reading light, Dark Mode, Bionic Reading) has none:
// the message only repeated it (#930). Drawn with GUI.drawPopup() over the frame on the panel, as a plugin's toast is:
// one partial refresh and no full one. The screen's next frame takes it away, or, when none comes, one the message
// asks for after ToggleNoticeGate::kShowMs. Loop task only.
namespace ToggleNotice {

// What was switched, by its setting's name, and whether it is on now. `afterFrame`: the switch asked for a frame of its
// own as well (Auto Page Turn: its status band may lay the page out again), which the message waits for, or that frame
// would draw over it. A newer message replaces one not shown yet.
void show(StrId name, bool on, bool afterFrame);

// How long a message in words of its own is up.
enum class Stays : uint8_t {
  Briefly,     // as long as a switch's: it says what a press chose, at a glance (the name of a reading profile)
  UntilPress,  // to be read: until a press or a tap, and painted again over a frame drawn without one (the reader's
               // clock tick, ToggleNoticeGate::Shown::untilPress)
  MustBeSeen,  // the same for what was lost and nothing else shows (a profile that was not saved): it waits as long as
               // it takes, over another screen too, and only its like replaces it
};

// A message in words of its own, of PopupLayout::MAX_LINES lines at most. `onShown` runs once it is on the panel, so a
// message given up (the screen changed, or stayed busy too long) can be asked for again at the next boot. Replaces a
// message not shown yet, as show() does, and show() replaces it.
void showMessage(const char* text, Stays stays, bool afterFrame, void (*onShown)() = nullptr);

// A button press or a tap, which reads a message that stays until one. The main loop calls it on the pass that saw one,
// before anything can end the pass early.
void notePress();

// Whether the frame on the panel has a message on it, also while the frame that takes it down is still to come: a pass
// that would paint over a part of that frame draws the screen's own frame instead (ToggleNoticeGate::onFrame). From
// either task, under the RenderLock.
bool onFrame();

// Paints the message once the screen is idle, or drops it when the screen changed or it waited too long, and takes it
// down again (ToggleNoticeGate). The main loop calls it on every pass, after the activity's.
void service(GfxRenderer& renderer);

}  // namespace ToggleNotice
