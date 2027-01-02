#pragma once

#include <cstddef>
#include <cstdint>

// The rows of a table of contents whose branches fold: one branch is open, with the branches it lies in, and of all
// others the heading alone shows. Opening another closes the one before, so the list stays short, and what is open is a
// handful of entries however many the book has.
//
// An entry's branch is the run of deeper entries behind it. Its level is the only thing read, from the card, through a
// window of fixed size: a contents of kWindowEntries is read once, a longer one in parts. There a walk along all of it
// is the cost that counts (on the X3 about 0.1 s for 5,000 entries), so that opening or folding a branch makes one, and
// the rows around it are kept with what they show. Nothing here grows with the book. Not thread-safe: the chapter list
// asks under the RenderLock.
//
// The idea of a contents that opens at the branch being read: kiokonaki/lector #686 (Diogo D. Moreira), whose TocTree
// holds a byte for each entry and lets any number of branches stand open.
class TocOutline {
 public:
  // Writes the levels of the entries [first, first + count), one byte each. False when the card did not give them.
  using ReadLevels = bool (*)(const void* ctx, int first, int count, uint8_t* levels);

  // What a row shows of its branch: nothing below it, or a branch that is folded or open.
  enum class Mark : uint8_t { None, Folded, Open };

  // Levels from here on count as one.
  static constexpr int kMaxDepth = 16;
  static constexpr int kWindowEntries = 2048;
  // Twice what a screen of the smallest rows holds on any board: a page to either side of a row.
  static constexpr int kRowWindow = 48;

  // `count` entries with the branch open that holds `current` (-1: none). A list of no more than `fits` rows is shown
  // whole, and so is one whose levels cannot be read.
  void load(int count, int current, int fits, ReadLevels read, const void* ctx);

  // Whether there is a branch to fold or open. Without one every entry is its own row.
  bool folds() const { return folds_; }
  int rowCount() const { return rows_; }
  // The entry in `row`, -1 outside the list.
  int entryAt(int row);
  // The row of `entry`, or of the folded heading it lies under.
  int rowOf(int entry);
  Mark markOf(int entry);  // of an entry that has a row

  // `entry` is one that has a row. open(): its branch alone, with those it lies in. False when it has none, or is open.
  bool open(int entry);
  // The heading fold() closes at `entry`: the entry itself where its branch is open, else the one it lies under. -1 for
  // an entry at the top with nothing open.
  int headingToFold(int entry);
  // Folds it, and gives the heading back.
  int fold(int entry);

 private:
  struct Row {
    int entry;
    uint8_t level;
    bool branch;  // deeper entries follow it
  };

  int levelOf(int entry);
  // False when the card did not give the levels; the entries of the window then count as being at the top.
  bool readWindow(int first);
  Row describe(int entry);
  // Steps `row` on to the next one. False behind the last. It reads forwards only, so that a walk reads no window
  // twice.
  bool step(Row& row);
  // What is known of `entry` if it has one of the rows kept, else nullptr.
  const Row* known(int entry) const;
  bool isOpen(int entry) const;
  // Opens the branches `entry` lies in, and its own if `itself`.
  void openTo(int entry, bool itself);
  // Counts the rows, and keeps those around the one of `entry`.
  void layOut(int entry);
  // Takes up the row behind those kept. With no room left, those further than half a window before `around` go; false
  // when there are none.
  bool keep(const Row& row, int around);

  ReadLevels read_ = nullptr;
  const void* ctx_ = nullptr;
  int count_ = 0;
  int rows_ = 0;
  bool folds_ = false;
  uint8_t topLevel_ = 0;  // the least level there is: no entry at it lies under another

  // The open headings, outermost first, each at a deeper level than the one before.
  int path_[kMaxDepth] = {};
  uint8_t pathLevel_[kMaxDepth] = {};
  int pathLength_ = 0;

  // The levels of [windowFirst_, windowFirst_ + windowCount_), two to a byte.
  int windowFirst_ = 0;
  int windowCount_ = 0;
  uint8_t levels_[kWindowEntries / 2] = {};

  // The rows [rowsFirst_, rowsFirst_ + rowsKnown_): a render asks for a screen of them, twice.
  int rowsFirst_ = 0;
  int rowsKnown_ = 0;
  Row shown_[kRowWindow] = {};
};
