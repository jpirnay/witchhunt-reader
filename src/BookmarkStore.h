#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>

#include "Bookmark.h"
#include "BookmarkFile.h"
#include "util/FunctionRef.h"

// The bookmarks (starred pages) of one book, in the book's cache folder.
//
// The file is the only place that has all of them; what is held here does not grow with them. That is the star the
// reader set or took off last, until it is saved, and the numbers of the starred pages around the page last asked for.
// Everything else goes through the file from its first bookmark to its last, and a change writes a new file, which
// takes the old one's place when it is whole. All of them were held here once: 600 took the X3 down to 152 bytes free.
//
// Each bookmark has a StarAnchor: what finds an EPUB page's text again after a relayout (StarAnchoring.h). A bookmark
// is named by its place among them, which one deleted before it moves.
//
// Reads the card wherever it has to, so one that two tasks use is used under the render lock only.
class BookmarkStore {
 public:
  using Bookmark = ::Bookmark;
  struct Star {
    size_t index = 0;
    Bookmark bookmark{};
    StarAnchor anchor;
  };

  // The bookmarks of that cache folder (e.g. .crosspoint/epub_<hash>/). What a damaged file holds before the damage
  // stands, and is due to be saved, for the next load() to find a whole file; the damaged one is kept beside it
  // (bookmark_file::keepDamaged()). With a card that does not give the file, or a file of a newer firmware, there are
  // none, and nothing is saved: the file may be fine, and is not to be written over from a part of it.
  void load(const std::string& cachePath);

  [[nodiscard]] size_t count() const;
  [[nodiscard]] bool isEmpty() const { return count() == 0; }
  // False when load() could not read a file that is there: that there are none says nothing about the book.
  [[nodiscard]] bool wasRead() const { return readable; }

  // True once after a load(), of any store, found a damaged file: to be told, for bookmarks are missing. Not for the
  // caller of load() to ask, which need not have a screen (TxtStateMigration).
  static bool takeDamage() { return damageUntold.load() && damageUntold.exchange(false); }

  // ---- The page on screen

  // Whether the page has a star. Reads the card for a page far from the ones asked for before.
  [[nodiscard]] bool has(uint16_t spineIndex, uint16_t pageNumber) const;

  // Sets a star on the page, or takes off every one it has: stars made under other layouts can come to rest on one
  // page. A new one keeps `anchor`, what finds its text after a relayout (StarAnchoring::forPage); of a TXT page the
  // number is all there is. Returns whether the page has one now. That is as before when the change was refused: this
  // one is held until save(), and the one before it had to go to the card first and could not (takeSaveFailure()).
  bool toggle(uint16_t spineIndex, uint16_t pageNumber, StarAnchor anchor = {});

  // Puts that change on the card. False when it is still not there.
  bool save();
  // There is a change that is not on the card, or a damaged file there.
  [[nodiscard]] bool isDirty() const { return hasChange() || isDamaged; }
  // save() would put something on the card: what an idle reader asks, pass after pass. So not a change the card has
  // refused already: it is due again with the next one, and save() itself still tries it.
  [[nodiscard]] bool isSaveDue() const { return isDirty() && !refused; }
  // True once after the card did not take a star, or one taken off: to be told.
  [[nodiscard]] bool takeSaveFailure() {
    const bool untold = failureUntold;
    failureUntold = false;
    return untold;
  }

  // ---- All of them

  // Each one in its order, false to stop there. False when the card did not give all that were asked for. What it gives
  // is good for the call only.
  using OnStar = FunctionRef<bool(size_t index, const Bookmark&, const StarAnchor&)>;
  bool forEach(OnStar onStar) const;
  // The first with that number, if any: also one that only stands in for a page (Bookmark::hasPage), which a jump
  // names it by.
  [[nodiscard]] std::optional<Star> find(uint16_t spineIndex, uint16_t pageNumber) const;

  enum class Edit : uint8_t { None, Changed, Dropped };
  using OnEdit = FunctionRef<Edit(size_t index, Bookmark&, StarAnchor&)>;
  enum class Written : uint8_t {
    Yes,
    NothingToWrite,  // no edit
    No,              // the card did not give or take it: the bookmarks are as they were
  };
  // One walk through all of them in which any number is changed or dropped, in a new file for the old one.
  Written change(OnEdit edit);
  // An empty name goes back to what the lists show for a bookmark without one. False: as Written::No.
  bool rename(size_t index, const std::string& name);
  bool removeAt(size_t index);

  // Called right before the file changes. For the open book: the list of all books' bookmarks hears of it.
  void beforeWriting(std::function<void()> callback) { onWriting = std::move(callback); }

  // ---- Names

  // From this one on, those without an XPath may be owed one: the ones made or found this session (StarAnchoring), and
  // after load() those TxtStateMigration moved. Each is tried once: a chapter with no text (a cover) has nothing to
  // name, and its star goes by the offset alone; asking again at every open would parse it every time.
  [[nodiscard]] size_t namesOwedFrom() const { return owedFrom; }
  void oweNamesFrom(const size_t index) { owedFrom = std::min(owedFrom, index); }
  void namesTriedTo(const size_t index) { owedFrom = std::max(owedFrom, index); }

  // ---- Rows of a list

  // Reads one bookmark after another for a screen. It keeps its place, so rows one after the other cost no walk. One
  // for each task that asks, and a new one after a change.
  class Rows {
   public:
    explicit Rows(const BookmarkStore& store) : store(store) {}
    // Null for a number outside the list, or when the card does not give it. Good until the next call.
    const Bookmark* at(size_t index);

   private:
    const BookmarkStore& store;
    std::optional<bookmark_file::StarReader> file;
    size_t next = 0;  // the one the file goes on with
    std::optional<size_t> read;
    Bookmark bookmark{};
    StarAnchor anchor;
  };

  static constexpr size_t MAX_NAME_LENGTH = bookmark_file::kMaxNameBytes;

 private:
  // A page as one number, in the order of the book.
  static constexpr uint32_t keyOf(const uint16_t spineIndex, const uint16_t pageNumber) {
    return (uint32_t{spineIndex} << 16) | pageNumber;
  }

  // The starred pages from one page of the book to another, as many as fit around a page of interest. Most books have
  // fewer than that, and then these are all.
  class Window {
   public:
    // For a walk that gives every star: around this page, or the one before.
    void start(uint32_t around);
    void startAgain() { start(around); }
    void add(uint32_t key);
    void remove(uint32_t key);
    // Nothing is known, until start().
    void forget();
    [[nodiscard]] bool covers(const uint32_t key) const { return isKnown && key >= low && key <= high; }
    [[nodiscard]] bool has(uint32_t key) const;

   private:
    std::array<uint32_t, 128> keys;
    size_t count = 0;
    bool isKnown = false;
    uint32_t around = 0;
    uint32_t low = 0;
    uint32_t high = 0;
  };

  // Where every n-th bookmark starts in the file, n growing with their number: a row far down the list is found from
  // the one before it.
  struct Marks {
    std::array<uint32_t, 32> at;
    size_t count = 0;
    size_t every = 1;
    void clear() { *this = {}; }
    void add(size_t star, uint32_t position);
  };

  std::string path;
  bool readable = true;
  bool isDamaged = false;  // the file at `path` holds more than could be read of it
  size_t inFile = 0;
  uint32_t picturesAt = 0;  // bookmark_file::StarReader::end()
  Marks marks;
  mutable Window window;
  size_t owedFrom = 0;
  std::function<void()> onWriting;

  // The change that is not saved yet, one of the two.
  std::optional<Star> added;
  struct Removed {
    uint32_t key = 0;
    size_t stars = 0;  // on that page
  };
  std::optional<Removed> removed;
  bool refused = false;  // the last save failed, and nothing has changed since
  bool failureUntold = false;
  static inline std::atomic<bool> damageUntold{false};

  void clear();
  [[nodiscard]] bool hasChange() const { return added.has_value() || removed.has_value(); }
  // A star is on the page of its number, but for one whose number only stands in for a page: the page that has the
  // number is not its own, and unstarring it there lost the star.
  static std::optional<uint32_t> pageOf(const Bookmark& bookmark, const StarAnchor& anchor) {
    if (anchor.layout == StarAnchor::kNotLaidOut) return std::nullopt;
    return keyOf(bookmark.spineIndex, bookmark.pageNumber);
  }
  [[nodiscard]] bool isRemoved(const Bookmark& bookmark, const StarAnchor& anchor) const {
    return removed && pageOf(bookmark, anchor) == removed->key;
  }
  // The file's bookmarks with the change that is not saved yet. `withPictures` as StarReader::open().
  enum class Walk : uint8_t { All, Stopped, Failed };
  Walk walk(bool withPictures, FunctionRef<bool(size_t index, Bookmark&, StarAnchor&)> visit) const;
  void discardChange();
};
