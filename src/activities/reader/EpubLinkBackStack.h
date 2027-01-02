#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "EpubProgressRecord.h"

// The EPUB reader's Back stack: where each followed link (footnote or not) was tapped, newest last, so Back returns
// there instead of closing the book, and where the reader was before a jump (from the contents, a bookmark, Go to % or
// a printed page). Kept beside progress.bin as linkstack.bin, little-endian:
//   version(1) depth(1) then depth x [spine(2) page(2) pageCount(2) paragraph(2) offset(4) picture(2) pictures(2)
//                                     pagesLeft(1)]
// Version 2 (2.60) ends an entry at the pictures, version 1 (up to 2.60.0-rc.2) at the paragraph; both are read.
//
// A link is a detour: its entry stays until the reader comes back. A jump may just as well be where the reader wants to
// go on, and Back then has to leave the book as it always did. So a jump's entry lapses once the reader has read on a
// few pages at the new place (readOn()), and jumps made before that, looking for the place, share the first one's entry
// (jumpOpen()): Back goes to where the reader was reading, not to the last wrong guess.
//
// It is persisted so a stack survives sleep and a reopen: the reader reopens on the page it was
// showing, which for a followed link is the destination, and without the stack Back on it closed
// the book. An entry keeps the whole position the reader recorded, as progress.bin does -- where the
// page starts in the text and which picture before it, paragraph anchor and page count as well as
// the page -- and is restored by the same path as one that never left memory
// (EpubReaderActivity::restoreSavedPosition, EpubNavigationTarget::makeSavedPage): by the text, else
// on its page while the chapter keeps its page count, else through the paragraph, else the page
// rescaled by the page count. So a stack saved under one layout still finds its place after a font
// or settings change, or under a firmware whose section layout version moved.
//
// Ported from crosspoint-reader PR #3764 ("fix: reopen on the viewed page after following a link",
// suhsoohong / @suhsoohong): theirs is the idea of persisting the stack and the rule that a full
// stack drops its oldest entry. Their file holds spine and page only; this one also carries the
// paragraph anchor and page count, and is not consumed on open (see linkStackOnDisk_).
struct EpubLinkBackStack {
  struct Entry {
    int spineIndex = 0;
    int pageNumber = 0;
    int pageCount = 0;  // 0: unknown (recorded mid-build)
    uint16_t paragraphIndex = 0;
    bool hasParagraph = false;
    std::optional<uint32_t> visibleOffset;  // where the page starts in the chapter's text, under any layout
    EpubProgressRecord::PicturePage picture{EpubProgressRecord::PicturePage::kUnknown, 0};  // with a visibleOffset
    // Pushed in this reader session, by a link or a search the reader has not come back from. Not stored: an entry
    // read from linkstack.bin is for Back alone. While there is one the reader is on a detour (onDetour()).
    bool openDetour = false;
    // A jump's: how many pages the reader has still to read until this entry lapses. 0: it does not.
    uint8_t pagesLeft = 0;
  };

  // How many pages read after a jump make its new place the reader's own.
  static constexpr uint8_t kPagesReadOn = 5;
  // How long a page has to stay on screen to count as read. One left sooner was flipped past, looking for something.
  static constexpr uint32_t kReadPageMs = 5000;

  static constexpr int kMaxDepth = 3;
  static constexpr uint8_t kVersion = 3;
  static constexpr uint8_t kVersionWithoutJumps = 2;
  static constexpr uint8_t kVersionWithoutText = 1;
  static constexpr size_t kEntrySize = 17;
  static constexpr size_t kEntrySizeWithoutJumps = 16;
  static constexpr size_t kEntrySizeWithoutText = 8;
  static constexpr uint32_t kNoOffset = UINT32_MAX;
  static constexpr size_t kMaxSize = 2 + kMaxDepth * kEntrySize;

  // Whether a link followed (or a search begun) in this session has not been returned from: what "the reader is on a
  // detour right now" means to anything that is not Back. The KOSync push on sleep is skipped meanwhile. A stack loaded
  // from linkstack.bin does not count, or every sleep until the reader pressed Back would skip it.
  static bool onDetour(const Entry (&stack)[kMaxDepth], const int depth) {
    for (int i = 0; i < depth; i++) {
      if (stack[i].openDetour) return true;
    }
    return false;
  }

  // A full stack drops its OLDEST entry, so Back from the newest jump always returns to where that
  // jump was made. Refusing the push instead -- what the reader used to do -- sent Back from a
  // fourth jump to the origin of the third, skipping the page the reader had just left.
  static void push(Entry (&stack)[kMaxDepth], int& depth, const Entry& origin) {
    if (depth >= kMaxDepth) {
      for (int i = 1; i < kMaxDepth; i++) stack[i - 1] = stack[i];
      depth = kMaxDepth - 1;
    }
    stack[depth++] = origin;
  }

  // The newest entry is a jump's, and the reader has not settled at the new place yet.
  static bool jumpOpen(const Entry (&stack)[kMaxDepth], const int depth) {
    return depth > 0 && stack[depth - 1].pagesLeft > 0;
  }

  // The reader jumps away from `origin`. None: that place is not known, and only an open jump can be gone on from.
  // True when the stack changed.
  static bool pushJump(Entry (&stack)[kMaxDepth], int& depth, const std::optional<Entry>& origin) {
    if (jumpOpen(stack, depth)) {
      Entry& open = stack[depth - 1];
      const bool changed = open.pagesLeft != kPagesReadOn;
      open.pagesLeft = kPagesReadOn;
      return changed;
    }
    if (!origin) return false;
    push(stack, depth, *origin);
    stack[depth - 1].openDetour = false;
    stack[depth - 1].pagesLeft = kPagesReadOn;
    return true;
  }

  // The reader has read a page and turned it. Jumps read on from long enough lapse, also below a link followed since.
  // True when the stack changed.
  static bool readOn(Entry (&stack)[kMaxDepth], int& depth) {
    bool changed = false;
    int kept = 0;
    for (int i = 0; i < depth; i++) {
      const bool jump = stack[i].pagesLeft > 0;
      if (jump) changed = true;
      if (jump && --stack[i].pagesLeft == 0) continue;
      if (kept != i) stack[kept] = stack[i];
      kept++;
    }
    depth = kept;
    return changed;
  }

  // Removes the newest entry. The caller reads it at stack[depth] afterwards.
  static void pop(int& depth) {
    if (depth > 0) depth--;
  }

  // A link that lands back where an earlier one was followed from -- a note's "Return", a backlink
  // to the marker the reader tapped -- is a return, not one more detour. Answers the depth the stack
  // goes back to: the index of the newest entry on `spine` within a page of `page`, which is dropped
  // with everything above it, as Back would have. -1 when there is none. The newest entry itself is
  // never matched: it was pushed for this very link, and is where it was tapped.
  //
  // Within a page rather than on it, because an id inside a paragraph can name the page of a nearby
  // line, not of the marker itself: with hyphenation on a split word counts twice in the lines, so
  // an inline id can be recorded a few lines early, and an id past the parser's queue of 16 is
  // recorded at the page reached so far. A backlink to the marker can therefore land a page off.
  //
  // Based on crosspoint-reader PR #3799 (Ruslan Sukharev, @skhrv), whose FootnoteHistory unwinds the
  // same way; theirs matches any page of the origin's spine when the link crosses spines.
  static int returnDepth(const Entry (&stack)[kMaxDepth], const int depth, const int spine, const int page) {
    for (int i = depth - 2; i >= 0; i--) {
      const int pagesAway = stack[i].pageNumber - page;
      if (stack[i].spineIndex == spine && pagesAway >= -1 && pagesAway <= 1) return i;
    }
    return -1;
  }

  // Bytes written to `out`; 0 for an empty stack, which is stored as no file at all.
  static size_t encode(const Entry (&stack)[kMaxDepth], const int depth, uint8_t (&out)[kMaxSize]) {
    if (depth <= 0 || depth > kMaxDepth) return 0;
    out[0] = kVersion;
    out[1] = static_cast<uint8_t>(depth);
    for (int i = 0; i < depth; i++) {
      uint8_t* p = out + 2 + i * kEntrySize;
      put16(p, stack[i].spineIndex);
      put16(p + 2, stack[i].pageNumber);
      put16(p + 4, stack[i].pageCount);
      // 0 is the paragraph LUT's "none" (Section::getParagraphIndexForPage), never an anchor.
      put16(p + 6, stack[i].hasParagraph ? stack[i].paragraphIndex : 0);
      const uint32_t offset = stack[i].visibleOffset.value_or(kNoOffset);
      put16(p + 8, static_cast<int>(offset & 0xFFFF));
      put16(p + 10, static_cast<int>(offset >> 16));
      put16(p + 12, stack[i].picture.number);  // below 0 as in PicturePage, in two bytes
      put16(p + 14, stack[i].picture.of);
      p[16] = stack[i].pagesLeft;
    }
    return 2 + depth * kEntrySize;
  }

  // The stored depth, with `stack` filled; 0 when the file is anything but a whole stack this book
  // can use -- another version, a size that is not exactly the depth's, or an entry naming a spine
  // the book no longer has. All or nothing: a stack missing an entry would send Back to the wrong
  // origin. `stack` is left untouched when the answer is 0.
  static int decode(const uint8_t* data, const size_t size, const int spineCount, Entry (&stack)[kMaxDepth]) {
    const size_t entrySize = size < 2 ? 0 : entrySizeOf(data[0]);
    if (entrySize == 0) return 0;
    const bool withText = data[0] != kVersionWithoutText;
    const bool withJumps = data[0] == kVersion;
    const int depth = data[1];
    if (depth < 1 || depth > kMaxDepth || size != 2 + depth * entrySize) return 0;
    for (int i = 0; i < depth; i++) {
      if (get16(data + 2 + i * entrySize) >= spineCount) return 0;
    }
    for (int i = 0; i < depth; i++) {
      const uint8_t* p = data + 2 + i * entrySize;
      Entry e;
      e.spineIndex = get16(p);
      e.pageNumber = get16(p + 2);
      e.pageCount = get16(p + 4);
      e.paragraphIndex = get16(p + 6);
      e.hasParagraph = e.paragraphIndex != 0;
      const uint32_t offset = withText ? get16(p + 8) | static_cast<uint32_t>(get16(p + 10)) << 16 : kNoOffset;
      if (offset != kNoOffset) {
        e.visibleOffset = offset;
        e.picture = {static_cast<int16_t>(get16(p + 12)), get16(p + 14)};
      }
      if (withJumps) e.pagesLeft = std::min(p[16], kPagesReadOn);
      stack[i] = e;
    }
    return depth;
  }

 private:
  // 0 for a version this firmware does not read.
  static size_t entrySizeOf(const uint8_t version) {
    switch (version) {
      case kVersion:
        return kEntrySize;
      case kVersionWithoutText:
        return kEntrySizeWithoutText;
      case kVersionWithoutJumps:
        return kEntrySizeWithoutJumps;
      default:
        return 0;
    }
  }
  static void put16(uint8_t* out, const int value) {
    out[0] = static_cast<uint8_t>(value & 0xFF);
    out[1] = static_cast<uint8_t>((value >> 8) & 0xFF);
  }
  static uint16_t get16(const uint8_t* in) { return static_cast<uint16_t>(in[0] | (in[1] << 8)); }
};
