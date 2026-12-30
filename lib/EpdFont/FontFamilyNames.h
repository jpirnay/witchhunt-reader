#pragma once

#include <HalStorage.h>

#include <cstddef>
#include <cstdint>

// The names of the card's font families in alphabetical order, each with its kind and the fonts root it is in
// (SdCardFontRegistry fills it and asks it, under its mutex).
//
// One page of them is held, 512 B: the whole list up to about 40 families. A longer one is a file of such pages on the
// card, and a name on another page than the one held is read from there, so that any number of families takes the same
// memory. The file belongs to the names this instance read: one left by a restart is written over by the next.
//
// The list is sorted on the card as well. The families come in the order of their folders; each page filled with them
// goes to the file as a run, sorted in itself. Then each page of the list is made by one pass over the runs, which
// keeps the first names after the page before: 6 passes over 6 pages for 200 families.
class FontFamilyNames {
 public:
  static constexpr size_t kMaxNameBytes = 127;

  struct Family {
    const char* name = "";      // until the next call
    uint16_t index = 0;         // among all of them
    uint16_t outlineIndex = 0;  // among the TrueType and OpenType ones, or how many of these come before it
    uint8_t root = 0;
    bool outline = false;  // a TrueType or OpenType family
  };

  // `path` is kept, not copied: a constant.
  explicit FontFamilyNames(const char* path) : path_(path) {}
  FontFamilyNames(const FontFamilyNames&) = delete;
  FontFamilyNames& operator=(const FontFamilyNames&) = delete;

  // Starts the list anew: add() for each family, finish(). `withFile` false: for a card that takes no file. The list
  // then ends with the held page, the first names of all that were added, and leavesOut() says so.
  void begin(bool withFile);
  // A name that is there already stays as it was added first. False when the card did not take a page: the list is
  // begun again without the file.
  bool add(const char* name, uint8_t root, bool outline);
  // False as add().
  bool finish();
  // Whether `name` is among the names held just now, which need not be all that were added.
  bool holds(const char* name) const { return held_.placeOf(name).found; }

  uint16_t count() const { return count_; }
  uint16_t outlineCount() const { return outlineCount_; }
  bool leavesOut() const { return leavesOut_; }
  // The card did not give a page of the list since begin(): some lookup below found nothing for that reason.
  bool unread() const { return unread_; }

  // The family at `index`, the TrueType or OpenType one at `outlineIndex` among those, and the one called `name`.
  // False when there is none, or its page could not be read.
  bool byIndex(uint16_t index, Family& family);
  bool outlineByIndex(uint16_t outlineIndex, Family& family);
  bool find(const char* name, Family& family);

 private:
  // A page, in memory and in the file. `text` has its names one after another, each behind a byte of flags and with
  // its NUL.
  struct Page {
    uint16_t first;         // the index of its first name
    uint16_t firstOutline;  // how many TrueType and OpenType families the pages before it have
    uint16_t used;          // bytes of `text`
    uint8_t count;
    uint8_t outlines;
    char text[504];

    const char* nameAt(size_t at) const { return text + at + 1; }
    size_t after(size_t at) const;
    size_t lastAt() const;
    struct Place {
      size_t at;
      bool found;
    };
    Place placeOf(const char* name) const;
    bool hasRoomFor(const char* name) const;
    void clear(uint16_t firstIndex, uint16_t firstOutlineIndex);
    // Puts the name in its place. Where it does not fit, the last names make way for it, or it is not taken itself:
    // the page has the first of all the names it was offered. `full` is set then, and kept by the caller: a name past
    // the last one is no longer taken. False when the name was not.
    bool keepFirst(const char* name, uint8_t flags, bool& full);
    bool sound() const;
  };
  static_assert(sizeof(Page) == 512, "one sector of the card");

  static constexpr uint8_t kOutline = 1;
  static constexpr uint8_t kRootShift = 1;
  static constexpr uint16_t kNone = UINT16_MAX;

  bool writePage(uint16_t place);
  bool mergeRun(uint16_t run, const char* past, bool& full);
  bool makePages();
  void closeFile(bool keep);
  bool load(uint16_t page);
  template <typename Side>
  bool seek(const Side& side);
  void give(size_t at, Family& family) const;

  const char* path_;
  Page held_ = {};
  HalFile out_;                // open from the first run to finish()
  uint16_t heldPage_ = kNone;  // which page `held_` is
  uint16_t runs_ = 0;          // at the start of the file; the list's pages follow them
  uint16_t pages_ = 0;         // of the list
  uint16_t count_ = 0;
  uint16_t outlineCount_ = 0;
  bool withFile_ = true;
  bool onCard_ = false;  // this instance has made the file
  bool leavesOut_ = false;
  bool unread_ = false;
};
