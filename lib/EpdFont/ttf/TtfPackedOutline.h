#pragma once

#include <cstdint>

namespace ttf {

/// An outline held in the scratch block, four bytes a point: x and y in 26.6, each modulo 2^14 (256 px), the curve tag,
/// and whether the point is its contour's last. A bitmap is at most 255 px a side (EpdGlyph), so once the outline's box
/// is known each coordinate can mean one place only. Nothing else is kept of it, no contour table either.
///
/// The records lie below `top`, the first next to it: they grow down, towards what else is in the block.
struct PackedOutline {
  static constexpr uint32_t kCoordMask = (1u << 14) - 1;
  static constexpr uint32_t kTagMask = 3;  ///< FT_CURVE_TAG
  static constexpr uint32_t kLast = 8;     ///< the contour's last point
  static constexpr uint32_t kRecordBytes = sizeof(uint32_t);

  /// One coordinate of the records, counted from `from`, which no point lies left of or below.
  struct Coordinate {
    uint32_t at;  // the bits it starts at
    uint32_t fromZero;
    uint32_t toZero;

    [[gnu::always_inline]] int32_t of(const uint32_t record) const {
      return static_cast<int32_t>(((record >> at) + fromZero) & kCoordMask);
    }
    /// `record` with `value` for it.
    [[gnu::always_inline]] uint32_t with(const uint32_t record, const int32_t value) const {
      return (record & ~(kCoordMask << at)) | ((static_cast<uint32_t>(value) + toZero) & kCoordMask) << at;
    }
  };

  uint32_t* top = nullptr;
  uint32_t count = 0;
  /// Added to every coordinate: a move of the whole outline, which the records need not be written again for.
  int32_t shiftX = 0;
  int32_t shiftY = 0;

  [[gnu::always_inline]] static uint32_t pack(const int32_t x, const int32_t y, const uint32_t flags) {
    return static_cast<uint32_t>(x) << kAtX | (static_cast<uint32_t>(y) & kCoordMask) << kAtY | flags;
  }
  Coordinate x(const int32_t from) const { return coordinate(kAtX, shiftX, from); }
  Coordinate y(const int32_t from) const { return coordinate(kAtY, shiftY, from); }

  /// Every point to `sink`, counted from (fromX, fromY) and moved by (toX, toY). False once the sink ended it.
  template <class Sink>
  bool walk(const int32_t fromX, const int32_t fromY, const int32_t toX, const int32_t toY, Sink& sink) const {
    const Coordinate px = x(fromX);
    const Coordinate py = y(fromY);
    const uint32_t* const end = top - count;
    for (const uint32_t* at = top; at != end;) {
      const uint32_t record = *--at;
      if (!sink.point(px.of(record) + toX, py.of(record) + toY, record & kTagMask)) return false;
      if ((record & kLast) && !sink.endContour()) return false;
    }
    return true;
  }

 private:
  static constexpr uint32_t kAtX = 18;
  static constexpr uint32_t kAtY = 4;
  static Coordinate coordinate(const uint32_t at, const int32_t shift, const int32_t from) {
    const uint32_t offset = static_cast<uint32_t>(shift) - static_cast<uint32_t>(from);
    return {at, offset, 0u - offset};
  }
};

}  // namespace ttf
