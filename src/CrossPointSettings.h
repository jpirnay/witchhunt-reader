#pragma once
#include <HalStorage.h>
#include <TextScale.h>

#include <cstdint>
#include <cstdio>
#include <iosfwd>
#include <string>
#include <vector>

#include "ReadingStatsLimits.h"
#include "TouchUi.h"  // CP_TOUCH_UI
#include "components/themes/PanelMetrics.h"
#include "util/DictionaryRegistry.h"

namespace ButtonActionOptions {
struct Caps;
}

class CrossPointSettings {
 private:
  // Private constructor for singleton
  CrossPointSettings() = default;

  // Static instance
  static CrossPointSettings instance;

  void applyDeviceButtonDefaults();
  void applyDeviceDisplayDefaults();
#if CP_TOUCH_UI
  void applyDeviceTouchDefaults();
#endif

 public:
  // Delete copy constructor and assignment
  CrossPointSettings(const CrossPointSettings&) = delete;
  CrossPointSettings& operator=(const CrossPointSettings&) = delete;

  enum SLEEP_SCREEN_MODE {
    DARK = 0,
    LIGHT = 1,
    CUSTOM = 2,
    COVER = 3,
    BLANK = 4,
    COVER_CUSTOM = 5,
    OVERLAY = 6,
    QUICK_RESUME = 7,
    SLEEP_SCREEN_MODE_COUNT
  };
  enum SLEEP_SCREEN_COVER_MODE { FIT = 0, CROP = 1, SLEEP_SCREEN_COVER_MODE_COUNT };
  enum SLEEP_IMAGE_PICK_MODE { PICK_RANDOM = 0, PICK_SEQUENTIAL = 1, SLEEP_IMAGE_PICK_MODE_COUNT };
  enum SLEEP_SCREEN_COVER_FILTER {
    NO_FILTER = 0,
    BLACK_AND_WHITE = 1,
    INVERTED_BLACK_AND_WHITE = 2,
    // Greyscale like NO_FILTER, but stretches the image's own tonal range first.
    ADAPTIVE_TONE = 3,
    // Greyscale too, but levels via the histogram's own CDF rather than its endpoints.
    // Reaches bimodal images that ADAPTIVE_TONE leaves flat, at the cost of more dither
    // texture in smooth gradients -- see AdaptiveTone.h.
    EQUALIZE_TONE = 4,
    SLEEP_SCREEN_COVER_FILTER_COUNT
  };
  enum QUICK_RESUME_SLEEP_SCREEN {
    QUICK_RESUME_NEVER = 0,
    QUICK_RESUME_AFTER_TIMEOUT = 1,
    QUICK_RESUME_SLEEP_SCREEN_COUNT
  };

  enum STATUS_BAR_PROGRESS_BAR {
    BOOK_PROGRESS = 0,
    CHAPTER_PROGRESS = 1,
    HIDE_PROGRESS = 2,
    STATUS_BAR_PROGRESS_BAR_COUNT
  };
  enum STATUS_BAR_PROGRESS_BAR_THICKNESS {
    PROGRESS_BAR_THIN = 0,
    PROGRESS_BAR_NORMAL = 1,
    PROGRESS_BAR_THICK = 2,
    STATUS_BAR_PROGRESS_BAR_THICKNESS_COUNT
  };
  enum STATUS_BAR_TITLE { BOOK_TITLE = 0, CHAPTER_TITLE = 1, HIDE_TITLE = 2, STATUS_BAR_TITLE_COUNT };
  enum STATUS_BAR_TIME_LEFT {
    BOOK_TIME_LEFT = 0,
    CHAPTER_TIME_LEFT = 1,
    HIDE_TIME_LEFT = 2,
    STATUS_BAR_TIME_LEFT_COUNT
  };
  enum STATUS_BAR_ITEMS_POSITION {
    STATUS_BAR_ITEMS_TOP = 0,
    STATUS_BAR_ITEMS_BOTTOM = 1,
    STATUS_BAR_ITEMS_POSITION_COUNT
  };

  // Which end of the status-item lane the clock sits on. There is deliberately no centre option:
  // the middle of the lane is the title's slot, so a centred clock would either displace the title
  // or collide with it.
  enum STATUS_BAR_CLOCK_POSITION {
    STATUS_BAR_CLOCK_LEFT = 0,
    STATUS_BAR_CLOCK_RIGHT = 1,
    STATUS_BAR_CLOCK_POSITION_COUNT
  };

  enum ORIENTATION {
    PORTRAIT = 0,       // 480x800 logical coordinates (current default)
    LANDSCAPE_CW = 1,   // 800x480 logical coordinates, rotated 180° (swap top/bottom)
    INVERTED = 2,       // 480x800 logical coordinates, inverted
    LANDSCAPE_CCW = 3,  // 800x480 logical coordinates, native panel orientation
    ORIENTATION_COUNT
  };

  // Front button hardware identifiers (for remapping)
  enum FRONT_BUTTON_HARDWARE {
    FRONT_HW_BACK = 0,
    FRONT_HW_CONFIRM = 1,
    FRONT_HW_LEFT = 2,
    FRONT_HW_RIGHT = 3,
    FRONT_BUTTON_HARDWARE_COUNT
  };

  // Font family options (built-in fonts only; SD card fonts use sdFontFamilyName)
  enum FONT_FAMILY { SERIF = 0, NOTOSANS = 1, FONT_FAMILY_COUNT };
  static constexpr uint8_t BUILTIN_FONT_COUNT = FONT_FAMILY_COUNT;
  // Publisher Fonts: what of a book's embedded fonts the reader uses. Off and Body Text keep Stage A's stored 0/1;
  // the mode names follow crosspoint-reader PR #3934 (Justin Mitchell).
  enum PUBLISHER_FONTS {
    PUBLISHER_FONTS_OFF = 0,      // nothing from the book
    PUBLISHER_FONTS_BODY = 1,     // its body family as the book's font
    PUBLISHER_FONTS_ACCENTS = 2,  // the reader's font for the body, the book's other families where it uses them
    PUBLISHER_FONTS_ALL = 3,      // Body Text and Accents
    PUBLISHER_FONTS_COUNT
  };
  // Font size options, in ASCENDING PIXEL ORDER, which is also the order the settings UI shows
  // them in -- a row's option index IS its stored value everywhere (device selector, web API,
  // settings JSON), so the two cannot be allowed to disagree.
  //
  // These values are PERSISTED and they were NOT always in this order. PT_10 was appended as 4
  // and sat between PT_18 and nothing, so the picker read "Small Medium Large X-Large
  // Tiny". That was tolerable while the labels were adjectives; it is plainly broken once they
  // read "12pt 14pt 16pt 18pt 10pt". Rather than add an index-to-value indirection for the sake
  // of one misplaced entry, the values are renumbered and old files are migrated on load -- see
  // FONT_SIZE_ORDER_VERSION and remapLegacyFontSize().
  //
  // Named by POINT SIZE, not by adjective. The adjectives were never accurate -- "medium" was
  // whatever 14 pt happened to be -- they ran out at "extra large" and degenerated into XX_LARGE,
  // and the labels a reader sees have been point sizes since the UI stopped guessing at names.
  // Only the VALUES are persisted, never the identifiers, so the rename cost nothing.
  //
  // PT_20/22/24/26 have no faces of their own: they render the 18 pt master scaled (see
  // BUILTIN_FACE_MAX_POINTS and GfxRenderer::insertScaledFont). In every other respect they are
  // ordinary rungs -- selectable as the default size, available as a per-book override, and
  // cached separately because each carries its own font ID.
  enum FONT_SIZE {
    PT_10 = 0,
    PT_12 = 1,
    PT_14 = 2,
    PT_16 = 3,
    PT_18 = 4,
    PT_20 = 5,
    PT_22 = 6,
    PT_24 = 7,
    PT_26 = 8,
    FONT_SIZE_COUNT
  };

  /// Bumped when the meaning of a stored reader size changes. A settings or recent-books file
  /// stamped lower holds values in an older meaning and is converted as it loads.
  ///
  /// 1 = PT_10 moved from 4 to 0 and everything below it shifted up one, so the enum runs in
  ///     pixel order.
  /// 2 = the values are point sizes, not FONT_SIZE values. An SD family offers the sizes it was
  ///     built at (7 pt, 13 pt), which no fixed enum can name.
  static constexpr uint8_t FONT_SIZE_ORDER_VERSION = 2;
  /// The first stamp whose values are point sizes. A fixed 2, not FONT_SIZE_ORDER_VERSION: a later
  /// bump must not turn every version-2 file back into enum values.
  static constexpr uint8_t FIRST_POINT_SIZE_VERSION = 2;

  /// Reader sizes are stored as POINT SIZES: fontPointSize and a book's fontSizeOverride. FONT_SIZE survives only as
  /// the built-in ladder, i.e. which faces exist.
  static constexpr uint8_t DEFAULT_FONT_POINT_SIZE = PanelMetrics::capped(14, 10);
  /// Bounds for a stored point size. A book's override is an int8_t with -1 for "follow the
  /// default", which caps it at 127. No .cpfont comes near that: the converter refuses a line
  /// height over 255 px, about 100 pt at 150 DPI. 1 is what SdCardFontRegistry::parseFilename()
  /// accepts.
  static constexpr uint8_t MIN_FONT_POINT_SIZE = 1;
  static constexpr uint8_t MAX_FONT_POINT_SIZE = 127;

  /// A persisted FONT_SIZE from a file stamped `fileVersion` (0 or 1), in the version-1 numbering.
  ///
  /// Out-of-range input is returned untouched rather than guessed at: it is either a
  /// hand-edited file or a value from a firmware newer than this one, and both are better left
  /// for the caller's own clamp to deal with.
  static constexpr uint8_t remapLegacyFontSize(const uint8_t stored, const uint8_t fileVersion) {
    if (fileVersion >= 1) return stored;
    // v0: PT_12=0 PT_14=1 PT_16=2 PT_18=3 PT_10=4. PT_20 did not exist.
    switch (stored) {
      case 0:
        return PT_12;
      case 1:
        return PT_14;
      case 2:
        return PT_16;
      case 3:
        return PT_18;
      case 4:
        return PT_10;
      default:
        return stored;
    }
  }

  /// A reader size read from a file stamped `fileVersion`, as a point size. Returns 0 when the
  /// stored value is unusable: absent (pass -1), out of range, or a FONT_SIZE no rung carries.
  ///
  /// The caller supplies the fallback because it differs: a setting falls back to
  /// DEFAULT_FONT_POINT_SIZE, a book's override to "follow the default".
  static constexpr uint8_t fontPointSizeFromStored(const int stored, const uint8_t fileVersion) {
    if (stored < 0 || stored > 255) return 0;
    const auto value = static_cast<uint8_t>(stored);
    if (fileVersion >= FIRST_POINT_SIZE_VERSION) {
      return value >= MIN_FONT_POINT_SIZE && value <= MAX_FONT_POINT_SIZE ? value : 0;
    }
    return fontSizePoints(remapLegacyFontSize(value, fileVersion));
  }

  /// The reader size ladder: every rung in ASCENDING PIXEL order, paired with the point size its
  /// faces are generated at.
  ///
  /// ONE table because there were four — this list, a copy in the heading size ladder, the
  /// point-size map in SdCardFontSystem.cpp, and the pair of arrays in
  /// EpubReaderActivity::buildReaderFontSizeLadder(). Adding PT_20 meant updating all of them,
  /// and each failed differently and silently when missed: "one size bigger" would skip the new
  /// rung, SD fonts would load the wrong point size, the heading ladder would ignore it.
  ///
  /// FONT_SIZE values are frozen history: files stamped before FIRST_POINT_SIZE_VERSION stored them,
  /// and fontPointSizeFromStored() reads those files by these values. Never renumber or insert a
  /// rung in the middle -- an old file's "1" would then name a different size.
  ///
  /// Adding a size at the TOP is: append a rung here, add the case to getBuiltinReaderFontId(), and
  /// add it to SYNTH_FONT_SIZES in lib/EpdFont/scripts/font-sizes.sh for its font ID. main.cpp
  /// registers every rung above BUILTIN_FACE_MAX_POINTS as the master scaled, so it needs nothing.
  struct ReaderFontRung {
    FONT_SIZE size;
    uint8_t points;  ///< the point size it renders at
  };
  static constexpr ReaderFontRung FONT_SIZE_RUNGS[] = {
      {PT_10, 10}, {PT_12, 12}, {PT_14, 14}, {PT_16, 16}, {PT_18, 18},
      {PT_20, 20}, {PT_22, 22}, {PT_24, 24}, {PT_26, 26},
  };
  static constexpr int FONT_SIZE_RUNG_COUNT = static_cast<int>(sizeof(FONT_SIZE_RUNGS) / sizeof(FONT_SIZE_RUNGS[0]));

  /// The largest rung with faces of its own (font-sizes.sh's SYNTH_FONT_MASTER, which must agree).
  /// Every rung above it has none and draws this size's faces enlarged, at builtinFaceScale(), so
  /// its faces are the master. 20 pt had faces until they were dropped for the flash they took.
  static constexpr uint8_t BUILTIN_FACE_MAX_POINTS = 18;

  /// The scale a built-in rung draws its faces at: exactly 1 for a rung with faces of its own, its
  /// size over the master's above that -- 20 pt is the 18 pt faces at x1.11.
  static constexpr TextScale builtinFaceScale(const uint8_t points) {
    return points > BUILTIN_FACE_MAX_POINTS ? TextScale::ratio(points, BUILTIN_FACE_MAX_POINTS) : TextScale();
  }

  /// The point size a FONT_SIZE renders at, or 0 if it names no rung.
  static constexpr uint8_t fontSizePoints(const uint8_t size) {
    for (const ReaderFontRung& r : FONT_SIZE_RUNGS) {
      if (r.size == size) return r.points;
    }
    return 0;
  }
  /// Every FONT_SIZE value must name exactly one rung. The settings UI indexes its label list by
  /// enum VALUE, so a value with no rung would render as a blank, selectable row.
  static constexpr bool ladderCoversEveryFontSize() {
    for (int v = 0; v < FONT_SIZE_COUNT; ++v) {
      if (fontSizePoints(static_cast<uint8_t>(v)) == 0) return false;
    }
    return true;
  }

  /// The built-in rung that draws `pt`: the closest one, ties to the smaller. Built-in faces exist
  /// only on the ladder, so a size chosen under an SD family is drawn with the nearest of them.
  /// Must agree with ReaderSizeList::builtin().snap(), which is what the settings row shows.
  static constexpr FONT_SIZE builtinRungForPoints(const uint8_t pt) {
    FONT_SIZE best = FONT_SIZE_RUNGS[0].size;
    int bestDiff = 256;
    for (const ReaderFontRung& r : FONT_SIZE_RUNGS) {
      const int diff = r.points > pt ? r.points - pt : pt - r.points;
      if (diff < bestDiff) {
        best = r.size;
        bestDiff = diff;
      }
    }
    return best;
  }

  // Stored by number, in LineSpacingStep's order (Epub/LineSpacing.h): a percentage of Normal, then FROM_BOOK, Book's
  // style. Renumbered at LINE_SPACING_ORDER_VERSION 1 and 2; older files are converted as they load.
  enum LINE_COMPRESSION {
    LINE_SPACING_80 = 0,
    LINE_SPACING_85 = 1,
    LINE_SPACING_90 = 2,
    LINE_SPACING_95 = 3,
    LINE_SPACING_100 = 4,
    LINE_SPACING_110 = 5,
    LINE_SPACING_120 = 6,
    LINE_SPACING_130 = 7,
    LINE_SPACING_145 = 8,
    LINE_SPACING_160 = 9,
    LINE_SPACING_175 = 10,
    FROM_BOOK = 11,
    LINE_COMPRESSION_COUNT
  };
  // Stored by number, in ParagraphIndent's order (Epub/ParagraphIndent.h): none, four sizes in ems, then Book's style.
  enum PARAGRAPH_INDENT {
    PARAGRAPH_INDENT_NONE = 0,
    PARAGRAPH_INDENT_HALF_EM = 1,
    PARAGRAPH_INDENT_ONE_EM = 2,
    PARAGRAPH_INDENT_ONE_AND_HALF_EM = 3,
    PARAGRAPH_INDENT_TWO_EM = 4,
    PARAGRAPH_INDENT_FROM_BOOK = 5,
    PARAGRAPH_INDENT_COUNT
  };
  // Stored by number, a step of Epub/TextSpacing.h each: the font's own word space, and nothing between letters.
  static constexpr uint8_t WORD_SPACING_DEFAULT = 4;
  static constexpr uint8_t CHARACTER_SPACING_DEFAULT = 5;
  // Stored by number, in VerticalText's order (Epub/FlowContext.h).
  enum VERTICAL_TEXT { VERTICAL_TEXT_AUTOMATIC = 0, VERTICAL_TEXT_ON = 1, VERTICAL_TEXT_OFF = 2, VERTICAL_TEXT_COUNT };
  // Whether a vertical book's page-turn buttons follow its page progression or keep their usual sides.
  enum PAGE_TURN_BUTTONS { PAGE_TURN_FOLLOW_BOOK = 0, PAGE_TURN_FIXED = 1, PAGE_TURN_BUTTONS_COUNT };
  enum PARAGRAPH_ALIGNMENT {
    JUSTIFIED = 0,
    LEFT_ALIGN = 1,
    CENTER_ALIGN = 2,
    RIGHT_ALIGN = 3,
    BOOK_STYLE = 4,
    PARAGRAPH_ALIGNMENT_COUNT
  };

  // Hide battery percentage
  enum HIDE_BATTERY_PERCENTAGE { HIDE_NEVER = 0, HIDE_READER = 1, HIDE_ALWAYS = 2, HIDE_BATTERY_PERCENTAGE_COUNT };

  // Lyra Tiles' Home: one of its ready-made layouts. Positional: append, never reorder.
  enum HOME_LAYOUT {
    HOME_LAYOUT_READER = 0,
    HOME_LAYOUT_DASHBOARD = 1,
    HOME_LAYOUT_GALLERY = 2,
    HOME_LAYOUT_CUSTOM = 3
  };

  // First day of the week. Saturday is where Persian and much of the Arabic-speaking world start it.
  enum FIRST_DAY_OF_WEEK { WEEK_STARTS_MONDAY = 0, WEEK_STARTS_SUNDAY = 1, WEEK_STARTS_SATURDAY = 2 };

  // UI Theme. Lyra Tiles took over 2 from Lyra Extended (three books on Home), which it replaced:
  // a stored 2 opens Lyra Tiles. 4 was Lyra Tiles on test builds only; out of range, it loads as
  // the default.
  enum UI_THEME { CLASSIC = 0, LYRA = 1, LYRA_TILES = 2, LYRA_CAROUSEL = 3 };

  // Size of the menu/chrome text. Each step rebinds the three logical UI font IDs one rung up
  // the device's UI font ladder (applyUiFontScale() in main.cpp) and adds the matching pixels to
  // every metric that has to hold a line of UI text (UiFontLadder::applyTo() in UiFontScale.h).
  //
  // Deliberately does NOT touch the reader's own font or its status bar: those feed the text
  // viewport, and changing the viewport invalidates every book's pagination cache. This setting
  // is about making menu rows easier to hit, not about re-laying-out books.
  enum UI_FONT_SIZE { UI_FONT_SIZE_DEFAULT = 0, UI_FONT_SIZE_LARGE = 1, UI_FONT_SIZE_COUNT };

  // Image rendering in EPUB reader. Stored by number: a new value goes last. IMAGES_DISPLAY_BW lays images out as
  // IMAGES_DISPLAY does and draws them in black and white, with no gray pass (activities/reader/ReaderImageMode.h).
  enum IMAGE_RENDERING {
    IMAGES_DISPLAY = 0,
    IMAGES_PLACEHOLDER = 1,
    IMAGES_SUPPRESS = 2,
    IMAGES_DISPLAY_BW = 3,
    IMAGE_RENDERING_COUNT
  };

  // Text Anti-Aliasing (activities/settings/TextAntiAliasingOption.h). Stored by number: a new value goes last. Off and
  // Fast keep the 0 and 1 of the switch the setting was, so an install that had it on gets Fast, the default. Fast puts
  // a text page and its grey up in one refresh where the panel can (one grey level), Two-Pass shows the page and then
  // its grey (two levels); on any other panel both are the board's anti-aliasing.
  enum TEXT_ANTI_ALIASING { TEXT_AA_OFF = 0, TEXT_AA_FAST = 1, TEXT_AA_TWO_PASS = 2, TEXT_AA_COUNT };

  // File browser sort mode (per-session, not persisted)
  enum FILE_SORT_MODE { SORT_BY_NAME = 0, SORT_BY_DATE = 1, SORT_BY_SIZE = 2, SORT_BY_TYPE = 3, FILE_SORT_MODE_COUNT };

  // File browser sort direction (per-session, not persisted)
  enum FILE_SORT_DIRECTION { SORT_ASCENDING = 0, SORT_DESCENDING = 1, FILE_SORT_DIRECTION_COUNT };

  // How Browse Files shows a book: its filename; its title, author, series and progress; or its
  // cover in a grid.
  enum FILE_BROWSER_VIEW {
    BROWSER_VIEW_FILES = 0,
    BROWSER_VIEW_DETAILS = 1,
    BROWSER_VIEW_COVERS = 2,
    FILE_BROWSER_VIEW_COUNT
  };

  // Action mapped to each tilt gesture direction.
  enum TILT_GESTURE_ACTION {
    TILT_ACT_NONE = 0,
    TILT_ACT_NEXT_PAGE = 1,
    TILT_ACT_PREV_PAGE = 2,
    TILT_GESTURE_ACTION_COUNT
  };

  // The tilt that turns pages: a twist about the text's vertical axis (right edge away or toward), or a flip about
  // its horizontal one (top edge away or toward). TiltRate::Axis in the same order.
  enum TILT_AXIS { TILT_AXIS_SIDEWAYS = 0, TILT_AXIS_FORWARD_BACK = 1, TILT_AXIS_COUNT };

  // Whether touch drives the non-reader screens at all. See touchUiControls.
  enum TOUCH_UI_CONTROLS { TOUCH_UI_OFF = 0, TOUCH_UI_ON = 1, TOUCH_UI_CONTROLS_COUNT };

  // Whether a list-row tap activates immediately or first moves selection.
  enum TOUCH_LIST_ACTIVATION {
    TOUCH_LIST_SELECT_THEN_ACTIVATE = 0,
    TOUCH_LIST_ACTIVATE_IMMEDIATELY = 1,
    TOUCH_LIST_ACTIVATION_COUNT
  };

  // How the reading surface responds to touch. Off leaves the page inert, so a
  // thumb resting on the panel can never turn a page (see
  // docs/contributing/touch-architecture.md, "Gating").
  enum TOUCH_READER_CONTROLS {
    TOUCH_READER_OFF = 0,
    TOUCH_READER_ON = 1,             // tap the outer thirds: left = back, right = forward
    TOUCH_READER_SWIPE = 2,          // horizontal swipes turn pages; taps stay free
    TOUCH_READER_INVERTED_TAP = 3,   // mirrored tap zones
    TOUCH_READER_TAP_AND_SWIPE = 4,  // the tap zones and horizontal swipes both turn pages
    TOUCH_READER_CONTROLS_COUNT
  };
  // Which contacts turn a page in `mode`: the reader (ReaderUtils::detectTouchPageTurn) and the gesture labels
  // (TouchGestures::builtinLabelFor, the Gesture Actions overview) read the modes through these two, so they agree.
  static constexpr bool touchReaderTapsTurnPages(const uint8_t mode) {
    return mode == TOUCH_READER_ON || mode == TOUCH_READER_INVERTED_TAP || mode == TOUCH_READER_TAP_AND_SWIPE;
  }
  static constexpr bool touchReaderSwipesTurnPages(const uint8_t mode) {
    return mode == TOUCH_READER_SWIPE || mode == TOUCH_READER_TAP_AND_SWIPE;
  }

  // Text darkness for AA glyph rendering (forwarded to GfxRenderer::setTextDarkness)
  enum TEXT_DARKNESS {
    DARKNESS_NORMAL = 0,      // true 4-level AA
    DARKNESS_DARK = 1,        // historical default — bolder dark-gray AA
    DARKNESS_EXTRA_DARK = 2,  // both AA shades pushed to darkest gray state
    DARKNESS_MAXIMUM = 3,     // skip grayscale passes — AA pixels stay solid black from BW pass
    // Lighter than NORMAL: both AA shades take the LIGHT tone instead of their
    // own. Appended rather than placed at 0, where it belongs on a darkness
    // scale, because this value is PERSISTED — inserting would silently turn
    // every saved DARKNESS_DARK into DARKNESS_NORMAL and so on down the list.
    // The menu therefore reads Normal, Dark, Extra Dark, Maximum, Lighter.
    DARKNESS_LIGHT = 4,
    TEXT_DARKNESS_COUNT
  };
  // How much heavier than its file a TTF or OTF reading font is drawn, in the steps the font engine counts
  // (ttf::kMaxWeight): each adds half of 1/64 em to every stroke. Built-in and .cpfont fonts are bitmaps and have none.
  enum FONT_WEIGHT {
    FONT_WEIGHT_NORMAL = 0,
    FONT_WEIGHT_HALF = 1,
    FONT_WEIGHT_ONE = 2,
    FONT_WEIGHT_ONE_AND_HALF = 3,
    FONT_WEIGHT_COUNT
  };
#ifdef ENABLE_IMAGE_DITHERING_EXTENSION
  enum IMAGE_DITHERING {
    IMAGE_DITHER_BAYER = 0,
    IMAGE_DITHER_ATKINSON = 1,
    IMAGE_DITHER_DIFFUSED_BAYER = 2,
    IMAGE_DITHERING_COUNT
  };
#else
  enum IMAGE_DITHERING { IMAGE_DITHER_BAYER = 0, IMAGE_DITHERING_COUNT };
#endif

  // RETIRED. Kept only so the value this firmware has been persisting under "timeZone" can be
  // read back and migrated into clockTimezone, which indexes the table in util/Timezones.cpp.
  // Nothing selects a timezone through these any more -- see LEGACY_TO_TABLE, which records
  // where each one lands. Do not add to this enum; add to the table.
  enum LEGACY_TIMEZONE {
    TZ_UTC = 0,
    TZ_CET = 1,
    TZ_EET = 2,
    TZ_MSK = 3,
    TZ_UTC_PLUS4 = 4,
    TZ_IST = 5,
    TZ_UTC_PLUS7 = 6,
    TZ_UTC_PLUS8 = 7,
    TZ_UTC_PLUS9 = 8,
    TZ_AEST = 9,
    TZ_NZST = 10,
    TZ_UTC_MINUS3 = 11,
    TZ_EST = 12,
    TZ_CST = 13,
    TZ_MST = 14,
    TZ_PST = 15,
    TZ_AST_ADT = 16,
    TZ_ACST_ACDT = 17,
    TZ_AKST_AKDT = 18,
    TZ_LEGACY_COUNT = 19
  };

  // Sleep screen settings
  uint8_t sleepScreen = DARK;
  // Sleep screen cover mode settings
  uint8_t sleepScreenCoverMode = FIT;
  // Sleep screen cover filter
  uint8_t sleepScreenCoverFilter = NO_FILTER;
  // Apply information overlay with reading progress on sleep cover
  uint8_t sleepCoverOverlay = 0;
  // Sleep image pick mode (random vs sequential walk-through)
  uint8_t sleepImagePickMode = PICK_RANDOM;
  // Quick Resume on Timeout: keep current page on display with a moon icon when sleeping by timeout,
  // and on wake restore the page directly (skipping the boot screen).
  uint8_t quickResumeSleepScreen = QUICK_RESUME_NEVER;
  // Status bar settings
  uint8_t statusBarChapterPageCount = 1;
  // Printed ("physical") page number from the book's page-list. Drawn in parentheses to the left of
  // the device page counter when both share a location; otherwise on its own. Default on.
  uint8_t statusBarPrintedPage = 1;
  uint8_t statusBarBookProgressPercentage = 1;
  // An estimate of the time the rest of the chapter or the book will take (ReadingPace).
  uint8_t statusBarTimeLeft = HIDE_TIME_LEFT;
  uint8_t statusBarUpperProgressBar = HIDE_PROGRESS;
  uint8_t statusBarUpperProgressBarThickness = PROGRESS_BAR_NORMAL;
  uint8_t statusBarLowerProgressBar = HIDE_PROGRESS;
  uint8_t statusBarLowerProgressBarThickness = PROGRESS_BAR_NORMAL;
  uint8_t statusBarItemsPosition = STATUS_BAR_ITEMS_BOTTOM;
  uint8_t statusBarTitle = CHAPTER_TITLE;
  uint8_t statusBarBattery = 1;
  // Text rendering settings
  uint8_t extraParagraphSpacing = 1;
  // A body paragraph's first-line indent: Book's Style (the book's, one em where it sets none and extra paragraph
  // spacing is off), or a size the reader chose. See ParagraphIndent.h.
  uint8_t paragraphIndent = PARAGRAPH_INDENT_FROM_BOOK;
  // The gaps between words and the space between letters, each a step of TextSpacing.h.
  uint8_t wordSpacing = WORD_SPACING_DEFAULT;
  uint8_t characterSpacing = CHARACTER_SPACING_DEFAULT;
  // The interval Auto Turn last ran at, in seconds: where its picker opens. The reader starts it from the menu.
  uint8_t autoTurnSeconds = 30;
#if defined(FREEINK_DEVICE_MURPHY) && FREEINK_DEVICE_MURPHY && !FREEINK_MURPHY_GRAY
  uint8_t textAntiAliasing = TEXT_AA_OFF;  // the panel has no gray: the pass would only cost time
#else
  uint8_t textAntiAliasing = TEXT_AA_FAST;
#endif
  // Text darkness (0 = normal, 1 = dark, 2 = extra dark). Default 1 preserves
  // historical AA rendering (both grayscale shades drawn in the MSB pass).
  uint8_t textDarkness = DARKNESS_DARK;
  uint8_t fontWeight = FONT_WEIGHT_NORMAL;
  // EPUB reading orientation settings
  // 0 = portrait (default), 1 = landscape clockwise, 2 = inverted, 3 = landscape counter-clockwise
  uint8_t orientation = PORTRAIT;
  // Front button remap (logical -> hardware)
  // Used by MappedInputManager to translate logical buttons into physical front buttons.
  uint8_t frontButtonBack = FRONT_HW_BACK;
  uint8_t frontButtonConfirm = FRONT_HW_CONFIRM;
  uint8_t frontButtonLeft = FRONT_HW_LEFT;
  uint8_t frontButtonRight = FRONT_HW_RIGHT;
  // Reader font settings (EPUB)
  uint8_t fontFamily = SERIF;
  // SD card font family name (empty = use built-in fontFamily)
  char sdFontFamilyName[32] = "";
  // Backup Font: the .ttf/.otf family on the card that draws the characters the reading font lacks (empty: the
  // built-in Noto Sans alone does).
  char backupFontFamilyName[32] = "";
  // Folder name under /dictionaries (or /.dictionaries) of the StarDict
  // dictionary used for word lookup; empty means no dictionary is selected.
  // A folder NAME, not a path: DictionaryRegistry::resolveBasePath rejects
  // separators and dot prefixes so a hand-edited value cannot escape the roots.
  // As long as any name the registry lists, which it reads in MAX_NAME_BYTES.
  char dictionaryName[DictionaryRegistry::MAX_NAME_BYTES] = "";
  // Point size of the EPUB reader font, persisted as "fontSize". Shown and drawn snapped to the
  // sizes the active family offers (ReaderSizeList), never rewritten to them.
  uint8_t fontPointSize = DEFAULT_FONT_POINT_SIZE;
  uint8_t lineSpacing = LINE_SPACING_100;
  uint8_t verticalText = VERTICAL_TEXT_AUTOMATIC;
  uint8_t pageTurnButtons = PAGE_TURN_FOLLOW_BOOK;
  uint8_t paragraphAlignment = JUSTIFIED;
  // Auto-sleep timeout in minutes (0 = never sleep, 1-60).
  uint8_t sleepTimeoutMinutes = 10;
  // The timeout powers off, as BTN_POWER_OFF does, instead of sleeping.
  uint8_t powerOffOnTimeout = 0;
  // Full-refresh frequency in pages (0 = never full-refresh, 1-60).
#if defined(FREEINK_DEVICE_MURPHY) && FREEINK_DEVICE_MURPHY
  uint8_t refreshFrequencyPages = 5;
#else
  uint8_t refreshFrequencyPages = 15;
#endif
  // Perform a half refresh on the page immediately following an EPUB page that displayed images.
  uint8_t halfRefreshAfterImagePage = 1;
  // A 240 px column leaves wide gaps without it.
  uint8_t hyphenationEnabled = PanelMetrics::COMPACT ? 1 : 0;
  // Widow and orphan control: a page ends early rather than leave a paragraph's first or last line alone on it.
  // Off, every page fills (#579: on a page of ten lines the rule could leave two empty).
  uint8_t widowOrphanControl = 1;
  // Page Fill: what is left at the foot of a full page goes between its lines, so that pages end at the same height.
  uint8_t pageFill = 0;
  // Snap near-body font sizes (within ±10% of the body size) to plain body text, so publisher
  // sizing renders native — both inline wrappers like <span style="font-size:0.92em"> around whole
  // paragraphs and a size stated on the block itself (p.body { font-size: 1.1em }). Default on.
  uint8_t fontSizeNormalization = 1;

  // The reader's margins, in pixels on top of the panel's viewable insets (ReaderUtils::addReaderMargins): Top &
  // Bottom, never less than the status bar there, and Left & Right. One "screenMargin" for all four sides before; a
  // file with only that key gives it to both (screenMarginFromStored).
  static constexpr uint8_t SCREEN_MARGIN_MIN = 5;
  static constexpr uint8_t SCREEN_MARGIN_MAX = 40;
  static constexpr uint8_t SCREEN_MARGIN_STEP = 5;
  static constexpr uint8_t DEFAULT_SCREEN_MARGIN = 5;
  uint8_t screenMarginVertical = DEFAULT_SCREEN_MARGIN;
  uint8_t screenMarginHorizontal = DEFAULT_SCREEN_MARGIN;
  /// A reader margin read from a settings file: its own key's value (`stored`, -1 when the file has none), else the one
  /// margin of a file from before the two (`legacy`, -1 when absent), else the default. Clamped to the rows' range, as
  /// the settings loop clamps a value row.
  static constexpr uint8_t screenMarginFromStored(const int stored, const int legacy) {
    const int value = stored >= 0 ? stored : legacy >= 0 ? legacy : DEFAULT_SCREEN_MARGIN;
    return static_cast<uint8_t>(value < SCREEN_MARGIN_MIN   ? SCREEN_MARGIN_MIN
                                : value > SCREEN_MARGIN_MAX ? SCREEN_MARGIN_MAX
                                                            : value);
  }

  // Extra clearance from the panel edge, on TOP of the board profile's own viewableInsets --
  // see GfxRenderer::setViewablePaddingProvider. The profile says where the case covers the
  // glass; this says how much further in the reader wants content to sit, because on some
  // boards (the T5 S3) the plastic cover comes near enough to the live pixels that text at the
  // profile inset is hard to read.
  //
  // 0 = Narrow, i.e. exactly what the board declares and what every device did before this
  // existed, so the default changes nothing anywhere.
  enum EDGE_MARGIN : uint8_t { EDGE_MARGIN_NARROW = 0, EDGE_MARGIN_MEDIUM, EDGE_MARGIN_LARGE };
  uint8_t edgeMargin = EDGE_MARGIN_NARROW;
  static constexpr int EDGE_MARGIN_STEP_PX = 5;
  // Pixels to inset each edge by. Clamped against a corrupt settings file rather than trusted:
  // this reaches a renderer that has no other opinion about it.
  int getEdgeMarginPadding() const {
    const uint8_t step = edgeMargin <= EDGE_MARGIN_LARGE ? edgeMargin : EDGE_MARGIN_NARROW;
    return step * EDGE_MARGIN_STEP_PX;
  }
  // OPDS download destination folder ("" = SD root). Global; edited from the
  // OPDS server list. Persisted via a category-less SettingInfo::String in
  // SettingsList.h, so it stays out of the on-device Settings screen.
  char opdsDownloadFolder[64] = "";
  // On-disk filename format for OPDS downloads (0=Author-Title default, 1=Title-Author,
  // 2=Title). See OpdsFilenameFormat. Persisted via a category-less SettingInfo::Enum,
  // edited from the OPDS server list; hidden from the on-device Settings screen.
  uint8_t opdsFilenameFormat = 0;
  // Hide battery percentage
  uint8_t hideBatteryPercentage = HIDE_NEVER;
  // UI Theme
  uint8_t uiTheme = LYRA_TILES;
  // Acknowledge a press that starts a slow screen change. See ActivityManager::showBusyIndicator().
  uint8_t showBusyIndicator = 1;
  // NOT a preference: the measured cost of a FAST refresh on this panel, carried across boots so
  // the first decision after a reboot is as good as the last one before it. Written from
  // HalDisplay's measurement, never from the UI, and absent from the JSON settings file for that
  // reason. 0 means not yet measured.
  uint16_t measuredFastRefreshMs = 0;
  // Menu/chrome text size (UI_FONT_SIZE)
  uint8_t uiFontSize = UI_FONT_SIZE_DEFAULT;
  // Dark Mode: every screen but the sleep screens and the image viewer white on black. A DarkMode::Setting: off, on,
  // or Scheduled, from darkModeFrom to darkModeUntil (half-hour slots of the day, DarkMode::SLOT_MINUTES). See
  // DarkMode.h; what the screens follow now is DarkModeNow::isDark().
  uint8_t darkMode = 0;
  uint8_t darkModeFrom = 44;   // 22:00
  uint8_t darkModeUntil = 14;  // 07:00
  // Sunlight fading compensation
  uint8_t fadingFix = 0;
  // The X3's full refresh outside the reader's pages runs the full sync, as up to 2.55, not the plain `_half`
  // (HalfSettlePlan). On by default: from 2.56 the plain `_half` (about 0.7 s against about 2.2 s) let whites darken
  // and mottle on some panels (#1180), and the full sync cleared that on the reporter's X3. Off trades that for speed.
  uint8_t thoroughFullRefresh = 1;
  // --- Frontlight / backlight (boards with FrontlightConfig; T5S3, X4 Pro) ---
  // Brightness is a 0-100 percentage the SDK maps through a perceptual gamma
  // curve. The floor the UI offers is HalFrontlight::MIN_BRIGHTNESS, not 0:
  // "off" is frontlightOn, not a zero level.
  uint8_t frontlightBrightness = 60;
  // Warm/cool mix, 0 = fully cool .. 100 = fully warm. Only meaningful on a
  // two-channel board (X4 Pro); inert on the T5S3's single backlight channel.
  uint8_t frontlightWarmth = 50;
  uint8_t frontlightOn = 0;
  // Whether waking restores the light. Off by default so a device that wakes in
  // a dark bag does not light up; brightness/warmth are always restored.
  uint8_t frontlightRestoreOnWake = 1;
  // What a board's slide switch (BOOX Picco) controls. Its position sets that at boot and on every move; the setting
  // itself stays free to change in between. Persisted as a number: append only.
  enum SLIDE_SWITCH_ACTION : uint8_t {
    SLIDE_SWITCH_READING_LIGHT = 0,
    SLIDE_SWITCH_DARK_MODE = 1,
    SLIDE_SWITCH_NOTHING = 2,
    SLIDE_SWITCH_TOUCH = 3,  // on: touch on; off: Touch Lock
    SLIDE_SWITCH_ACTION_COUNT
  };
  uint8_t slideSwitchAction = SLIDE_SWITCH_READING_LIGHT;
  // Use book's embedded CSS styles for EPUB rendering (1 = enabled, 0 = disabled)
  uint8_t embeddedStyle = 1;
  // Publisher Fonts (PUBLISHER_FONTS; BookFonts). Off by default: opening a book in its own font installs its family
  // into the single glyph store, and so does the next book.
  uint8_t publisherFonts = PUBLISHER_FONTS_OFF;
  // Show hidden files/directories (starting with '.') in the file browser (0 = hidden, 1 = show)
  uint8_t showHiddenFiles = 0;
  // Show file extensions in the file browser (0 = hidden, 1 = show)
  uint8_t showFileExtensions = 0;
  // Browse Files view (FILE_BROWSER_VIEW). Not All Files or the pickers, which list files.
  uint8_t fileBrowserView = BROWSER_VIEW_FILES;
  // Image rendering mode in EPUB reader
  uint8_t imageRendering = IMAGES_DISPLAY;
  // Show a placeholder for large images (>800×600 source pixels) instead of decoding immediately.
  // The user can press OK on the placeholder page to decode the image on demand.
  uint8_t largeImagePlaceholder = 1;
  // Tilt page turns (boards with an IMU: X3, Picco).
  uint8_t tiltPageTurn = 0;
  uint8_t tiltAxis = TILT_AXIS_SIDEWAYS;
  // Action for a tilt to the right (Sideways) or forward (ForwardBack): that edge of the text moves away.
  uint8_t tiltPositiveAction = TILT_ACT_NEXT_PAGE;
  // Action for a tilt to the left or back.
  uint8_t tiltNegativeAction = TILT_ACT_PREV_PAGE;
  // The reader turns to the way the device is held (boards with an IMU).
  uint8_t autoRotate = 0;
  // Touch page turning on the reading surface (touch boards only). Defaults to
  // tap zones, which is what upstream ships; the X4 Pro has no back/confirm
  // button, so leaving it off would strand the reader.
  uint8_t touchReaderControls = TOUCH_READER_ON;
  // Whether touch does anything OUTSIDE the reader: tapping list rows, book
  // covers, the home menu, the on-screen button-hint strip, and the back/home
  // edge gestures. Off leaves those screens button-only, for a device carried in
  // a bag or read one-handed where a stray brush kept selecting things.
  //
  // The reader is deliberately not covered — it has touchReaderControls, and one
  // behaviour with two switches is a support question waiting to happen. On a
  // board whose Back/Confirm come from the capacitive Home key those still work
  // with this off: HalGPIO synthesises them as BUTTON edges below this layer, so
  // turning touch navigation off cannot strand anyone in a menu.
  uint8_t touchUiControls = TOUCH_UI_ON;
  // Touch Lock: no touch anywhere, the reading page included, until it is switched off, but for the light drawer and
  // the swipe down from the top edge that opens it, whose button lifts the lock. Touch Navigation and Touch Page Turn
  // each leave more of the glass live by design (the reader; its bars and gestures), so this is the one way to read by
  // the keys alone with a hand on the glass. The keys keep working, the capacitive Home key among them (HalGPIO feeds
  // it in as button edges, below the touch gate), and so does a key bound to BTN_TOGGLE_TOUCH_LOCK. A finger on the
  // glass does not keep the device awake while it is on. See TouchGate.h.
  uint8_t touchLock = 0;
  // Bluetooth Remote (boards with a BLE radio, HalCapabilities::hasBleRadio): the radio comes up for a saved remote
  // while this is on (src/BleRadio). Off by default: the radio keeps the CPU at full speed while it is up.
  uint8_t bleRemote = 0;
  // Swap Remote Keys: a remote's forward key turns back and its back key forward (src/BleRadio.cpp routeInput).
  uint8_t bleSwapKeys = 0;
  // Activate Immediately on a board with a digitiser (applyDeviceTouchDefaults()); the row is shown only there.
  uint8_t touchListActivation = TOUCH_LIST_SELECT_THEN_ACTIVATE;

  // Bumped whenever the SHIPPED gesture defaults change. A stored value below
  // this makes the loader ignore the file's gesture keys and keep the compiled
  // defaults instead.
  //
  // It exists because BTN_DEFAULT is 0, which makes "the user chose Built-in"
  // and "this key was written before the default existed" the same byte on disk.
  // Without the stamp a changed default reaches only devices that have never
  // saved their settings — i.e. none — and the symptom on hardware is a gesture
  // that silently does nothing, which looks exactly like a firmware bug. Two
  // device sessions were spent on that.
  //
  // A bump DISCARDS gesture customisation, deliberately: while the defaults are
  // still being tuned on hardware that is the useful trade. Once they settle,
  // stop bumping it and the whole mechanism goes inert.
  // 2: BTN_CYCLE_ORIENTATION_BACK was inserted before the board-gated light
  //    block, shifting BTN_LIGHT_* up by one. Stored gesture values naming a
  //    light action would otherwise be read as the action next to it.
  // 3: the vertical swipes changed MEANING, from "which half of the screen did
  //    this start in" to "which edge column, excluding the top/bottom bands".
  //    A stored value was chosen against a gesture that no longer exists, so
  //    the compiled defaults have to win. The same bump also covers the light
  //    toggle moving from gestLongTapTop to gestLongTapTopLeft, and the new
  //    outward page-turn swipes — all of which shipped together, so one stamp
  //    is enough for the lot.
  static constexpr uint8_t GESTURE_DEFAULTS_VERSION = 3;
  uint8_t gestureDefaultsVersion = GESTURE_DEFAULTS_VERSION;

  // Tracks how settings.json stores the button and gesture actions, and board-specific keymap defaults. Up to 5 the
  // file held the enum's number, and every insertion before the board-gated block needed a version:
  // 1: BTN_BACK inserted before the board-gated block. Older settings keep
  //    explicit custom actions, while old built-in Confirm double/long entries
  //    inherit Murphy's Back/Sleep defaults.
  // 2: BTN_READER_BARS inserted after BTN_BACK.
  // 3: BTN_CONFIRM inserted after BTN_READER_BARS. A stored built-in short Power takes the board's
  //    default, Confirm on a board with no Back or Home key (BOOX Picco), in place of nothing.
  // 4: BTN_TOGGLE_DARK_MODE, BTN_AUTO_PAGE_TURN and BTN_SCREENSHOT inserted after BTN_CONFIRM, and
  //    BTN_LIGHT_PANEL at the end of the light block, before the warm pair.
  // 5: BTN_TOGGLE_TOUCH_LOCK inserted after BTN_SCREENSHOT.
  // 6: stored by name (ButtonActionNames.h), so the enum's order no longer reaches the file. An older file's numbers
  //    are read once through ButtonActionNames::fromLegacyNumber() and written back as names.
  static constexpr uint8_t BUTTON_ACTIONS_VERSION = 6;

  // --- Gesture actions (touch boards) ---------------------------------------
  // One BUTTON_ACTION per gesture, exactly like the per-button short/double/long
  // fields above, and with the same meaning for BTN_DEFAULT: leave this input
  // alone and let the reader interpret it as it always has. That is why every
  // one of these defaults to BTN_DEFAULT rather than to the behaviour it would
  // replace — an unconfigured device must behave as though gestures were never
  // added. See src/TouchGestures.h for the zone geometry and the field table.
  //
  // Only consulted inside the reader. Everywhere else the screen's own touch
  // targets (list rows, the home grid, the button-hint strip) own the contact.
  // Horizontal swipes stay Built-in: in Swipe mode they ARE the page turn, and
  // binding them would override that in every mode.
  uint8_t gestSwipeLeft = BTN_DEFAULT;
  uint8_t gestSwipeRight = BTN_DEFAULT;
  // Vertical swipes are anchored to the left/right EDGE COLUMN they start in, which is
  // where KOReader puts the same controls (DSWIPE_ZONE_LEFT_EDGE adjusts the frontlight,
  // RIGHT_EDGE its warmth) and where a thumb already rests. The columns exclude the top
  // and bottom bands, so they never contend with the light panel or the reader menu —
  // TapZones::edgeColumnFor() carries that rule and the reason for it.
  //
  // The left column is brightness and the right warmth, which means neither direction can
  // reach "off": dimming clamps at MIN_BRIGHTNESS, and brightening an unlit panel lights it
  // (see BTN_LIGHT_BRIGHTER in main.cpp). Turning the light OFF therefore stays on
  // gestLongTapTop below, which is where it already was — a long press being deliberate
  // enough not to fire while repositioning a grip.
  //
  // Warmth is dropped to Built-in by dropUnsupportedActions() on a board with a
  // single-channel light, so the right column is simply free there.
  uint8_t gestSwipeUpLeft = BTN_LIGHT_BRIGHTER;
  uint8_t gestSwipeUpRight = BTN_LIGHT_WARMER;
  uint8_t gestSwipeDownLeft = BTN_LIGHT_DIMMER;
  uint8_t gestSwipeDownRight = BTN_LIGHT_COOLER;
  // Outward horizontal swipes: ten pages back in the back zone, ten forward in the
  // forward zone. Safe to bind by default where the tap zones are not, because these
  // route through dispatchButtonAction(BTN_PAGE_*_10) exactly as the physical buttons
  // do -- there is no separate end-of-book flow for a ten-page jump to bypass, which
  // is what keeps every tap zone on Built-in. Magnitude follows KOReader's
  // double_tap_left_side / double_tap_right_side.
  //
  // In Swipe reading mode these WIN over the plain page-turn swipe inside the outer
  // thirds, since GestureEventManager resolves first. That is the trade: the outer
  // thirds lose the one-page swipe and keep the one-page tap.
  uint8_t gestSwipeInLeftZone = BTN_PAGE_BACK_10;
  uint8_t gestSwipeInRightZone = BTN_PAGE_FORWARD_10;
  // Every tap zone stays Built-in, and must. The reader's own tap handling is
  // what implements Touch Reading Controls (Off / Tap / Swipe / Inverted tap)
  // and the end-of-book flow; binding a zone to BTN_PAGE_BACK would look
  // identical on a normal page and quietly bypass both. "Tap left = previous
  // page" is already true through that path.
  uint8_t gestTapLeft = BTN_DEFAULT;
  uint8_t gestTapRight = BTN_DEFAULT;
  uint8_t gestTapCentre = BTN_DEFAULT;
  uint8_t gestTapTop = BTN_DEFAULT;
  uint8_t gestTapBottom = BTN_DEFAULT;
  // A long press on a word of the page, ahead of the zone it lies in (TouchGestures::Gesture::LongTapText). Looking a
  // word up is what a long press on text means in most readers. Dictionary with no dictionary chosen leaves the press
  // to the zone (GestureEventManager::textActionApplies()).
  uint8_t gestLongTapText = BTN_DICTIONARY;
  // Long taps were dead before gestures existed, so these take nothing away.
  // Chapter skip on a long press and lookup-on-hold follow CrossInk.
  uint8_t gestLongTapLeft = BTN_PREV_SECTION;
  uint8_t gestLongTapRight = BTN_NEXT_SECTION;
  uint8_t gestLongTapCentre = BTN_DICTIONARY;
  // The light toggle moved off this row onto the top-left CORNER below. A full-width
  // band across the top of the page is easy to catch when shifting grip, and toggling
  // the light by accident mid-paragraph is a whole-screen event; a corner is a place
  // you have to mean. KOReader puts its frontlight toggle in a corner for the same
  // reason.
  uint8_t gestLongTapTop = BTN_DEFAULT;
  uint8_t gestLongTapBottom = BTN_STAR_PAGE;
  // Corners, long press only, and live on EVERY screen rather than only in the reader --
  // see GestureEventManager's scope note. Only the top-left ships bound: it is the light
  // on/off that the edge-column brightness swipes cannot reach, since dimming clamps at
  // MIN_BRIGHTNESS.
  //
  // One gesture for one meaning everywhere, deliberately. The alternative considered was a
  // separate home-screen gesture, and it was rejected: a reader should not have to know
  // which screen they are on to know how to turn the light off. The light submenu on the
  // top-edge down-swipe remains the discoverable route, and double-press Power the one that
  // needs no touch at all.
  //
  // The other three are offered rather than assigned, following KOReader, which ships
  // every corner HOLD as nil.
  uint8_t gestLongTapTopLeft = BTN_LIGHT_TOGGLE;
  uint8_t gestLongTapTopRight = BTN_DEFAULT;
  uint8_t gestLongTapBottomLeft = BTN_DEFAULT;
  uint8_t gestLongTapBottomRight = BTN_DEFAULT;
  // Pinch resizes text and a two-finger turn turns the page: the two gestures
  // whose meaning users already carry with them from every other device.
  uint8_t gestPinchIn = BTN_FONT_SIZE_SMALLER;
  uint8_t gestPinchOut = BTN_FONT_SIZE_LARGER;
  // Opposite directions, so turning two fingers back the way they came undoes
  // the rotation instead of advancing three more steps. Which visual direction
  // "forward" is depends on the ORIENTATION enum's order, which is not obvious
  // from its names — if it reads inverted on hardware, swap these two lines.
  uint8_t gestRotateCw = BTN_CYCLE_ORIENTATION;
  uint8_t gestRotateCcw = BTN_CYCLE_ORIENTATION_BACK;

  // Enable synthetic TOC fallback for malformed/sparse TOC books (1 = enabled, 0 = disabled)
  uint8_t syntheticTocFallback = 1;
  // Default bionic reading in EPUB pages when no per-book override is set (1 = enabled, 0 = disabled)
  uint8_t bionicReading = 0;
  // Guide dots reading aid in EPUB pages: a small dot centered in each inter-word gap
  // (1 = enabled, 0 = disabled). Idea from CrossInk (https://github.com/uxjulia/CrossInk).
  uint8_t guideDots = 0;
  // Expand semantic EPUB footnote references with a short inline preview.
  uint8_t inlineFootnotePreviews = 0;
  // Automatically push reading progress to the KOReader sync server when leaving the reader
  // (1 = enabled, 0 = disabled). The push only fires when credentials are configured and the
  // reader session advanced at least koSyncMinSessionPages pages, and is skipped when remote
  // progress is already ahead.
  uint8_t koSyncOnBookClose = 0;
  // Pages that must be turned in a reader session before auto-push-on-close will fire. Opening a
  // book to check the cover or skim the TOC should not burn a network round-trip, but how much
  // reading counts as "a session" is a matter of taste — someone reading a page or two over
  // breakfast wants a lower bar than someone who only reads in long sittings.
  uint8_t koSyncMinSessionPages = 3;
  // Move finished book to /COMPLETED when the end-of-book screen action is selected.
  uint8_t moveFinishedBooksToCompleted = 0;
  // Remove finished book from Recent Books when the end-of-book screen action is selected.
  uint8_t removeFinishedBooksFromRecents = 0;
  // Push reading progress to the KOReader sync server when the end-of-book screen action is
  // selected (1 = enabled, 0 = disabled). Only offered when KOReader credentials are configured;
  // composes with whichever action (home / open next / OPDS search) was picked rather than
  // replacing it — see BookFinished::launchFinishedBookFlow.
  uint8_t syncFinishedBookToKOReader = 0;
  // Keyboard layouts the language key cycles through: bit i enables keyboard_layouts::ALL[i]
  // (see activities/util/KeyboardLayoutSet.h). 0 means "not configured" -- the UI language's
  // layout plus English -- so a reader who never opens the screen follows the UI language.
  uint16_t keyboardLayouts = 0;
  // Show clock in the reader status bar
  uint8_t statusBarClock = 0;
  // Which end of the status-item lane the clock is drawn at (see STATUS_BAR_CLOCK_POSITION).
  uint8_t statusBarClockPosition = STATUS_BAR_CLOCK_LEFT;
  // Clock format: 0 = 24h (14:00), 1 = 12h (2:00pm)
  uint8_t clockFormat12h = 0;
  // The day a week starts on, for the calendar and the week's reading on Home (FIRST_DAY_OF_WEEK).
  uint8_t firstDayOfWeek = WEEK_STARTS_MONDAY;
  // Lyra Tiles' Home layout (HOME_LAYOUT).
  uint8_t homeLayout = HOME_LAYOUT_READER;
  // LEGACY timezone selection, a LEGACY_TIMEZONE value. Still READ from the settings file -- it
  // is the only record of what a device chose before clockTimezone existed, and
  // timezones::activeIndex() migrates it -- but no longer written: it left the settings list, so
  // the key drops out of the file on the first resave after the migration. See the block in
  // JsonSettingsIO::loadSettings that reads it.
  uint8_t timeZone = TZ_UTC;
  // Timezone selection: an index into the table in util/Timezones.cpp. 255 means "never chosen
  // on this firmware", which is what sends activeIndex() to the legacy value above. Deliberately
  // NOT 0 -- index 0 is a real zone (Midway), so a zero default would silently move every
  // unmigrated device there.
  uint8_t clockTimezone = 255;
  // Preferred NTP server (host or IP). Empty = use built-in servers only
  // (Cloudflare anycast IP + pool.ntp.org). When set, it is polled first, with
  // the built-ins kept as fallbacks. Passed into HalClock::syncNtp() by callers.
  char ntpServer[64] = "";
  // Use clock and keep the LP timer running during deep sleep (GPIO13 HIGH)
  // so time can be accurately restored on wake. Increases sleep current by ~3-4 mA.
  uint8_t useClock = 0;
  // Weather on or off as a feature. Off removes it from the home screen and from "More" alike;
  // which of the two it sits on is showWeatherOnHome.
  uint8_t useWeather = 1;
  // Which entries sit on the home screen (1) rather than behind its "More" entry (0). An entry
  // with nothing behind it (no bookmarks, weather off) shows in neither place.
  // Settings has no switch: it is where these are turned back on. See HomeMenu.cpp.
  uint8_t showLibraryOnHome = 1;
  // On by default, because a screen nobody can find is a screen nobody reads.
  uint8_t showReadingStatsOnHome = 1;
  uint8_t showBookmarksOnHome = 1;
  uint8_t showFileTransferOnHome = 1;
  uint8_t showWeatherOnHome = 1;
  // Reading statistics: options of ReadingStatsLimits.h's tables, not seconds. Defaults: 30 s and 90 s.
  uint8_t minSessionTime = ReadingStatsLimits::MIN_SESSION_DEFAULT;
  uint8_t idleTimeThreshold = ReadingStatsLimits::IDLE_TIME_THRESHOLD_DEFAULT;
  // Include release candidate builds when checking for OTA updates.
  uint8_t includeBetaUpdates = 0;
  // Accept any TLS certificate on https requests (1 = skip validation).
  //
  // For self-hosted servers with a private CA or a self-signed certificate —
  // an OPDS catalog or a local KOReader sync server — where the alternative is
  // that the device simply cannot reach them. It disables authentication of the
  // peer for every https call the firmware makes, so credentials sent to such a
  // server are only as safe as the network path. OTA is deliberately exempt:
  // firmware is executed, so it stays verified whatever this is set to.
  uint8_t skipHttpsValidation = 0;

  // Configurable actions for short / double / long press on each logical button.
  //
  // BTN_DEFAULT means "do the activity's natural behaviour for this button" — it
  // is context-sensitive on purpose (e.g. Confirm-short opens the reader menu but
  // selects an entry in a list), which is why it can't be replaced by baking a
  // fixed action into the defaults. BTN_IGNORE is the opposite: explicitly do
  // nothing and suppress the built-in behaviour for that press.
  //
  // settings.json stores these by name (ButtonActionNames.h), so a new value can go anywhere, given a name there and
  // a line in ButtonActionOptions.h (its label and what the board needs for it).
  enum BUTTON_ACTION {
    BTN_DEFAULT = 0,
    BTN_PAGE_FORWARD,
    BTN_PAGE_BACK,
    BTN_PAGE_FORWARD_10,
    BTN_PAGE_BACK_10,
    BTN_GO_HOME,
    BTN_SLEEP,
    BTN_FORCE_REFRESH,
    BTN_FORCE_FAST_REFRESH,
    BTN_OPEN_TOC,
    BTN_OPEN_BOOKMARKS,
    BTN_STAR_PAGE,
    BTN_FOOTNOTES,
    BTN_NEXT_SECTION,
    BTN_PREV_SECTION,
    BTN_EXIT_READER,
    BTN_READER_MENU,
    BTN_TOGGLE_BIONIC_READING,
    BTN_KOREADER_SYNC,
    BTN_CYCLE_FONT_SIZE,
    BTN_CYCLE_ORIENTATION,
    BTN_QUICK_OVERRIDES,
    BTN_IGNORE,
    BTN_DICTIONARY,
    // Directional font sizing. BTN_CYCLE_FONT_SIZE wraps in one direction, which
    // is fine for a button but useless for a pinch: pinching in must make the
    // text smaller and pinching out bigger, or the gesture means nothing.
    BTN_FONT_SIZE_SMALLER,
    BTN_FONT_SIZE_LARGER,
    // Flip touchUiControls. Worth a shortcut rather than a settings-screen trip
    // only: the reason to silence touch is usually momentary (reading in bed,
    // a book in a bag), and the reader is the one place it stays live, so a
    // gesture bound to this can always turn it back on.
    BTN_TOGGLE_TOUCH_UI,
    // The reverse of BTN_CYCLE_ORIENTATION. Same reasoning as the directional
    // font sizes: a single cycling action is fine on a button, but the two
    // rotation gestures are a PAIR — turning two fingers one way and then back
    // must undo, not advance three more steps.
    BTN_CYCLE_ORIENTATION_BACK,
    // Send a normal Back press to the current activity. This is distinct from
    // Go Home and is useful as a selectable action on boards without a Back key.
    BTN_BACK,
    // Open the reader bars, as a short Confirm in a book does: for a second way in (a double
    // press, a gesture) or a board whose Confirm sits awkwardly. A reader without bars (XTC, TXT)
    // opens what its Confirm opens.
    BTN_READER_BARS,
    // Send a normal Confirm press to the current activity, as BTN_BACK sends Back. On a board with no
    // Back or Home key (BOOX Picco) a short press of Power carries it by default.
    BTN_CONFIRM,
    // Dark Mode on or off, as the light drawer's switch and the Picco's slide switch do (DarkModeNow::flip): under
    // Scheduled, until the night hours next begin or end. Global, and on every board: an unlit X3 or X4 has no drawer,
    // so without this the setting is a Settings trip away.
    BTN_TOGGLE_DARK_MODE,
    // Start the automatic page turn at the remembered interval (autoTurnSeconds), or stop it. EPUB reader only.
    BTN_AUTO_PAGE_TURN,
    // A screenshot to the card, as POWER+DOWN takes one: for a board with no Down key (BOOX Picco), and for a screen
    // other than the reader, whose menu is the other way to one.
    BTN_SCREENSHOT,
    // Touch Lock on or off (touchLock). Global. Bind it to a key: a gesture can switch the lock on, but no gesture
    // bound to an action reaches the device while it is on.
    BTN_TOGGLE_TOUCH_LOCK,
    // An action only some boards can perform is listed in ButtonActionOptions.h with what it needs; the settings
    // rows offer it only there and store the action itself, so it can go anywhere in this enum. Stored by name
    // (ButtonActionNames.h), so a new one needs a name there too.
    //
    // Frontlight/backlight control. Global rather than reader-scoped: the light
    // is as wanted on the home screen as it is mid-page.
    BTN_LIGHT_TOGGLE,
    BTN_LIGHT_BRIGHTER,
    BTN_LIGHT_DIMMER,
    // Open the light drawer that a swipe down from the top edge opens (ActivityManager::requestLightPanel).
    BTN_LIGHT_PANEL,
    // Colour temperature, on a warm/cool board only (X4 Pro). Brightness is the
    // TOTAL light and warmth splits it between the two strings, so these shift
    // the mix without changing how bright the page looks.
    BTN_LIGHT_WARMER,
    BTN_LIGHT_COOLER,
    // Bluetooth Remote on or off (bleRemote), on a board with a BLE radio. Global. Switching on with no remote saved
    // opens the Bluetooth Remote screen on its search (ActivityManager::openBleRemote).
    BTN_TOGGLE_BLE_REMOTE,
    // Set the clock over Wi-Fi, as Settings' Sync Time does, then back to the open book or Home
    // (ActivityManager::goToSyncTime). Global. For the X4, whose clock stops in sleep with Use Clock off: one press
    // sets it, where otherwise only a trip to Clock Settings or a screen that joins Wi-Fi does (#1142).
    BTN_SYNC_TIME,
    // Pick the next reading profile for the open book: None, then the profiles, and round. EPUB reader only.
    BTN_NEXT_PROFILE,
    // Sleep with the battery cut off where the board can do that (HalCapabilities::powerOffCutsBattery()), the deepest
    // sleep it has elsewhere. Global.
    BTN_POWER_OFF,
    BUTTON_ACTION_COUNT
  };

  // Short-press actions (default: built-in)
  uint8_t btnShortBack = BTN_DEFAULT;
  uint8_t btnShortConfirm = BTN_DEFAULT;
  uint8_t btnShortLeft = BTN_DEFAULT;
  uint8_t btnShortRight = BTN_DEFAULT;
  uint8_t btnShortPageBack = BTN_DEFAULT;
  uint8_t btnShortPageForward = BTN_DEFAULT;
  uint8_t btnShortPower = BTN_DEFAULT;

  // Double-press actions (default: BTN_DEFAULT = disabled, no disambiguation wait)
  uint8_t btnDoubleBack = BTN_DEFAULT;
  uint8_t btnDoubleConfirm = BTN_DEFAULT;
  uint8_t btnDoubleLeft = BTN_PAGE_BACK_10;
  uint8_t btnDoubleRight = BTN_PAGE_FORWARD_10;
  uint8_t btnDoublePageBack = BTN_DEFAULT;
  uint8_t btnDoublePageForward = BTN_DEFAULT;
  // The reading light, on the one control no overlay can ever cover and every board has.
  // It works from every screen and needs no digitiser at all, which makes it the fallback
  // for the top-left corner hold on a board where touch is off or awkward.
  //
  // Safe as a DOUBLE press specifically: a single press still sleeps, so nothing about the
  // power button's primary job changes. dropUnsupportedActions() clears this back to
  // Built-in on a board with no light, so X3/X4 are unaffected.
  uint8_t btnDoublePower = BTN_LIGHT_TOGGLE;

  // Long-press actions (default: built-in)
  uint8_t btnLongBack = BTN_DEFAULT;
  uint8_t btnLongConfirm = BTN_DEFAULT;
  uint8_t btnLongLeft = BTN_PREV_SECTION;
  uint8_t btnLongRight = BTN_NEXT_SECTION;
  uint8_t btnLongPageBack = BTN_DEFAULT;
  uint8_t btnLongPageForward = BTN_DEFAULT;
  uint8_t btnLongPower = BTN_DEFAULT;

  ~CrossPointSettings() = default;

  // Get singleton instance
  static CrossPointSettings& getInstance() { return instance; }

  // How long the power button must be held to put the device to sleep, measured from the
  // press edge in loop(). Device-measured at 401-410 ms of real hold on X3 and X4.
  static constexpr uint16_t getPowerButtonDuration() { return 400; }

  // The press that wakes the device from the sleep-events boot (PowerWatch, main.cpp), timed from
  // its first reading. Once the boot gate's deep-sleep threshold too, set below the sleep hold
  // because the ROM and bootloader before the app went uncounted; see wakeHoldFor() for why that
  // no longer holds there.
  static constexpr uint16_t getPowerWakeHoldDuration() { return 300; }

  // What the wake gate holds a press to: the sleep gesture's own duration, wherever the wake came
  // from. After a power-on reset the prelude is known (`preAppMs`, BootDiag::setPreAppMs) and the
  // press is timed from the moment it powered the device. A power-on is every wake of the X3, and
  // of the X4 with its latch cut, and there the prelude is the bootloader checking the whole app
  // image -- about a second, which used to come on top of the threshold instead of counting toward it.
  //
  // A deep-sleep wake (the S3 boards, the X4 with its latch kept) is timed in app time from
  // millis() 0 (HalGPIO::startWakeGate), the prelude uncounted on top. With our bootloader
  // it is short, because a wake from deep sleep skips the image check; Onyx's, which a Picco keeps
  // after Update only, checks the image on a wake too. It was asked for 300 ms of app time, and an
  // X4 Pro woke on a double tap, one press of which the gate saw down from its first sample past
  // 300 ms: about 0.4 s in the hand, as long as the hold that puts it to sleep (#1123). The full
  // sleep hold in app time keeps a firm tap apart from a wake: about 0.5 s in the hand.
  struct WakeHold {
    uint16_t requiredMs;
    uint16_t heldBeforeAppMs;  // what the press had lasted when the app started
  };
  static constexpr WakeHold wakeHoldFor(const uint16_t preAppMs) {
    return WakeHold{getPowerButtonDuration(), preAppMs};
  }
  int getReaderFontId() const;
  // Pure built-in lookup (family + ladder rung -> font ID), independent of SD-card font selection.
  // Takes a FONT_SIZE rather than a uint8_t so a stored point size cannot be passed by mistake;
  // those go through getBuiltinReaderFontIdForPoints().
  static int getBuiltinReaderFontId(uint8_t family, FONT_SIZE size);
  // The built-in face that draws a stored point size: the nearest rung (builtinRungForPoints()).
  // Used by the per-book fontFamilyOverride path, so an override forces back to a known built-in
  // even when an SD font is the global default.
  static int getBuiltinReaderFontIdForPoints(const uint8_t family, const uint8_t pt) {
    return getBuiltinReaderFontId(family, builtinRungForPoints(pt));
  }
  // The Publisher Fonts (PUBLISHER_FONTS) a book is drawn with: its override
  // (BookReaderOverrides::publisherFontsOverride), or `setting` (publisherFonts) when it has none.
  static constexpr uint8_t publisherFontsFor(const int8_t bookOverride, const uint8_t setting) {
    return bookOverride >= 0 && bookOverride < PUBLISHER_FONTS_COUNT ? static_cast<uint8_t>(bookOverride) : setting;
  }

  bool saveToFile() const;
  bool loadFromFile();
  void loadStartupFromNvs();
  void saveStartupToNvs() const;

  static void validateFrontButtonMapping(CrossPointSettings& settings);

  // Reset every button and gesture mapping that names an action this board
  // cannot perform back to BTN_DEFAULT.
  //
  // A default can name one: double Power and the top-left corner hold switch the light. A stored value cannot, since
  // the load keeps only what the board offers (JsonSettingsIO). What a board offers is ButtonActionOptions::offered();
  // the capabilities are passed in so this stays testable on the host.
  static void dropUnsupportedActions(CrossPointSettings& settings, const ButtonActionOptions::Caps& caps);

  // True for an action only the reader can carry out. Such an action must NOT be
  // consumed on another screen: doing so would swallow the input and shadow that
  // screen's own handling of it. Buttons let the event fall through to the
  // activity; gestures decline to claim the contact at all.
  //
  // Everything not named here is global — go home, sleep, the refreshes,
  // bookmarks, the reading light, the touch-navigation switch — and works
  // wherever it is triggered.
  static bool isReaderScopedAction(uint8_t action);

  // The same action with its direction reversed, for a right-to-left book's Left and Right: page back and forward,
  // ten pages back and forward, previous and next section swap; every other action, and BTN_DEFAULT, is returned
  // unchanged.
  static constexpr uint8_t mirroredDirection(const uint8_t action) {
    switch (action) {
      case BTN_PAGE_FORWARD:
        return BTN_PAGE_BACK;
      case BTN_PAGE_BACK:
        return BTN_PAGE_FORWARD;
      case BTN_PAGE_FORWARD_10:
        return BTN_PAGE_BACK_10;
      case BTN_PAGE_BACK_10:
        return BTN_PAGE_FORWARD_10;
      case BTN_NEXT_SECTION:
        return BTN_PREV_SECTION;
      case BTN_PREV_SECTION:
        return BTN_NEXT_SECTION;
      default:
        return action;
    }
  }

  // Enforce settings whose values depend on others (e.g. sleepScreen=QUICK_RESUME implies
  // quickResumeSleepScreen=ON, Touch Lock needs a way off by the keys). Call after any setting
  // mutation that could invalidate the pair.
  static void normalizeDependentSettings(CrossPointSettings& settings);

  // Whether Touch Lock, once on, could be switched off again without touch: a key that gives Confirm
  // whatever these settings say (a Confirm key, or a Home key in its place), a key the board has bound
  // to Confirm or to Toggle Touch Lock, or the slide switch set to Touch (TouchGate::lockCanBeLifted()).
  // Only a board whose Power stands in for Confirm by default can answer no: the BOOX Picco, with
  // its short Power bound to something else.
  bool touchLockCanBeLifted() const;

  TextScale getReaderLineCompression() const;
  unsigned long getSleepTimeoutMs() const;
  int getRefreshFrequency() const;
};

// Outside the class because a constexpr member cannot be called in a static_assert within its
// own definition -- the class is still incomplete there.
static_assert(CrossPointSettings::FONT_SIZE_RUNG_COUNT == static_cast<int>(CrossPointSettings::FONT_SIZE_COUNT) &&
                  CrossPointSettings::ladderCoversEveryFontSize(),
              "every FONT_SIZE must appear exactly once in FONT_SIZE_RUNGS; a FONT_SIZE without a rung has no "
              "point size, and builtinRungForPoints() could never choose it");
static_assert(CrossPointSettings::fontSizePoints(CrossPointSettings::builtinRungForPoints(
                  CrossPointSettings::BUILTIN_FACE_MAX_POINTS)) == CrossPointSettings::BUILTIN_FACE_MAX_POINTS,
              "the scaling master must be a rung of its own; the sizes above it are drawn from its faces");

// Helper macro to access settings
#define SETTINGS CrossPointSettings::getInstance()
