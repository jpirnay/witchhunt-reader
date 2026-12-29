#pragma once
// Minimal host-test stub — only the members used by DirectPixelWriter.h and
// GifToFramebufferConverter.cpp need to be declared. A test that draws gives it a frame.
#include <cstdint>

enum Color : uint8_t { Clear = 0x00, White = 0x01, LightGray = 0x05, DarkGray = 0x0A, Black = 0x10 };

class GfxRenderer {
 public:
  enum RenderMode { BW, GRAYSCALE_LSB, GRAYSCALE_MSB };
  enum Orientation { Portrait, LandscapeClockwise, PortraitInverted, LandscapeCounterClockwise };

  uint8_t* frame = nullptr;  // getDisplayWidthBytes() x getDisplayHeight(); none: every pixel is dropped

  uint8_t* getWriteTarget() const { return frame; }
  int getWriteOriginY() const { return 0; }
  int getWriteRows() const { return frame ? getDisplayHeight() : 0; }
  RenderMode getRenderMode() const { return BW; }
  bool keepsImagePolarity() const { return false; }
  uint16_t getDisplayWidthBytes() const { return 60; }
  int getDisplayWidth() const { return 480; }
  int getDisplayHeight() const { return 800; }
  int getScreenWidth() const { return 480; }
  int getScreenHeight() const { return 800; }
  // The identity: a screen pixel is the frame's pixel of the same coordinates.
  Orientation getOrientation() const { return LandscapeCounterClockwise; }
  void drawRect(int, int, int, int, int, bool) const {}  // ImageToFramebufferDecoder::framedGap
};
