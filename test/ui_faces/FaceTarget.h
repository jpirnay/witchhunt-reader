// A FreeInkUI target that measures in one board's faces and draws nothing: a test overrides what it wants to see. Apart
// from UiFaces.h, whose other users know nothing of FreeInkUI.
#pragma once

#include <FreeInkUI.h>
#include <Utf8.h>

#include <string>

#include "UiFaces.h"
#include "components/UiFontSlots.h"

namespace uifaces {

// The width of `text` in a font from the card, which Chinese and Japanese need: each of their characters is a square as
// wide as the face is high, here five sixths of its line. What is left is measured in the built-in face.
inline int cardTextWidth(const Face& face, const char* text, const bool bold) {
  int squares = 0;
  std::string rest;
  const auto* p = reinterpret_cast<const unsigned char*>(text);
  while (*p) {
    const auto* start = p;
    if (utf8IsUnspacedCjk(utf8NextCodepoint(&p))) {
      ++squares;
    } else {
      rest.append(reinterpret_cast<const char*>(start), p - start);
    }
  }
  return squares * (face.lineHeight() * 5 / 6) + face.textWidth(rest.c_str(), bold);
}

class FaceTarget : public freeink::ui::DrawTarget {
 public:
  // `fit` is the board's face that does not grow with the UI.
  explicit FaceTarget(const Faces& faces, const Face& fit = NORMAL.small) : faces(faces), fit(fit) {}

  freeink::ui::Size measureText(const freeink::ui::FontId font, const char* text,
                                const freeink::ui::TextStyle style) const override {
    return freeink::ui::Size{static_cast<int16_t>(cardTextWidth(face(font), text, style.bold)), lineHeight(font)};
  }
  int16_t lineHeight(const freeink::ui::FontId font) const override {
    return static_cast<int16_t>(face(font).lineHeight());
  }
  void fill(freeink::ui::Rect, freeink::ui::Paint, uint8_t, uint8_t) override {}
  void stroke(freeink::ui::Rect, freeink::ui::Paint, uint8_t, uint8_t, uint8_t) override {}
  void line(freeink::ui::Point, freeink::ui::Point, uint8_t, freeink::ui::Paint) override {}
  void triangle(freeink::ui::Point, freeink::ui::Point, freeink::ui::Point, freeink::ui::Paint) override {}
  void text(freeink::ui::Rect, const char*, freeink::ui::TextStyle) override {}
  void bitmap(freeink::ui::Rect, freeink::ui::BitmapRef, freeink::ui::BitmapMode, freeink::ui::Paint,
              freeink::ui::Rotation) override {}

 private:
  const Face& face(const freeink::ui::FontId font) const {
    return font == FONT_SLOT_FIT                  ? fit
           : font == freeink::ui::FONT_SLOT_SMALL ? faces.small
           : font == freeink::ui::FONT_SLOT_TITLE ? faces.title
                                                  : faces.body;
  }
  const Faces& faces;
  const Face& fit;
};

}  // namespace uifaces
