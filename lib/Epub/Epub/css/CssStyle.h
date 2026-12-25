#pragma once

#include <TextScale.h>

#include <cstddef>
#include <cstdint>

#include "../TextEmphasis.h"
#include "CssNumber.h"

// Matches order of PARAGRAPH_ALIGNMENT in CrossPointSettings. Inherit is not an alignment: it is
// the marker for an explicit `inherit`, which must beat a value set lower in the cascade and then
// leave the element to its parent's alignment (CssStyle::hasTextAlign reports it as unset).
// Based on the `inherit` patch Leopoldo Pla Sempere (@lpla) posted on crosspoint-reader PR #3891.
// Start and End are `text-align: start` and `end`, left or right by the element's direction: CssStyle::resolveLogical
// turns them into Left or Right before layout reads the alignment.
enum class CssTextAlign : uint8_t {
  Justify = 0,
  Left = 1,
  Center = 2,
  Right = 3,
  None = 4,
  Inherit = 5,
  Start = 6,
  End = 7
};
// Auto is not a length: it is the marker for an explicit `width: auto` / `height: auto`, which
// must beat a length set earlier in the cascade rather than be ignored as unparseable. Only
// imageWidth/imageHeight carry it (see CssStyle::hasImageWidth/hasImageHeight, which report the
// property as unset when it is present); toPixels() never sees it.
// The viewport units (vw, vh, vmin, vmax) are hundredths of a side of the page (CssViewport). Before CSS cache v38 they
// were read as pixels, which made a `height: 100vh` cover 100 px tall.
enum class CssUnit : uint8_t {
  Pixels = 0,
  Em = 1,
  Rem = 2,
  Points = 3,
  Percent = 4,
  Auto = 5,
  ViewportWidth = 6,
  ViewportHeight = 7,
  ViewportMin = 8,
  ViewportMax = 9
};

// The page a viewport unit is a share of: the area the section is laid out in, as the reader holds the device. A
// vertical-rl section is laid out in a turned frame whose width is this height; vh still means the reader's height
// there, as CSS's viewport units are physical. Zero while unknown, which leaves such a length unresolvable.
struct CssViewport {
  int width = 0;
  int height = 0;
};

// A CSS length: a number in its unit, resolved to pixels once the em size and the container are known. The number is
// 16.16 fixed point (`value` / 65536, about +-32,768), its magnitude rounded up onto that grid as it is read, so a
// length that comes to a whole number of pixels resolves to it: integer only, as the C3 has no FPU.
struct CssLength {
  static constexpr int kShift = 16;
  int32_t value = 0;  // 16.16
  CssUnit unit = CssUnit::Pixels;

  constexpr CssLength() = default;
  constexpr CssLength(const int32_t raw, const CssUnit u) : value(raw), unit(u) {}

  // `n` / `d` in `u` (d above zero), its magnitude rounded up onto the 16.16 grid; saturated at its range.
  static constexpr CssLength of(const int64_t n, const int64_t d, const CssUnit u) {
    const int64_t magnitude = n < 0 ? -n : n;
    if (d <= 0) return CssLength{0, u};
    const int64_t q = magnitude > (int64_t{1} << 46) ? INT32_MAX : ((magnitude << kShift) + d - 1) / d;
    const int32_t raw = q > INT32_MAX ? INT32_MAX : static_cast<int32_t>(q);
    return CssLength{n < 0 ? -raw : raw, u};
  }
  static constexpr CssLength of(const CssNumber& n, const CssUnit u) { return of(n.num, n.den, u); }

  // Returns true if this length can be resolved to pixels with the given context: a percentage needs a non-zero
  // containerWidth, a viewport unit a non-zero side of the viewport.
  [[nodiscard]] constexpr bool isResolvable(const int containerWidth = 0, const CssViewport viewport = {}) const {
    switch (unit) {
      case CssUnit::Percent:
        return containerWidth > 0;
      case CssUnit::ViewportWidth:
      case CssUnit::ViewportHeight:
      case CssUnit::ViewportMin:
      case CssUnit::ViewportMax:
        return viewportSide(viewport) > 0;
      default:
        return true;
    }
  }

  // Pixels for the current em size (font line height), container width (percentages) and viewport (vw, vh, vmin,
  // vmax), truncated toward zero.
  [[nodiscard]] constexpr int toPixels(const int emSize, const int containerWidth = 0,
                                       const CssViewport viewport = {}) const {
    const Fraction px = pixels(emSize, containerWidth, viewport);
    return static_cast<int>(px.num / px.den);
  }
  // The same rounded: px + 1/2, truncated toward zero, as the float code wrote (int)(px + 0.5f).
  [[nodiscard]] constexpr int toPixelsRounded(const int emSize, const int containerWidth = 0,
                                              const CssViewport viewport = {}) const {
    const Fraction px = pixels(emSize, containerWidth, viewport);
    return static_cast<int>((2 * px.num + px.den) / (2 * px.den));
  }
  // Resolve to int16_t pixels (for BlockStyle fields)
  [[nodiscard]] constexpr int16_t toPixelsInt16(const int emSize, const int containerWidth = 0,
                                                const CssViewport viewport = {}) const {
    return static_cast<int16_t>(toPixels(emSize, containerWidth, viewport));
  }

 private:
  struct Fraction {
    int64_t num;
    int64_t den;
  };
  // The side of the viewport a viewport unit is a hundredth of; 0 for the other units.
  [[nodiscard]] constexpr int viewportSide(const CssViewport viewport) const {
    switch (unit) {
      case CssUnit::ViewportWidth:
        return viewport.width;
      case CssUnit::ViewportHeight:
        return viewport.height;
      case CssUnit::ViewportMin:
        return viewport.width < viewport.height ? viewport.width : viewport.height;
      case CssUnit::ViewportMax:
        return viewport.width > viewport.height ? viewport.width : viewport.height;
      default:
        return 0;
    }
  }
  // The length in pixels, exactly: num / den.
  [[nodiscard]] constexpr Fraction pixels(const int emSize, const int containerWidth,
                                          const CssViewport viewport) const {
    constexpr int64_t one = int64_t{1} << kShift;
    switch (unit) {
      case CssUnit::Em:
      case CssUnit::Rem:
        return {static_cast<int64_t>(value) * emSize, one};
      case CssUnit::Points:
        return {static_cast<int64_t>(value) * 133, one * 100};  // 1.33 px a point, as it has always been taken
      case CssUnit::Percent:
        return {static_cast<int64_t>(value) * containerWidth, one * 100};
      case CssUnit::ViewportWidth:
      case CssUnit::ViewportHeight:
      case CssUnit::ViewportMin:
      case CssUnit::ViewportMax:
        return {static_cast<int64_t>(value) * viewportSide(viewport), one * 100};
      default:
        return {value, one};
    }
  }
};

// Font style options matching CSS font-style property. Inherit: see CssTextAlign.
enum class CssFontStyle : uint8_t { Normal = 0, Italic = 1, Inherit = 2 };

// Font weight options - CSS supports 100-900, we simplify to normal/bold. Inherit: see CssTextAlign.
enum class CssFontWeight : uint8_t { Normal = 0, Bold = 1, Inherit = 2 };

// Text decoration options
enum class CssTextDecoration : uint8_t { None = 0, Underline = 1, LineThrough = 2, UnderlineLineThrough = 3 };

// Display options. Block and Inline only matter where the tag does not already decide it: a
// <span> styled display:block is laid out as a block, one styled display:inline is not.
enum class CssDisplay : uint8_t { Block = 0, None = 1, Inline = 2 };

// Vertical align options. Text takes Baseline, Super and Sub; the rest place an inline image in its line (a span with
// one is set as before). Three bits in the rule pool: the third rides in the flow word.
enum class CssVerticalAlign : uint8_t {
  Baseline = 0,
  Super = 1,
  Sub = 2,
  Middle = 3,
  TextTop = 4,
  TextBottom = 5,
  Top = 6,
  Bottom = 7
};

// Float options — used to detect inline images beside paragraph text
enum class CssFloat : uint8_t { None = 0, Left = 1, Right = 2 };

// list-style-type: what stands before a list's items. circle and square are drawn as a disc. Three bits in the caches.
enum class CssListStyle : uint8_t { Disc = 0, None, Decimal, LowerAlpha, UpperAlpha, LowerRoman, UpperRoman };

// How text runs, as the element's CSS says it. These properties have no defined bit (the flag word is nearly full):
// 0 is Unset in each, which tells "not declared" from a declared initial value. Sideways writing modes read as the
// vertical mode with the same block direction; Auto direction comes only from the HTML dir attribute.
enum class CssWritingMode : uint8_t { Unset = 0, HorizontalTb, VerticalRl, VerticalLr };
enum class CssTextOrientation : uint8_t { Unset = 0, Mixed, Upright, Sideways };
enum class CssTextCombine : uint8_t { Unset = 0, None, All, Digits2, Digits3, Digits4 };
enum class CssDirection : uint8_t { Unset = 0, Ltr, Rtl, Auto };
enum class CssUnicodeBidi : uint8_t { Unset = 0, Normal, Embed, Isolate, BidiOverride, IsolateOverride, Plaintext };
// What the element's text keeps of its white space (CSS Text 3 white-space); inherited. Like the flow properties it has
// no defined bit: 0 is Unset.
enum class CssWhiteSpace : uint8_t { Unset = 0, Normal, Nowrap, Pre, PreWrap, PreLine, BreakSpaces };
// text-transform; inherited, and like the flow properties it has no defined bit: 0 is Unset.
enum class CssTextTransform : uint8_t { Unset = 0, None, Uppercase, Lowercase, Capitalize };

namespace CssWhiteSpaces {
// Runs of spaces and tabs stay as they are written: pre, pre-wrap and break-spaces.
constexpr bool keepsSpaces(const CssWhiteSpace w) {
  return w == CssWhiteSpace::Pre || w == CssWhiteSpace::PreWrap || w == CssWhiteSpace::BreakSpaces;
}
// A line feed breaks the line: those three and pre-line.
constexpr bool keepsLineFeeds(const CssWhiteSpace w) { return keepsSpaces(w) || w == CssWhiteSpace::PreLine; }
}  // namespace CssWhiteSpaces

// CSS initial-letter (and -webkit-initial-letter), packed in a byte: the letter's size in lines in the low nibble, how
// many lines it sinks in the high one. 0 is unset (no defined bit, as for the flow properties); a size of 1 is
// `normal`, which names no drop cap; a sink of 0 sinks the letter as many lines as it is tall. Fractional sizes are
// rounded.
namespace CssInitialLetter {
constexpr uint8_t kMaxLines = 15;
constexpr uint8_t kNormal = 1;
constexpr uint8_t pack(const uint8_t lines, const uint8_t sink) { return static_cast<uint8_t>(lines | (sink << 4)); }
constexpr uint8_t lines(const uint8_t v) { return v & 0x0F; }
// The sink, its default resolved: as many lines as the letter is tall.
constexpr uint8_t sink(const uint8_t v) { return (v >> 4) != 0 ? (v >> 4) : lines(v); }
}  // namespace CssInitialLetter

// A border's line style as a 1-bit page draws it: groove, ridge, inset and outset are Solid (they differ only in
// shades of the border colour), hidden is None (it differs only where table borders meet). Unset is "not declared",
// which the cascade tells from a declared none.
enum class CssBorderStyle : uint8_t { Unset = 0, None, Solid, Double, Dotted, Dashed };

// What the border and background properties say of an element, in three bytes: per side a border width and line style,
// the background as the page draws it, and what an <hr> leaves to draw. Every value is 0 while unset, so a style
// without any of them carries three zero bytes, and the rule cache keeps them only for the rules that set one.
// The properties are crosspoint-reader PR #3891's (Justin Mitchell, @itsthisjustin), which keeps a byte each for the
// width and style of a side; here a side is one 5-bit code, so the box fits CssStyle's padding.
class CssBox {
 public:
  enum Side : uint8_t { Top = 0, Right = 1, Bottom = 2, Left = 3 };
  // background-color as the page draws it: Shaded for a colour that shows on white paper, None for no fill.
  enum class Background : uint8_t { Unset = 0, None = 1, Shaded = 2 };
  // Border widths are whole pixels, a CSS pixel being one, as the reader takes margins. thin, medium and thick are
  // crosspoint-reader's 1, 2 and 3 px: CSS's 1, 3 and 5 are meant for a monitor, and a 3 px default frame is heavy on a
  // 480 px column. A side holds 0-3 px; a wider border is drawn 3 px wide, which on such a column is a bar already.
  static constexpr uint8_t kThinPx = 1;
  static constexpr uint8_t kMediumPx = 2;
  static constexpr uint8_t kThickPx = 3;
  static constexpr uint8_t kMaxWidthPx = 3;

  // The side's declared width in pixels; CSS's initial `medium` while unset.
  [[nodiscard]] uint8_t width(const Side side) const { return hasWidth(side) ? widthCode(side) - 1 : kMediumPx; }
  [[nodiscard]] CssBorderStyle style(const Side side) const {
    return static_cast<CssBorderStyle>(sideCode(side) / kWidthCodes);
  }
  [[nodiscard]] bool hasWidth(const Side side) const { return widthCode(side) != 0; }
  [[nodiscard]] bool hasStyle(const Side side) const { return style(side) != CssBorderStyle::Unset; }
  // How wide the side is drawn: 0 unless its style draws a line.
  [[nodiscard]] uint8_t drawnWidth(const Side side) const {
    const CssBorderStyle s = style(side);
    return s == CssBorderStyle::Unset || s == CssBorderStyle::None ? 0 : width(side);
  }
  void setWidth(const Side side, const uint8_t px) {
    setSideCode(side, codeOf(style(side), static_cast<uint8_t>((px < kMaxWidthPx ? px : kMaxWidthPx) + 1)));
  }
  void setStyle(const Side side, const CssBorderStyle style) { setSideCode(side, codeOf(style, widthCode(side))); }
  // CssStyle::applyOver's merge of `base`: each side's width and style, and the background, are longhands of their own,
  // so `.box { border: 1px solid }` and a more specific `.box.wide { border-width: 3px }` make a 3 px solid border
  // whichever is merged first. With `ranks` (kCascadeLonghands of them), a longhand is taken only when `rank` is at
  // least the rank that set it so far. The <hr> facts add up. Out of line (CssParser.cpp): applyOver is inlined widely.
  static constexpr int kCascadeLonghands = 9;
  void cascadeFrom(const CssBox& base, uint32_t rank, uint32_t* ranks);

  [[nodiscard]] Background background() const { return static_cast<Background>((value() >> kBackgroundShift) & 3u); }
  void setBackground(const Background background) {
    store((value() & ~(3u << kBackgroundShift)) | static_cast<uint32_t>(background) << kBackgroundShift);
  }
  [[nodiscard]] bool shaded() const { return background() == Background::Shaded; }
  // A side drawn, or a shade: the element is drawn as a box.
  [[nodiscard]] bool drawn() const {
    return shaded() || drawnWidth(Top) || drawnWidth(Right) || drawnWidth(Bottom) || drawnWidth(Left);
  }

  // What an <hr> leaves to draw (CssStyle::kRuleBorderNone, kRulePainted): facts that only add up, see CssStyle.
  [[nodiscard]] uint8_t ruleBorder() const { return static_cast<uint8_t>((value() >> kRuleShift) & 3u); }
  void addRuleBorder(const uint8_t facts) { store(value() | static_cast<uint32_t>(facts & 3u) << kRuleShift); }

  [[nodiscard]] bool any() const { return (bytes_[0] | bytes_[1] | bytes_[2]) != 0; }
  // Side i takes what side from[i] had: CssStyle::resolveLogical turns a vertical element's sides with it.
  void turnSides(const Side (&from)[4]) {
    uint32_t sides = 0;
    for (uint8_t i = 0; i < 4; ++i) sides |= static_cast<uint32_t>(sideCode(from[i])) << (i * kSideBits);
    store((value() & ~kSidesMask) | sides);
  }
  // The three bytes, for the rule cache's payloads.
  [[nodiscard]] const uint8_t* bytes() const { return bytes_; }
  void setBytes(const uint8_t* bytes) {
    bytes_[0] = bytes[0];
    bytes_[1] = bytes[1];
    bytes_[2] = bytes[2];
  }
  static constexpr size_t kBytes = 3;

 private:
  // A side is one code: style * kWidthCodes + width code, the width code 0 for unset, else the width in pixels + 1.
  // Bits 0-19 hold the four sides, top first; 20-21 the background; 22-23 the <hr> facts.
  static constexpr uint8_t kWidthCodes = kMaxWidthPx + 2;
  static constexpr unsigned kSideBits = 5;
  static constexpr uint32_t kSidesMask = (1u << (4 * kSideBits)) - 1;
  static constexpr unsigned kBackgroundShift = 4 * kSideBits;
  static constexpr unsigned kRuleShift = kBackgroundShift + 2;
  static_assert(static_cast<unsigned>(CssBorderStyle::Dashed) * kWidthCodes + kWidthCodes - 1 < (1u << kSideBits),
                "a side's code no longer fits its bits");
  static_assert(kRuleShift + 2 <= 8 * kBytes, "the box no longer fits its bytes");

  static uint8_t codeOf(const CssBorderStyle style, const uint8_t widthCode) {
    return static_cast<uint8_t>(static_cast<uint8_t>(style) * kWidthCodes + widthCode);
  }
  [[nodiscard]] uint32_t value() const {
    return bytes_[0] | static_cast<uint32_t>(bytes_[1]) << 8 | static_cast<uint32_t>(bytes_[2]) << 16;
  }
  void store(const uint32_t v) {
    bytes_[0] = static_cast<uint8_t>(v);
    bytes_[1] = static_cast<uint8_t>(v >> 8);
    bytes_[2] = static_cast<uint8_t>(v >> 16);
  }
  [[nodiscard]] uint8_t sideCode(const Side side) const {
    return static_cast<uint8_t>((value() >> (side * kSideBits)) & ((1u << kSideBits) - 1));
  }
  void setSideCode(const Side side, const uint8_t code) {
    const unsigned shift = side * kSideBits;
    store((value() & ~(((1u << kSideBits) - 1) << shift)) | static_cast<uint32_t>(code) << shift);
  }
  [[nodiscard]] uint8_t widthCode(const Side side) const { return sideCode(side) % kWidthCodes; }

  uint8_t bytes_[kBytes] = {};
};

// Bitmask for tracking which properties have been explicitly set
struct CssPropertyFlags {
  uint32_t textAlign : 1;
  uint32_t fontStyle : 1;
  uint32_t fontWeight : 1;
  uint32_t textDecoration : 1;
  uint32_t textIndent : 1;
  uint32_t marginTop : 1;
  uint32_t marginBottom : 1;
  uint32_t marginLeft : 1;
  uint32_t marginRight : 1;
  uint32_t paddingTop : 1;
  uint32_t paddingBottom : 1;
  uint32_t paddingLeft : 1;
  uint32_t paddingRight : 1;
  uint32_t imageHeight : 1;
  uint32_t imageWidth : 1;
  uint32_t display : 1;
  uint32_t verticalAlign : 1;
  uint32_t listStyle : 1;
  uint32_t pageBreakBefore : 1;
  uint32_t pageBreakAfter : 1;
  uint32_t lineHeight : 1;
  uint32_t fontSizeMultiplier : 1;
  uint32_t cssFloat : 1;
  uint32_t smallCaps : 1;
  // Invisibility. Three bits, not one: they come from three properties that cascade
  // independently, and a shared bit would let a later `visibility: visible` cancel an
  // `opacity: 0` (or vice versa) purely by declaration order.
  uint32_t colorTransparent : 1;
  uint32_t opacityZero : 1;
  uint32_t visibilityHidden : 1;
  uint32_t fontFamily : 1;
  uint32_t textEmphasis : 1;

  CssPropertyFlags()
      : textAlign(0),
        fontStyle(0),
        fontWeight(0),
        textDecoration(0),
        textIndent(0),
        marginTop(0),
        marginBottom(0),
        marginLeft(0),
        marginRight(0),
        paddingTop(0),
        paddingBottom(0),
        paddingLeft(0),
        paddingRight(0),
        imageHeight(0),
        imageWidth(0),
        display(0),
        verticalAlign(0),
        listStyle(0),
        pageBreakBefore(0),
        pageBreakAfter(0),
        lineHeight(0),
        fontSizeMultiplier(0),
        cssFloat(0),
        smallCaps(0),
        colorTransparent(0),
        opacityZero(0),
        visibilityHidden(0),
        fontFamily(0),
        textEmphasis(0) {}

  [[nodiscard]] bool anySet() const {
    return textAlign || fontStyle || fontWeight || textDecoration || textIndent || marginTop || marginBottom ||
           marginLeft || marginRight || paddingTop || paddingBottom || paddingLeft || paddingRight || imageHeight ||
           imageWidth || display || verticalAlign || listStyle || pageBreakBefore || pageBreakAfter || lineHeight ||
           fontSizeMultiplier || cssFloat || smallCaps || colorTransparent || opacityZero || visibilityHidden ||
           fontFamily || textEmphasis;
  }

  void clearAll() {
    textAlign = fontStyle = fontWeight = textDecoration = textIndent = 0;
    marginTop = marginBottom = marginLeft = marginRight = 0;
    paddingTop = paddingBottom = paddingLeft = paddingRight = 0;
    imageHeight = imageWidth = display = verticalAlign = 0;
    listStyle = pageBreakBefore = pageBreakAfter = lineHeight = fontSizeMultiplier = cssFloat = 0;
    smallCaps = colorTransparent = opacityZero = visibilityHidden = fontFamily = textEmphasis = 0;
  }
};

// CssStyle::fontFamily: the identity of a font-family list's first family (CssParser::fontFamilyHash, whose low two
// bits are always 0; 0 when it is a generic family or a keyword), or-ed with the list's generic serif or sans-serif
// in those two bits, the family Publisher Fonts falls back to when the book does not have the named one.
namespace CssFontFamily {
constexpr uint32_t kGenericMask = 3;
constexpr uint32_t kSerif = 1;
constexpr uint32_t kSansSerif = 2;
constexpr uint32_t identity(const uint32_t family) { return family & ~kGenericMask; }
}  // namespace CssFontFamily

// Represents a collection of CSS style properties
// Only stores properties relevant to e-ink text rendering
// Length values are stored as CssLength (value + unit) for deferred resolution
struct CssStyle {
  CssTextAlign textAlign = CssTextAlign::Left;
  CssFontStyle fontStyle = CssFontStyle::Normal;
  CssFontWeight fontWeight = CssFontWeight::Normal;
  CssTextDecoration textDecoration = CssTextDecoration::None;

  CssLength textIndent;     // First-line indent (deferred resolution)
  CssLength marginTop;      // Vertical spacing before block
  CssLength marginBottom;   // Vertical spacing after block
  CssLength marginLeft;     // Horizontal spacing left of block
  CssLength marginRight;    // Horizontal spacing right of block
  CssLength paddingTop;     // Padding before
  CssLength paddingBottom;  // Padding after
  CssLength paddingLeft;    // Padding left
  CssLength paddingRight;   // Padding right
  CssLength imageHeight;    // Height for img (e.g. 2em) – width derived from aspect ratio when only height set
  CssLength imageWidth;     // Width for img when both or only width set
  CssDisplay display = CssDisplay::Block;                       // display property (Block, Inline or None)
  CssVerticalAlign verticalAlign = CssVerticalAlign::Baseline;  // vertical-align for inline elements

  CssListStyle listStyle = CssListStyle::Disc;  // list-style-type, from list-style too; unset, the element decides
  bool pageBreakBefore = false;                 // true when page-break-before: always (or break-before: page)
  bool pageBreakAfter = false;                  // true when page-break-after: always (or break-after: page)
  // Three of the five flow properties, in the padding before the floats (see the size check below the struct).
  CssWritingMode writingMode = CssWritingMode::Unset;
  CssTextOrientation textOrientation = CssTextOrientation::Unset;
  CssTextCombine textCombine = CssTextCombine::Unset;
  // line-height as a multiple of the element's font size, as CSS has it (unitless, em, % and px all end up here);
  // unset is `normal`, the font's own line height. Not read by layout yet: the reader's line-spacing setting decides.
  TextScale lineHeightEm = TextScale::fromRaw(0);
  TextScale fontSizeMultiplier;  // font-size multiplier relative to body em size
  // Part of font-size, set with it: true for rem, px, pt and the absolute keywords, whose size is
  // the body's times the multiplier; false for em, % and smaller/larger, which scale the parent's.
  bool fontSizeRootRelative = false;
  CssFloat cssFloat = CssFloat::None;  // float: left/right — signals inline image context
  bool smallCaps = false;              // font-variant: small-caps
  // Text made invisible while still in the flow. A PDF-to-EPUB conversion emits every OCR word
  // as its own absolutely positioned div with `color: transparent` under a full-page scan; laid
  // out as ordinary text that became eleven pages of single words per scan (Deckhand).
  // colorTransparent hides TEXT only (images are not coloured); opacityZero and visibilityHidden
  // hide the whole element, images included. `-webkit-text-fill-color` and alpha-zero colours
  // (rgba/hsla/#rrggbb00) set colorTransparent too.
  // Invariant: a DEFINED invisibility property is always true. The visible value (color: red,
  // opacity: 0.5, visibility: visible) undefines it rather than defining it false, so a rule
  // that sets only visible values still has no supported declaration and stays out of the rule
  // cache. The value bools exist for uniformity with every other property; see CssParser.
  bool colorTransparent = false;
  bool opacityZero = false;
  bool visibilityHidden = false;  // visibility: hidden | collapse
  // The other two, in the padding before fontFamily.
  CssDirection direction = CssDirection::Unset;
  CssUnicodeBidi unicodeBidi = CssUnicodeBidi::Unset;
  // A font-family list as CssFontFamily describes it: its first family's identity and its generic serif or
  // sans-serif; 0 for the reader's font.
  uint32_t fontFamily = 0;
  // A TextEmphasis mark (Shape | kOpen); 0 is `none`, which is a defined value.
  uint8_t textEmphasis = 0;
  // What an <hr> leaves to draw (box.ruleBorder()), as two facts that cascade on their own: the `hr { border: 0 }` of a
  // reset must not hide the rule a later `hr.sep { background: #000 }` paints. They only add up, so a doubt keeps the
  // rule. No defined bit: 0 is "nothing declared".
  static constexpr uint8_t kRuleBorderNone = 0x01;  // border none or hidden, or no width
  static constexpr uint8_t kRulePainted = 0x02;     // a visible border, or a background
  // Borders and background, and the <hr> facts above: in the three bytes before the flag word.
  CssBox box;

  CssPropertyFlags defined;  // Tracks which properties were explicitly set

  // The word after the flag word, the one CssStyle grew by (the size check below the struct).
  CssWhiteSpace whiteSpace = CssWhiteSpace::Unset;
  uint8_t initialLetter = 0;  // CssInitialLetter; 0 unset
  // vertical-align as a length (verticalAlign Baseline): the baseline raised by it, lowered when negative. In 1/16 em
  // (px and pt at CSS's 16 px medium, ex half an em), or with verticalAlignPercent in percent of the line height; set
  // with verticalAlign.
  int8_t verticalAlignShift = 0;
  bool verticalAlignPercent : 1 = false;
  // In the bits beside it: the word is full (the size check below the struct).
  CssTextTransform textTransform : 3 = CssTextTransform::Unset;

  // Number of properties applyOver() merges: the size of its `ranks` array. The box's longhands are the last ones.
  static constexpr int kFirstBoxProperty = 37;
  static constexpr int kCascadeProperties = kFirstBoxProperty + CssBox::kCascadeLonghands;

  // Apply properties from another style, only overwriting if the other style
  // has that property explicitly defined.
  //
  // With `ranks`, a property is taken only when `rank` is at least the rank of the rule that set
  // it so far (ranks[i], meaningful while the property is defined here), and the winner's rank is
  // recorded there. Rules can then be merged in any order and still end as if they had been
  // applied sorted by rank -- CssParser::resolveStyle ranks by specificity, then source order.
  void applyOver(const CssStyle& base, const uint32_t rank = 0, uint32_t* ranks = nullptr) {
    const auto take = [rank, ranks](const bool alreadySet, const int property) {
      if (ranks == nullptr) return true;
      if (alreadySet && rank < ranks[property]) return false;
      ranks[property] = rank;
      return true;
    };
    // Keyed on the defined bit, not has*(), for these three: an explicit `inherit` has to travel up
    // the cascade so it beats a value a lower-priority rule set, like `auto` for images below.
    if (base.defined.textAlign && take(defined.textAlign, 0)) {
      textAlign = base.textAlign;
      defined.textAlign = 1;
    }
    if (base.defined.fontStyle && take(defined.fontStyle, 1)) {
      fontStyle = base.fontStyle;
      defined.fontStyle = 1;
    }
    if (base.defined.fontWeight && take(defined.fontWeight, 2)) {
      fontWeight = base.fontWeight;
      defined.fontWeight = 1;
    }
    if (base.hasTextDecoration() && take(defined.textDecoration, 3)) {
      textDecoration = base.textDecoration;
      defined.textDecoration = 1;
    }
    if (base.hasTextIndent() && take(defined.textIndent, 4)) {
      textIndent = base.textIndent;
      defined.textIndent = 1;
    }
    if (base.hasMarginTop() && take(defined.marginTop, 5)) {
      marginTop = base.marginTop;
      defined.marginTop = 1;
    }
    if (base.hasMarginBottom() && take(defined.marginBottom, 6)) {
      marginBottom = base.marginBottom;
      defined.marginBottom = 1;
    }
    if (base.hasMarginLeft() && take(defined.marginLeft, 7)) {
      marginLeft = base.marginLeft;
      defined.marginLeft = 1;
    }
    if (base.hasMarginRight() && take(defined.marginRight, 8)) {
      marginRight = base.marginRight;
      defined.marginRight = 1;
    }
    if (base.hasPaddingTop() && take(defined.paddingTop, 9)) {
      paddingTop = base.paddingTop;
      defined.paddingTop = 1;
    }
    if (base.hasPaddingBottom() && take(defined.paddingBottom, 10)) {
      paddingBottom = base.paddingBottom;
      defined.paddingBottom = 1;
    }
    if (base.hasPaddingLeft() && take(defined.paddingLeft, 11)) {
      paddingLeft = base.paddingLeft;
      defined.paddingLeft = 1;
    }
    if (base.hasPaddingRight() && take(defined.paddingRight, 12)) {
      paddingRight = base.paddingRight;
      defined.paddingRight = 1;
    }
    // Keyed on the defined bit, not has*(): an explicit `auto` has to travel up the cascade so it
    // can clear a length a lower-priority rule set. has*() reports it as unset, which is what the
    // layout wants but the wrong test here.
    if (base.defined.imageHeight && take(defined.imageHeight, 13)) {
      imageHeight = base.imageHeight;
      defined.imageHeight = 1;
    }
    if (base.defined.imageWidth && take(defined.imageWidth, 14)) {
      imageWidth = base.imageWidth;
      defined.imageWidth = 1;
    }
    if (base.hasDisplay() && take(defined.display, 15)) {
      display = base.display;
      defined.display = 1;
    }
    if (base.hasVerticalAlign() && take(defined.verticalAlign, 16)) {
      verticalAlign = base.verticalAlign;
      verticalAlignShift = base.verticalAlignShift;
      verticalAlignPercent = base.verticalAlignPercent;
      defined.verticalAlign = 1;
    }
    if (base.hasListStyle() && take(defined.listStyle, 17)) {
      listStyle = base.listStyle;
      defined.listStyle = 1;
    }
    if (base.hasPageBreakBefore() && take(defined.pageBreakBefore, 18)) {
      pageBreakBefore = base.pageBreakBefore;
      defined.pageBreakBefore = 1;
    }
    if (base.hasPageBreakAfter() && take(defined.pageBreakAfter, 19)) {
      pageBreakAfter = base.pageBreakAfter;
      defined.pageBreakAfter = 1;
    }
    if (base.hasLineHeight() && take(defined.lineHeight, 20)) {
      lineHeightEm = base.lineHeightEm;
      defined.lineHeight = 1;
    }
    if (base.hasFontSizeMultiplier() && take(defined.fontSizeMultiplier, 21)) {
      fontSizeMultiplier = base.fontSizeMultiplier;
      fontSizeRootRelative = base.fontSizeRootRelative;
      defined.fontSizeMultiplier = 1;
    }
    if (base.hasCssFloat() && take(defined.cssFloat, 22)) {
      cssFloat = base.cssFloat;
      defined.cssFloat = 1;
    }
    if (base.hasSmallCaps() && take(defined.smallCaps, 23)) {
      smallCaps = base.smallCaps;
      defined.smallCaps = 1;
    }
    if (base.hasColorTransparent() && take(defined.colorTransparent, 24)) {
      colorTransparent = base.colorTransparent;
      defined.colorTransparent = 1;
    }
    if (base.hasOpacityZero() && take(defined.opacityZero, 25)) {
      opacityZero = base.opacityZero;
      defined.opacityZero = 1;
    }
    if (base.hasVisibilityHidden() && take(defined.visibilityHidden, 26)) {
      visibilityHidden = base.visibilityHidden;
      defined.visibilityHidden = 1;
    }
    if (base.defined.fontFamily && take(defined.fontFamily, 27)) {
      fontFamily = base.fontFamily;
      defined.fontFamily = 1;
    }
    if (base.hasWritingMode() && take(hasWritingMode(), 28)) writingMode = base.writingMode;
    if (base.hasTextOrientation() && take(hasTextOrientation(), 29)) textOrientation = base.textOrientation;
    if (base.hasTextCombine() && take(hasTextCombine(), 30)) textCombine = base.textCombine;
    if (base.hasDirection() && take(hasDirection(), 31)) direction = base.direction;
    if (base.hasUnicodeBidi() && take(hasUnicodeBidi(), 32)) unicodeBidi = base.unicodeBidi;
    if (base.hasTextEmphasis() && take(defined.textEmphasis, 33)) {
      textEmphasis = base.textEmphasis;
      defined.textEmphasis = 1;
    }
    if (base.hasWhiteSpace() && take(hasWhiteSpace(), 34)) whiteSpace = base.whiteSpace;
    if (base.hasInitialLetter() && take(hasInitialLetter(), 35)) initialLetter = base.initialLetter;
    if (base.hasTextTransform() && take(hasTextTransform(), 36)) textTransform = base.textTransform;
    if (base.box.any()) box.cascadeFrom(base.box, rank, ranks ? ranks + kFirstBoxProperty : nullptr);
  }

  // An explicit `inherit` is defined (it overrides lower rules in applyOver) but reports as unset:
  // the element takes its parent's value, which is what an unset property does in the parser.
  [[nodiscard]] bool hasTextAlign() const { return defined.textAlign && textAlign != CssTextAlign::Inherit; }
  [[nodiscard]] bool hasFontStyle() const { return defined.fontStyle && fontStyle != CssFontStyle::Inherit; }
  [[nodiscard]] bool hasFontWeight() const { return defined.fontWeight && fontWeight != CssFontWeight::Inherit; }
  // An explicit `inherit` on an element whose tag has a weight or a style of its own (a heading, <b>, <em>) takes that
  // off: the element looks like the text around it.
  [[nodiscard]] bool inheritsFontStyle() const { return defined.fontStyle && fontStyle == CssFontStyle::Inherit; }
  [[nodiscard]] bool inheritsFontWeight() const { return defined.fontWeight && fontWeight == CssFontWeight::Inherit; }
  [[nodiscard]] bool hasTextDecoration() const { return defined.textDecoration; }
  [[nodiscard]] bool hasTextIndent() const { return defined.textIndent; }
  [[nodiscard]] bool hasMarginTop() const { return defined.marginTop; }
  [[nodiscard]] bool hasMarginBottom() const { return defined.marginBottom; }
  [[nodiscard]] bool hasMarginLeft() const { return defined.marginLeft; }
  [[nodiscard]] bool hasMarginRight() const { return defined.marginRight; }
  [[nodiscard]] bool hasPaddingTop() const { return defined.paddingTop; }
  [[nodiscard]] bool hasPaddingBottom() const { return defined.paddingBottom; }
  [[nodiscard]] bool hasPaddingLeft() const { return defined.paddingLeft; }
  [[nodiscard]] bool hasPaddingRight() const { return defined.paddingRight; }
  // `auto` is recorded as a defined property (so it overrides a length from a lower-priority
  // rule via applyOver) but reports as "no explicit size", which is what it means: derive the
  // axis from the image's aspect ratio.
  [[nodiscard]] bool hasImageHeight() const { return defined.imageHeight && imageHeight.unit != CssUnit::Auto; }
  [[nodiscard]] bool hasImageWidth() const { return defined.imageWidth && imageWidth.unit != CssUnit::Auto; }
  [[nodiscard]] bool hasDisplay() const { return defined.display; }
  [[nodiscard]] bool hasVerticalAlign() const { return defined.verticalAlign; }
  [[nodiscard]] bool hasListStyle() const { return defined.listStyle; }
  [[nodiscard]] bool hasCssFloat() const { return defined.cssFloat; }
  [[nodiscard]] bool hasSmallCaps() const { return defined.smallCaps; }
  [[nodiscard]] bool hasTextEmphasis() const { return defined.textEmphasis; }
  [[nodiscard]] bool hasColorTransparent() const { return defined.colorTransparent; }
  [[nodiscard]] bool hasOpacityZero() const { return defined.opacityZero; }
  [[nodiscard]] bool hasVisibilityHidden() const { return defined.visibilityHidden; }
  // The element and everything in it is invisible (images too): opacity 0, or visibility
  // hidden/collapse. Text-only invisibility (colorTransparent) is a separate question.
  [[nodiscard]] bool isElementHidden() const {
    return (defined.opacityZero && opacityZero) || (defined.visibilityHidden && visibilityHidden);
  }
  [[nodiscard]] bool isTextTransparent() const { return defined.colorTransparent && colorTransparent; }
  // An <hr> with this style has nothing to draw.
  [[nodiscard]] bool hidesRule() const { return box.ruleBorder() == kRuleBorderNone; }
  // Text declared too small to read: the `font-size: 1px` span a watermarking service hides in the
  // prose. Like colorTransparent a TEXT-only question (images are not sized by it), asked of the
  // element's own declared multiplier, before any baseline normalisation.
  // The line is a tenth of the body: 1.6 px of the CSS 16 px medium, 1.2 pt of 12 pt. Watermarks
  // sit at 1 px (0.0625) or 1 pt (0.083). Nothing meant to be read comes near it: the smallest
  // keyword (xx-small) is 0.6, the sup/sub default 0.5, and the renderer's own floor
  // (ParsedText::MIN_WORD_SIZE_PCT, 30 %) is three times above it. A tenth itself is left to that
  // floor, as test_font_sizes.epub pins.
  static constexpr TextScale kInvisibleFontSizeMultiplier = TextScale::percent(10);
  [[nodiscard]] bool isFontSizeInvisible() const {
    return defined.fontSizeMultiplier && fontSizeMultiplier < kInvisibleFontSizeMultiplier;
  }
  [[nodiscard]] bool hasPageBreakBefore() const { return defined.pageBreakBefore; }
  [[nodiscard]] bool hasPageBreakAfter() const { return defined.pageBreakAfter; }
  [[nodiscard]] bool hasLineHeight() const { return defined.lineHeight; }
  [[nodiscard]] bool hasWritingMode() const { return writingMode != CssWritingMode::Unset; }
  [[nodiscard]] bool hasTextOrientation() const { return textOrientation != CssTextOrientation::Unset; }
  [[nodiscard]] bool hasTextCombine() const { return textCombine != CssTextCombine::Unset; }
  [[nodiscard]] bool hasDirection() const { return direction != CssDirection::Unset; }
  [[nodiscard]] bool hasUnicodeBidi() const { return unicodeBidi != CssUnicodeBidi::Unset; }
  [[nodiscard]] bool hasWhiteSpace() const { return whiteSpace != CssWhiteSpace::Unset; }
  [[nodiscard]] bool hasInitialLetter() const { return initialLetter != 0; }
  [[nodiscard]] bool hasTextTransform() const { return textTransform != CssTextTransform::Unset; }
  // The lines an initial-letter drop cap spans: 2 and up, else 0 (unset, or `normal`).
  [[nodiscard]] uint8_t initialLetterLines() const {
    const uint8_t n = CssInitialLetter::lines(initialLetter);
    return n >= 2 ? n : 0;
  }
  // Whether the style says anything at all: a defined bit, or one of the properties that have none.
  [[nodiscard]] bool anyDefined() const {
    return defined.anySet() || box.any() || hasWritingMode() || hasTextOrientation() || hasTextCombine() ||
           hasDirection() || hasUnicodeBidi() || hasWhiteSpace() || hasInitialLetter() || hasTextTransform();
  }
  [[nodiscard]] bool hasFontSizeMultiplier() const { return defined.fontSizeMultiplier; }

  // text-align start and end as left or right. Unset and Auto keep them: the layout resolves them once the paragraph's
  // direction is known.
  [[nodiscard]] static CssTextAlign physicalTextAlign(const CssTextAlign align, const CssDirection direction) {
    if ((align != CssTextAlign::Start && align != CssTextAlign::End) ||
        (direction != CssDirection::Ltr && direction != CssDirection::Rtl)) {
      return align;
    }
    return (align == CssTextAlign::Start) != (direction == CssDirection::Rtl) ? CssTextAlign::Left
                                                                              : CssTextAlign::Right;
  }

  // Rewrites what layout reads physically into what the element means logically. Afterwards top, right, bottom and
  // left are block-start, inline-end, block-end and inline-start, and imageWidth/imageHeight the inline and block size,
  // as horizontal-tb names them; text-align start and end are left or right. Both arguments are the element's computed
  // values: the writing mode its CSS was written for, not the one the page is set in (Unset reads as horizontal-tb and
  // ltr). Line-relative properties (text-align left/right, float, text-indent) need nothing. CSS Writing Modes 3, 6.2.
  void resolveLogical(const CssWritingMode writingModeIn, const CssDirection directionIn) {
    textAlign = physicalTextAlign(textAlign, directionIn);
    if (writingModeIn != CssWritingMode::VerticalRl && writingModeIn != CssWritingMode::VerticalLr) return;
    const bool rl = writingModeIn == CssWritingMode::VerticalRl;  // block-start is the right side, else the left
    struct Side {
      CssLength length;
      bool defined;
    };
    // top, right, bottom, left in; block-start, inline-end, block-end, inline-start out.
    const auto turn = [rl](const Side top, const Side right, const Side bottom, const Side left, Side(&out)[4]) {
      out[0] = rl ? right : left;
      out[1] = bottom;
      out[2] = rl ? left : right;
      out[3] = top;
    };
    Side m[4];
    turn({marginTop, defined.marginTop != 0}, {marginRight, defined.marginRight != 0},
         {marginBottom, defined.marginBottom != 0}, {marginLeft, defined.marginLeft != 0}, m);
    marginTop = m[0].length;
    defined.marginTop = m[0].defined;
    marginRight = m[1].length;
    defined.marginRight = m[1].defined;
    marginBottom = m[2].length;
    defined.marginBottom = m[2].defined;
    marginLeft = m[3].length;
    defined.marginLeft = m[3].defined;
    Side pd[4];
    turn({paddingTop, defined.paddingTop != 0}, {paddingRight, defined.paddingRight != 0},
         {paddingBottom, defined.paddingBottom != 0}, {paddingLeft, defined.paddingLeft != 0}, pd);
    paddingTop = pd[0].length;
    defined.paddingTop = pd[0].defined;
    paddingRight = pd[1].length;
    defined.paddingRight = pd[1].defined;
    paddingBottom = pd[2].length;
    defined.paddingBottom = pd[2].defined;
    paddingLeft = pd[3].length;
    defined.paddingLeft = pd[3].defined;
    // A vertical box's height runs along its lines: the inline size, which layout reads as the width.
    const CssLength width = imageWidth;
    const uint32_t widthDefined = defined.imageWidth;
    imageWidth = imageHeight;
    defined.imageWidth = defined.imageHeight;
    imageHeight = width;
    defined.imageHeight = widthDefined;
    box.turnSides({rl ? CssBox::Right : CssBox::Left, CssBox::Bottom, rl ? CssBox::Left : CssBox::Right, CssBox::Top});
  }

  void reset() {
    textAlign = CssTextAlign::Left;
    fontStyle = CssFontStyle::Normal;
    fontWeight = CssFontWeight::Normal;
    textDecoration = CssTextDecoration::None;
    textIndent = CssLength{};
    marginTop = marginBottom = marginLeft = marginRight = CssLength{};
    paddingTop = paddingBottom = paddingLeft = paddingRight = CssLength{};
    imageHeight = imageWidth = CssLength{};
    display = CssDisplay::Block;
    verticalAlign = CssVerticalAlign::Baseline;
    verticalAlignShift = 0;
    verticalAlignPercent = false;
    listStyle = CssListStyle::Disc;
    pageBreakBefore = false;
    pageBreakAfter = false;
    lineHeightEm = TextScale::fromRaw(0);
    fontSizeMultiplier = TextScale();
    fontSizeRootRelative = false;
    cssFloat = CssFloat::None;
    smallCaps = false;
    colorTransparent = false;
    opacityZero = false;
    visibilityHidden = false;
    fontFamily = 0;
    box = CssBox{};
    writingMode = CssWritingMode::Unset;
    textOrientation = CssTextOrientation::Unset;
    textCombine = CssTextCombine::Unset;
    direction = CssDirection::Unset;
    unicodeBidi = CssUnicodeBidi::Unset;
    textEmphasis = 0;
    whiteSpace = CssWhiteSpace::Unset;
    initialLetter = 0;
    textTransform = CssTextTransform::Unset;
    defined.clearAll();
  }
};

// The flow properties sit in padding (after pageBreakAfter and after visibilityHidden), so they cost a style nothing;
// textEmphasis and the box fill the word after fontFamily. whiteSpace, initialLetter and the vertical-align length
// take the word after the flag word, the one CssStyle grew by when they and the box no longer fitted its padding;
// text-transform has bits of its last byte.
// Every member is 4-byte aligned or smaller, so the C3 lays it out as the host does.
static_assert(sizeof(CssStyle) == 132,
              "CssStyle grew: the flow properties, textEmphasis, the box, white-space, initial-letter, the "
              "vertical-align length or text-transform no longer fit its padding");
