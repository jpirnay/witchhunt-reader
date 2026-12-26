#pragma once

#include <FreeInkUI.h>

// The face that keeps its size whatever the UI font size (FIT_SMALL_FONT_ID): the last step down for a text with no
// room in the faces that grow. In the last of the slots GfxRendererTarget has for fixed sizes, of which the app uses no
// other; makeUiTarget() binds it.
inline constexpr freeink::ui::FontId FONT_SLOT_FIT = 7;
