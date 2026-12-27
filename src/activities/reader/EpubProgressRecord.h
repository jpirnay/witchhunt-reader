#pragma once

#include <Epub/BookFormat.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>

// The EPUB reader's progress.bin record, little-endian:
//   spine(2) page(2) pageCount(2) percent(1) [paragraph(2) [chapterPage(2) chapterTotal(2)
//   printedPageLength(1) printedPage(n) [visibleOffset(4) [picture(2) pictures(2)]]]]
//
// The paragraph is the page's entry in the section's paragraph LUT (the same index KOReader sync
// anchors on). It is written when the reader closes a book, so a book reopened under a different
// layout -- settings changed outside the book, or a firmware whose section layout version moved --
// lands on the paragraph it was left at instead of a page number rescaled by page count.
//
// The tail after it (Shown) is what the reader's status bar showed for that page. It is written on
// the same close, for readers of the file that cannot lay the book out themselves: the sleep
// screen's overlay would otherwise count pages per spine item and look up the printed page in the
// section cache on its own, and disagree with the screen the user just left.
//
// The visible offset is where the page starts in the chapter's text (VisibleText.h), from the same
// close. It says where the book was left under any layout, down to the page, and every chapter has
// one, where a Calibre book's <body><div><p> counts no paragraphs. Pages with nothing but pictures start at the offset
// of the text after them: for one of those, which of them it is follows.
//
// Older files are shorter, and every other reader of the file (home progress badge, older
// firmware) reads a fixed prefix, so the optional tail is invisible to them.
struct EpubProgressRecord {
  // A printed-page label longer than this is left out rather than cut mid-label.
  static constexpr size_t kMaxPrintedPage = 15;

  struct Shown {
    uint16_t chapterPage = 0;   // 1-based page within the whole TOC chapter (#325, ChapterPageSpan)
    uint16_t chapterTotal = 0;  // pages in that chapter, possibly partly estimated; 0: unknown
    std::string printedPage;    // as the status bar shows it, e.g. "(42)" or "(7/8)"; empty: none
  };

  int spineIndex = 0;
  int page = 0;
  int pageCount = 0;  // 0: unknown (written mid-build or by a sync restore)
  // As pageCount: no page is known yet, and `page` is the place as this many parts of the chapter. A book left while
  // the chapter it had jumped to was not laid out. Scaled to the chapter's pages on the next open, as any page of
  // another layout is; no chapter comes near this many. A paragraph beside it goes first, where the chapter counts it.
  static constexpr int kShareParts = 10000;
  // `pageCount` to estimate pages with: 0, unknown, where it says that `page` is a share.
  static constexpr int pagesCounted(const int pageCount) { return pageCount == kShareParts ? 0 : pageCount; }
  uint8_t percent = 0;
  std::optional<uint16_t> paragraph;
  std::optional<Shown> shown;
  std::optional<uint32_t> visibleOffset;

  // Which of the pages with nothing but pictures that start at one offset, before the page with the text there.
  struct PicturePage {
    static constexpr int kNone = -1;     // the page with the text
    static constexpr int kUnknown = -2;  // nobody asked, or the record is from before this was written
    int number = kUnknown;               // 0 the first
    int of = 0;  // how many there are; 0 not known: a build has not come to that text, or the heap ran out before it
  };
  PicturePage picture;  // with a visibleOffset only

  static constexpr size_t kMaxSize = 14 + kMaxPrintedPage + 4 + 4;

  // CrossPoint's record, since its 1.5: spine(2) page(2) pageCount(2) textOffset(4), in the same folder up to its 2.0.
  // None of ours has that size. Its first 6 bytes read as ours; byte 6 is no percent, and its offset counts the text
  // differently from visibleOffset.
  static constexpr size_t kCrossPointSize = 10;

  // A text file's record is never shorter: one of 7 bytes or less is that of the old reader for it, which has a byte
  // offset where this has the page and its count (TxtStateMigration).
  static constexpr size_t kMinTxtSize = 9;

  // Returns the number of bytes written to `out`: 7 or 9 as before without `shown` or an offset (9 for a TXT),
  // otherwise the full tail, with the paragraph slot written as 0 (the LUT's "none") when there is
  // no paragraph, and an offset written behind an empty `shown` if there is none.
  size_t encode(uint8_t (&out)[kMaxSize], const BookFormat format) const {
    put16(out, spineIndex);
    put16(out + 2, page);
    put16(out + 4, pageCount);
    out[6] = percent;
    const uint16_t anchor = paragraph ? *paragraph : 0;
    if (!shown && !visibleOffset) {
      if (anchor == 0 && !isTextFile(format)) return 7;
      put16(out + 7, anchor);
      return 9;
    }
    const Shown tail = shown.value_or(Shown{});
    put16(out + 7, anchor);
    put16(out + 9, tail.chapterPage);
    put16(out + 11, tail.chapterTotal);
    const size_t labelLength = tail.printedPage.size() <= kMaxPrintedPage ? tail.printedPage.size() : 0;
    out[13] = static_cast<uint8_t>(labelLength);
    memcpy(out + 14, tail.printedPage.data(), labelLength);
    const size_t end = 14 + labelLength;
    if (!visibleOffset) return end;
    put32(out + end, *visibleOffset);
    if (picture.number == PicturePage::kUnknown) return end + 4;
    put16(out + end + 4, picture.number);  // kNone as 0xFFFF
    put16(out + end + 6, picture.of);
    return end + 8;
  }

  // Accepts every size the reader has ever written: 4 (spine, page), 6 (+ pageCount),
  // 7 (+ percent), 9 (+ paragraph), 14+ (+ shown), 18+ (+ visibleOffset) and 22+ (+ picture). A 5-byte file is a torn
  // write and is rejected, as it always was, and of a CrossPoint record (kCrossPointSize) only the page is taken. A
  // record torn anywhere after the percent keeps what came before the tear: an 8-byte one its first 7, a cut inside
  // `shown` everything but `shown`. Of a TXT nothing shorter than kMinTxtSize is one of these.
  static std::optional<EpubProgressRecord> decode(const uint8_t* data, const size_t size, const BookFormat format) {
    if (isTextFile(format) && size < kMinTxtSize) return std::nullopt;
    if (size < 4 || size == 5) return std::nullopt;
    EpubProgressRecord r;
    r.spineIndex = get16(data);
    r.page = get16(data + 2);
    if (size >= 6) r.pageCount = get16(data + 4);
    if (size == kCrossPointSize) return r;
    if (size >= 7) r.percent = data[6];
    // 0 is "no paragraph opened yet" in the LUT, never an anchor (Section::getParagraphIndexForPage).
    if (size >= 9 && get16(data + 7) != 0) r.paragraph = get16(data + 7);
    if (size >= 14) {
      const size_t labelLength = data[13];
      if (labelLength <= kMaxPrintedPage && size >= 14 + labelLength) {
        Shown s;
        s.chapterPage = get16(data + 9);
        s.chapterTotal = get16(data + 11);
        s.printedPage.assign(reinterpret_cast<const char*>(data + 14), labelLength);
        r.shown = std::move(s);
        const uint8_t* text = data + 14 + labelLength;
        if (size >= 14 + labelLength + 4) r.visibleOffset = get32(text);
        if (size >= 14 + labelLength + 8) {
          r.picture = {static_cast<int16_t>(get16(text + 4)), get16(text + 6)};
        }
      }
    }
    return r;
  }

 private:
  static void put16(uint8_t* out, const int value) {
    out[0] = static_cast<uint8_t>(value & 0xFF);
    out[1] = static_cast<uint8_t>((value >> 8) & 0xFF);
  }
  static uint16_t get16(const uint8_t* in) { return static_cast<uint16_t>(in[0] | (in[1] << 8)); }
  static void put32(uint8_t* out, const uint32_t value) {
    put16(out, static_cast<int>(value & 0xFFFF));
    put16(out + 2, static_cast<int>(value >> 16));
  }
  static uint32_t get32(const uint8_t* in) {
    return static_cast<uint32_t>(get16(in)) | (static_cast<uint32_t>(get16(in + 2)) << 16);
  }
};
