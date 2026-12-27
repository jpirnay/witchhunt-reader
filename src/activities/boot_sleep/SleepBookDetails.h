#pragma once

#include <cstdint>
#include <string>

class GfxRenderer;

// What the sleep screen says about the book it was entered from.
struct BookOverlayInfo {
  std::string title;
  std::string author;
  std::string progressText;
  std::string chapterName;
  std::string progressSuffix;
};

// The band along the lower edge of a sleep picture with the book's title, author and progress. Every kind of picture
// and every panel path draws it from here: a PNG picture once had a copy of its own, which wrote black text straight
// onto the picture, whatever colour was set.
namespace SleepBookDetails {

// CrossPointSettings::sleepCoverOverlay, by its stored numbers.
enum class Colour : uint8_t { Off = 0, White = 1, Gray = 2, Black = 3 };

// Where the band is, across the whole width. No height: there is none.
struct Band {
  int y = 0;
  int height = 0;
};

// Draws the band over whatever is in the frame buffer, which it hides completely.
Band draw(const GfxRenderer& renderer, const BookOverlayInfo& info, Colour colour);

// The band's part of a gray plane that only corrects the black-and-white frame draw() went into (a clear bit leaves the
// pixel as it is): takes the picture's grays out of the band and smooths dark text. For a plane that carries the whole
// picture, draw() in black and white is right instead.
void drawOnCorrectingPlane(const GfxRenderer& renderer, const BookOverlayInfo& info, Colour colour);

}  // namespace SleepBookDetails
