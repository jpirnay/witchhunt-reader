#pragma once

#include <Epub/FootnoteEntry.h>  // FOOTNOTE_HREF_LEN, the bound on the memo below
#include <HalStorage.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

class BuildArena;  // lib/Memory — optional scratch for a note document's inflate ring
class Epub;

// Book-level inline-footnote preview cache ("footnotes.bin" in the book's cache dir).
//
// Real-world books rarely carry the EPUB 3 semantic markup the original per-chapter
// prepass relied on: notes are centralised in a separate rearnotes spine file (classic
// French/academic layout), or scattered across tiny Calibre split files addressed by
// bare `filepos` anchors with untagged `*` reference links (MOBI conversions). Both
// are invisible to a same-file, epub:type-gated scan.
//
// This module resolves notes ONE SPINE AT A TIME, from inside that spine's build:
//   Pass A: scan this spine's document for footnote-shaped links — short marker text
//           (*, †, digits …) or noteref-tagged — and collect their resolved targets
//           (spine index + fragment). Reads the inflated XHTML the build just banked,
//           so it costs an SD read and a SAX walk, never a second inflate.
//   Pass B: for the targets not already in the store, stream each target document once,
//           capturing the note text at every wanted anchor id (subtree text, or the text
//           FOLLOWING an empty inline anchor until its parent block closes — the Calibre
//           filepos pattern), and append the results.
// Results accumulate in footnotes.bin as the reader moves through the book; section builds
// read them back through Lookup, which holds nothing in RAM.
//
// Doing this INSIDE the build, before its layout parse, is what makes inline expansion safe:
// preview text is a layout input, so it must be present before the spine is laid out or the
// resulting page cache would be keyed "previews on" while showing bare markers. The old design
// scanned the whole book on first sighting of a footnote and then had to throw away and rebuild
// the chapter the reader was sitting in.
//
// File format v1 (little-endian):
//   u32 magic 'FNP1' | u16 version | u16 count | u32 indexOffset
//   blob:  count x { u16 textLen, char text[textLen] }   (gather order)
//   index: count x { u32 keyHash, u32 blobOffset }        (sorted by keyHash)
// Key string: "<targetSpineIndex>#<fragment>", FNV-1a 32-bit. A 32-bit collision
// inside one book shows a wrong preview — cosmetically harmless, astronomically rare.
namespace FootnotePreviews {

constexpr const char* CACHE_FILENAME = "/footnotes.bin";
// How many notes one book's store may hold. This bounded the RAM the resolver held, back when a
// pass read the whole index into memory; it does not any more (see Store), so what it bounds now
// is SD space and lookup depth: 8 bytes of index per note plus its text, and log2(N) eight-byte
// reads to find one. At 2048 that is a 16 KB index, at most ~480 KB of note text, and eleven
// reads a lookup.
//
// 512 was measurably too small. The Anarchy carries ~1,100 notes, and the store filled five
// chapters into the narrative: spine 25 resolved 33 of its 118 notes and every chapter after it
// fell back to bare markers, with nothing on screen to say why. There is no eviction -- a full
// store stays full for that book -- so the cliff was permanent.
constexpr size_t MAX_ENTRIES = 2048;     // index cap in Lookup matches
constexpr size_t MAX_TEXT_BYTES = 240;   // per-preview text cap (matches old table)
constexpr size_t MIN_SUBTREE_BYTES = 8;  // below this, an id'd element is treated as an
                                         // empty anchor and capture continues past it

// True when the book's preview store exists (cheap existence probe).
bool cacheExists(const std::string& bookCachePath);

// True when this spine's links have been scanned and every note they point at is stored — i.e.
// building it needs no resolve work at all. Costs one small read. Note the question is "is there
// anything outstanding", NOT "does it have notes": a chapter without footnotes answers true.
//
// Background-B asks it to size its gates, NOT to decide whether to build: it must never be used
// to skip a spine, because the bit is only ever set BY a build, which makes skipping
// self-perpetuating — that was issue #211, where look-ahead died for whole books.
bool spineResolved(const std::string& bookCachePath, int spineIndex);

// Most footnote-shaped links one spine may contribute in a single pass. Links past the cap keep
// their plain marker and stay navigable.
//
// It said "a chapter with more than this many notes does not exist in practice — Feet of Clay's
// heaviest has 5", and at 128 that was comfortable. It is not true of annotated non-fiction:
// The Anarchy has chapters with 162 and 180 note callers, and five of its chapters reported
// exactly 128 resolved, i.e. silently truncated.
//
// This is the one number here that IS a RAM budget, because a pass holds its targets, the subset
// still missing, their key hashes, and the index rows it adds — four arrays that all scale with
// it, ~28 bytes a target between them, so 256 costs ~7 KB against 128's ~3.5 KB. That is
// affordable specifically because the resolve runs BETWEEN the build's extract and layout
// phases (see Section::beginInlineFootnotePreviewResolve): its working set never overlaps the
// ~20 KB layout parse, which is what the build's heap gates are sized against.
constexpr size_t MAX_TARGETS_PER_SPINE = 256;

// Resolves every footnote-shaped link in `spineIndex`'s document whose note text is not already
// in the store, and appends what it finds. Idempotent: a spine that has been resolved before
// re-scans its links (cheap, from banked XHTML) and finds every target present, appending
// nothing. `bankedHtmlPath`, when non-empty and matching the spine's inflated size, is read
// instead of the ZIP entry.
//
// Returns false when the pass could not complete — the store is left exactly as it was, never
// half-updated, and the caller may retry later. Note text that no note file yields (a target
// whose anchor does not exist) is simply absent; there is no negative caching, because "not
// found this time" and "this book has no such note" are not the same statement.
bool resolveSpine(Epub& epub, int spineIndex, const std::string& bankedHtmlPath = {});

// The same work, resumable. resolveSpine() above is this class run to completion in one call.
//
// The resolve runs on the loop task from inside a section build, so it cannot be allowed to take
// however long the book feels like: a 200 KB chapter and a chapter with a hundred callers into a
// fat rearnotes document must both stay responsive. step() therefore does AT MOST one
// STREAM_CHUNK_BYTES chunk of one document, or one bookkeeping transition, and returns — the
// caller decides how many to run before yielding (Section spends its slice budget on them, the
// same way it does on the layout parse). Nothing here measures time, which also makes the
// slicing deterministic to test.
//
// Preemption is safe at any point. The store is only ever written between beginAppend() and
// commit(), and the destructor rolls a half-finished append back, so a resolver torn down
// mid-document (the reader turned a page, Background-B handed its buffer back) leaves the store
// exactly as complete as it found it. The spine's resolved bit is set only by a pass that ran
// to Done, so an abandoned one simply starts again next time.
class Resolver {
 public:
  enum class Step : uint8_t { More, Done, Failed };

  Resolver();
  ~Resolver();
  Resolver(const Resolver&) = delete;
  Resolver& operator=(const Resolver&) = delete;

  // Prepares the pass. `arena`, when it has room, backs the inflate ring and read buffer of any
  // note document that has to come out of the ZIP — worth passing from a build that owns one,
  // since a sliced resolve would otherwise hold that ring on the heap across page renders.
  // False means the pass could not even start (OOM); the store is untouched.
  bool begin(Epub& epub, int spineIndex, const std::string& bankedHtmlPath = {}, BuildArena* arena = nullptr);

  // One bounded unit of work. More = call again, Done = the spine is resolved and its bit set,
  // Failed = the pass gave up and rolled back (the caller may retry later).
  Step step();

 private:
  struct State;
  std::unique_ptr<State> state_;
};

// The most a popup note holds (captureNote): its text and the tags kept with it. A note longer than this is cut, with
// "..." where it stops; the reader's "Go to note" shows the rest where it stands in the book.
constexpr size_t MAX_NOTE_MARKUP_BYTES = 4096;

// The note a link points at, for the reader's footnote sheet: read from its document now, not from the preview store,
// so it works whether inline previews are on or not and is not cut at MAX_TEXT_BYTES. `href` is a link in spine item
// `fromSpineIndex` ("#n3", "notes.xhtml#n3"). The same capture as a preview's (the same note found, the same chrome
// skipped), but as a small XHTML fragment: paragraphs, line breaks, lists and inline emphasis keep their tags, every
// other element gives only its text.
//
// Reads the target document only as far as the note's end: the inflated copy a build left on the card when there is
// one, the archive otherwise. Costs a SAX parser (~9 KB), MAX_NOTE_MARKUP_BYTES and a 1 KB chunk while it runs, plus an
// inflate ring of up to 32 KB and its read buffer on the archive path, taken from `arena` when it has the room (a C3's
// reading heap rarely has 32 KB in one block: the caller lends the secondary framebuffer); every allocation is checked,
// and none is held after it returns. Under RenderLock: resolving a cross-file href reads book.bin through a handle the
// status bar shares.
//
// False when the href leads nowhere, no note text stands at its target (a link back to a caller, an empty anchor with
// a link after it), or memory ran out; outMarkup is then empty.
bool captureNote(Epub& epub, int fromSpineIndex, const char* href, std::string& outMarkup, BuildArena* arena = nullptr);

// What Lookup::locate() answers for a link the store has no note for. No text stands there: the file's header does.
constexpr uint32_t NO_TEXT = 0;

// Disk-backed lookup used during a section build. Holds NOTHING but an open read handle: the
// sorted index is binary-searched in the file itself, and the text is read on a hit.
class Lookup {
 public:
  // Opens and validates footnotes.bin. currentSpineIndex anchors same-file ("#frag")
  // references. Returns false when the file is missing or invalid (previews skipped).
  bool open(const std::string& bookCachePath, const Epub* epub, int currentSpineIndex);

  // Resolves an href from the chapter being parsed ("#frag", "notes.xhtml#frag",
  // "../Text/notes.xhtml#frag") against the index. On a hit fills outText and
  // returns true.
  bool find(const char* href, std::string& outText);

  // The same question without reading the text: where it stands in the file, for a TextReader, or NO_TEXT.
  uint32_t locate(const char* href);

  bool isOpen() const { return entryCount_ > 0; }
  // After an open() that failed: the card gave an error, so the book may well have notes.
  bool unreadable() const { return unreadable_; }

 private:
  // Resolves the file part of a cross-file href to a spine index, remembering the last answer.
  // `pathLen` is the length of the href up to its '#'.
  int resolveTargetSpine(const char* href, size_t pathLen);

  // The one-slot memo behind it. Sized from FootnoteEntry::href, which is the real bound on what
  // reaches find(); a longer path skips the memo rather than growing it, so this costs a fixed
  // 96 bytes wherever a Lookup lives and never touches the heap.
  char lastPath_[FOOTNOTE_HREF_LEN] = {};
  size_t lastPathLen_ = 0;  // 0 = nothing memoised yet
  int lastPathSpine_ = -1;

  // The index used to be read into a heap array of entryCount_ entries — up to 4 KB contiguous,
  // allocated at build SETUP and held for the whole section build, which is the tightest the heap
  // ever gets. Searching it in place costs ~log2(count) eight-byte reads per lookup (nine at the
  // 512-entry cap), nearly all landing in the same one or two filesystem blocks, against a build
  // that runs for seconds. It also removes the allocation that could fail: Section falls back to
  // building WITHOUT previews when the lookup will not open, yet still caches that chapter under
  // the previews-ON hash, so one unlucky allocation used to cost a chapter its previews for good.
  uint32_t indexOffset_ = 0;
  uint16_t entryCount_ = 0;
  bool unreadable_ = false;
  FsFile file_;
  FsFile parkedIndex_;  // open while the index is not in the store itself: a resolve pass is writing there
  const Epub* epub_ = nullptr;
  int currentSpineIndex_ = -1;
};

// Note texts by their places (Lookup::locate), for a list that reads those of the rows it draws: a page can carry 64
// notes, which is 15 KB of text. A place stays good while the book's cache does, because a resolve pass writes behind
// the texts that are there, never over them. Opens the file at the first place asked for and closes it with itself.
class TextReader {
 public:
  explicit TextReader(const std::string& bookCachePath) : path_(bookCachePath + CACHE_FILENAME) {}
  // False, and nothing to be used in outText, for NO_TEXT and where the card gives no text.
  bool read(uint32_t place, std::string& outText);

 private:
  std::string path_;
  FsFile file_;
  bool opened_ = false;  // asked for, whether or not the card gave it
};

}  // namespace FootnotePreviews
