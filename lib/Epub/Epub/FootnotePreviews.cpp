#include "FootnotePreviews.h"

#include <BuildArena.h>
#include <FsHelpers.h>
#include <HalStorage.h>
#include <HeapFit.h>
#include <InflateReader.h>
#include <Logging.h>
#include <Memory.h>
#include <SaxParser/SaxParser.h>
#include <Serialization.h>
#include <ZipFile.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>
#include <type_traits>

#include "../Epub.h"
#include "FootnoteShape.h"
#include "Section.h"

namespace {

constexpr uint32_t CACHE_MAGIC = 0x31504E46;  // "FNP1"
// 2: added the resolved-spine bitmap. A v1 store is discarded rather than migrated — it
// rebuilds a spine at a time as the reader moves, so there is nothing to preserve.
// 3: Unicode spaces at a note's edges are trimmed, and a note of nothing else is not stored. A v2
// store holds "notes" made of U+2005 alone (The Sea Captain's Wife, #388).
// 4: a caller's href resolves against its chapter's folder. A v3 store can hold, for a book with same-named note files
// in two folders, the other folder's note under a caller's key.
// 5: a pass does not end at an entity. A v4 store has no notes from behind the first one, and calls the chapter done.
// 6: a pass does not end at an error in the markup. A v5 store has no notes from behind it, and calls the chapter done.
constexpr uint16_t CACHE_VERSION = 6;
constexpr size_t STREAM_CHUNK_BYTES = 1024;
constexpr size_t MAX_HREF_BYTES = 191;
constexpr uint32_t HEADER_BYTES = 12;    // magic + version + count + indexOffset
constexpr uint32_t INDEX_ROW_BYTES = 8;  // keyHash + blobOffset
// Bitmap of spines whose links have been scanned and whose every target is stored. Sits between
// the header and the blob, one bit per spine, so the answer costs a 76-byte read. Fixed size: a
// book with more spines than this simply has no bits and behaves as it did before, re-scanning
// on each build. 512 covers every book in the corpus by a wide margin (the largest is 30).
constexpr uint32_t RESOLVED_BITMAP_BYTES = 64;
constexpr int RESOLVED_BITMAP_SPINES = static_cast<int>(RESOLVED_BITMAP_BYTES) * 8;
constexpr uint32_t BLOB_START = HEADER_BYTES + RESOLVED_BITMAP_BYTES;
constexpr size_t MAX_MARKER_BYTES = 15;

uint32_t fnv1a32(const char* s) {
  uint32_t h = 2166136261u;
  for (const unsigned char* p = reinterpret_cast<const unsigned char*>(s); *p; ++p) {
    h ^= *p;
    h *= 16777619u;
  }
  return h;
}

// Key = "<targetSpineIndex>#<fragment>": identical construction at gather and lookup
// time, so resolution differences can never desynchronise the two sides. A link may escape the letters of the id it
// names ("#caf%C3%A9").
uint32_t makeKeyHash(const int spineIndex, const char* fragment) {
  std::string decoded;
  if (strchr(fragment, '%') != nullptr) {
    decoded = FsHelpers::placeName(fragment);
    fragment = decoded.c_str();
  }
  char buf[16 + MAX_HREF_BYTES + 1];
  snprintf(buf, sizeof(buf), "%d#%s", spineIndex, fragment);
  return fnv1a32(buf);
}

bool isSpaceChar(const char c) { return c == ' ' || c == '\r' || c == '\n' || c == '\t'; }

// Bytes of the Unicode space separator starting at s[i] -- U+00A0, U+1680, U+2000..U+200A,
// U+202F, U+205F, U+3000 -- or 0. Also 0 when the sequence runs past `len`: a text chunk can end
// mid-character, and its bytes are then kept as text, the safe direction.
size_t unicodeSpaceLen(const char* s, const size_t i, const size_t len) {
  const auto b0 = static_cast<uint8_t>(s[i]);
  if (b0 == 0xC2) return (i + 1 < len && static_cast<uint8_t>(s[i + 1]) == 0xA0) ? 2 : 0;
  if ((b0 & 0xF0) != 0xE0 || i + 2 >= len) return 0;
  const auto b1 = static_cast<uint8_t>(s[i + 1]);
  const auto b2 = static_cast<uint8_t>(s[i + 2]);
  if ((b1 & 0xC0) != 0x80 || (b2 & 0xC0) != 0x80) return 0;
  const uint32_t cp = ((b0 & 0x0Fu) << 12) | ((b1 & 0x3Fu) << 6) | (b2 & 0x3Fu);
  const bool space = cp == 0x1680 || (cp >= 0x2000 && cp <= 0x200A) || cp == 0x202F || cp == 0x205F || cp == 0x3000;
  return space ? 3 : 0;
}

const char* getAttribute(const char** atts, const char* name) {
  if (!atts) return nullptr;
  for (int i = 0; atts[i] && atts[i + 1]; i += 2) {
    if (strcmp(atts[i], name) == 0) return atts[i + 1];
  }
  return nullptr;
}

// Growable array with NO-THROW allocation, for the four collections the gather builds.
//
// std::vector cannot be used here: the firmware compiles -fno-exceptions, so a growth the heap
// cannot satisfy throws bad_alloc straight into std::terminate -> abort(). Device-observed on a
// 30-spine book with 155 note targets: at spine 29 the target list tried to grow from 2048 to
// 4096 bytes, failed, and took the firmware down mid-gather (the "Gathering footnotes" popup was
// on screen at the time).
//
// push() returns false instead, and a pass that cannot complete leaves the store exactly as it
// was rather than persisting a truncated answer — the reader gets plain markers for that spine
// and the next build of it tries again.
template <typename T>
class NoThrowArray {
  static_assert(std::is_trivially_copyable<T>::value, "grows by memcpy");

  std::unique_ptr<T[]> data_;
  size_t size_ = 0;
  size_t capacity_ = 0;

 public:
  bool reserve(const size_t want) {
    if (want <= capacity_) return true;
    auto grown = makeUniqueNoThrow<T[]>(want);
    if (!grown) return false;
    if (size_ > 0) memcpy(grown.get(), data_.get(), size_ * sizeof(T));
    data_ = std::move(grown);
    capacity_ = want;
    return true;
  }
  bool push(const T& value) {
    if (size_ == capacity_ && !reserve(capacity_ > 0 ? capacity_ * 2 : 16)) return false;
    data_[size_++] = value;
    return true;
  }
  void clear() { size_ = 0; }
  void pop() {
    if (size_ > 0) --size_;
  }
  size_t size() const { return size_; }
  const T& operator[](const size_t i) const { return data_[i]; }
  T* begin() { return data_.get(); }
  T* end() { return data_.get() + size_; }
  const T* begin() const { return data_.get(); }
  const T* end() const { return data_.get() + size_; }
};

// 8 bytes, and deliberately no fragment string: Pass B matches an element's id by hashing it the
// same way (makeKeyHash) rather than by comparing text, so the fragments never have to be held in
// RAM at all. At 155 targets that is 1.2 KB instead of the ~5 KB a vector of std::string cost.
// It does mean a 32-bit collision between a note anchor and ANY other id in the same document
// shows the wrong preview text — the format already accepts that risk between note anchors, and
// the odds do not meaningfully change by widening the pool.
struct Target {
  uint32_t keyHash;
  uint16_t spineIndex;
};

// One row of the on-disk index, sorted by key so Lookup can binary-search it.
struct IndexRow {
  uint32_t keyHash;
  uint32_t blobOffset;
  bool operator<(const IndexRow& other) const { return keyHash < other.keyHash; }
};

// Binary search of the on-disk index, shared by the two sides that ask the same question of the
// same bytes: Lookup::find ("what is this note's text?") and Store::contains ("do I already have
// this note?"). They used to answer it differently -- Lookup searched the file, the Store held
// every row in RAM and scanned them linearly -- which is how the store's index became the thing
// that bounded MAX_ENTRIES. One implementation, one format assumption, no rows resident.
//
// `file` must be open for reading and stays open; `count` rows sit at `indexOffset`, sorted by
// keyHash. Returns false when the key is absent or the file cannot be read.
bool findIndexRow(FsFile& file, const uint32_t indexOffset, const uint16_t count, const uint32_t keyHash,
                  uint32_t& outBlobOffset) {
  int lo = 0;
  int hi = static_cast<int>(count) - 1;
  while (lo <= hi) {
    const int mid = lo + (hi - lo) / 2;
    uint32_t row[2] = {0, 0};
    if (!file.seekSet(indexOffset + static_cast<uint32_t>(mid) * INDEX_ROW_BYTES)) return false;
    if (file.read(reinterpret_cast<uint8_t*>(row), sizeof(row)) != static_cast<int>(sizeof(row))) return false;
    if (row[0] == keyHash) {
      outBlobOffset = row[1];
      return true;
    }
    if (row[0] < keyHash) {
      lo = mid + 1;
    } else {
      hi = mid - 1;
    }
  }
  return false;
}

// A pass writes its texts where the index stands, and before the first of them it parks the index beside the store
// (Store::beginAppend). From then to the pass's end the parked one is the index, for whoever looks up a note in between
// and after a power cut: the store's own is written over in part then, in a file whose length still fits its header.
std::string parkedIndexPath(const std::string& storePath) { return storePath + ".idx"; }

enum class ParkedIndex : uint8_t {
  None,     // the store's own index is good
  Open,     // this is the index, and the store's own is written over
  Unknown,  // the card gives an error: the store's own may be written over, and nothing shows it
};

// Opens the parked index of a store with `count` notes. One of another length counts as none: it was cut off while it
// was written, or is left from a pass that did end, and in both cases the store's own is good.
ParkedIndex openParkedIndex(const std::string& storePath, const uint16_t count, FsFile& file) {
  if (count == 0) return ParkedIndex::None;
  const std::string path = parkedIndexPath(storePath);
  switch (Storage.lookUp(path.c_str())) {
    case HalStorage::Found::No:
      return ParkedIndex::None;
    case HalStorage::Found::Unknown:
      return ParkedIndex::Unknown;
    case HalStorage::Found::Yes:
      break;
  }
  if (!Storage.openFileForRead("FNP", path, file)) return ParkedIndex::Unknown;
  if (file.size() == static_cast<uint32_t>(count) * INDEX_ROW_BYTES) return ParkedIndex::Open;
  file.close();
  return ParkedIndex::None;
}

struct StoreHeader {
  uint32_t magic = 0;
  uint16_t version = 0;
  uint16_t count = 0;
  uint32_t indexOffset = 0;

  bool valid() const {
    return magic == CACHE_MAGIC && version == CACHE_VERSION && count <= FootnotePreviews::MAX_ENTRIES &&
           indexOffset >= BLOB_START;
  }
  uint32_t indexBytes() const { return static_cast<uint32_t>(count) * INDEX_ROW_BYTES; }
  // With a parked index the file is as long as what the pass wrote, and never shorter than it was before.
  bool fits(const uint32_t fileSize, const bool parked) const {
    const uint32_t end = indexOffset + indexBytes();
    return parked ? fileSize >= end : fileSize == end;
  }
};
static_assert(sizeof(StoreHeader) == HEADER_BYTES);

// From the start of the file. False when the card does not give it; one of a file too short for it is not valid().
bool readHeader(FsFile& file, StoreHeader& header) {
  if (file.read(reinterpret_cast<uint8_t*>(&header), sizeof(header)) == static_cast<int>(sizeof(header))) return true;
  header = {};
  return file.size() < sizeof(header);
}

// The text whose record stands at `place` in the store. False where none does.
bool readTextAt(FsFile& file, const uint32_t place, std::string& outText) {
  uint16_t len = 0;
  if (place < BLOB_START || !file.seekSet(place)) return false;
  serialization::readPod(file, len);
  if (len == 0 || len > FootnotePreviews::MAX_TEXT_BYTES) return false;
  outText.resize(len);
  return file.read(reinterpret_cast<uint8_t*>(&outText[0]), len) == static_cast<int>(len);
}

// Pass A: SAX scan of one spine document collecting footnote-shaped link targets.
class LinkScanner {
  SaxParser parser_;
  const Epub& epub_;
  const int spineIndex_;
  NoThrowArray<Target>& targets_;
  bool oom_ = false;
  int depth_ = 0;
  int linkDepth_ = -1;
  bool linkIsNoteref_ = false;
  char href_[MAX_HREF_BYTES + 1] = {};
  char text_[MAX_MARKER_BYTES + 1] = {};
  size_t textLen_ = 0;
  bool textOverflow_ = false;

  static bool isInternalHref(const char* href) {
    if (!href || *href == '\0') return false;
    return strstr(href, "://") == nullptr && strncmp(href, "mailto:", 7) != 0 && strncmp(href, "javascript:", 11) != 0;
  }

  static void startElement(void* ctx, const char* name, const char** atts) {
    auto* self = static_cast<LinkScanner*>(ctx);
    if (self->linkDepth_ < 0 && strcmp(name, "a") == 0) {
      const char* href = getAttribute(atts, "href");
      if (isInternalHref(href) && strchr(href, '#') != nullptr &&
          FsHelpers::fitHref(href, self->href_, sizeof(self->href_))) {
        self->linkDepth_ = self->depth_;
        self->linkIsNoteref_ =
            FootnoteShape::isNoterefTagged(getAttribute(atts, "epub:type"), getAttribute(atts, "role"));
        self->textLen_ = 0;
        self->textOverflow_ = false;
      }
    }
    ++self->depth_;
  }

  static void characterData(void* ctx, const char* text, const int length) {
    auto* self = static_cast<LinkScanner*>(ctx);
    if (self->linkDepth_ < 0) return;
    for (int i = 0; i < length; ++i) {
      // Leading whitespace does not consume the marker budget. Pretty-printed XHTML writes
      // <a href="#n1">\n        1\n      </a>, whose indentation alone exceeds
      // MAX_MARKER_BYTES — the link would overflow before its marker was ever seen, and a
      // real footnote would be dropped from the cache. isMarkerText trims the rest.
      if (self->textLen_ == 0 && isSpaceChar(text[i])) continue;
      if (self->textLen_ >= MAX_MARKER_BYTES) {
        self->textOverflow_ = true;  // too long to be a marker; noteref tagging may still qualify
        return;
      }
      self->text_[self->textLen_++] = text[i];
    }
  }

  static void endElement(void* ctx, const char*) {
    auto* self = static_cast<LinkScanner*>(ctx);
    --self->depth_;
    if (self->linkDepth_ != self->depth_) return;
    self->text_[self->textLen_] = '\0';
    const bool qualifies =
        self->linkIsNoteref_ || (!self->textOverflow_ && FootnoteShape::isMarkerText(self->text_, self->textLen_));
    if (qualifies && self->targets_.size() < FootnotePreviews::MAX_TARGETS_PER_SPINE) {
      const char* hash = strchr(self->href_, '#');
      const char* fragment = hash + 1;  // '#' presence checked at startElement
      if (*fragment != '\0') {
        const int targetSpine = self->epub_.resolveLinkToSpineIndex(self->href_, self->spineIndex_);
        if (targetSpine >= 0) {
          const uint32_t keyHash = makeKeyHash(targetSpine, fragment);
          const bool seen = std::any_of(self->targets_.begin(), self->targets_.end(),
                                        [&](const Target& t) { return t.keyHash == keyHash; });
          if (!seen && !self->targets_.push({keyHash, static_cast<uint16_t>(targetSpine)})) {
            self->oom_ = true;  // caller abandons the gather; see NoThrowArray
          }
        }
      }
    }
    self->linkDepth_ = -1;
  }

 public:
  LinkScanner(const Epub& epub, const int spineIndex, NoThrowArray<Target>& targets)
      : epub_(epub), spineIndex_(spineIndex), targets_(targets) {}
  bool outOfMemory() const { return oom_; }
  // Scans chapter XHTML (HTML-flavored): enable bare-void-tag repair.
  // Parser state from caller-provided storage (the build arena); call before setup().
  void useExternalState(void* storage, const size_t bytes) { parser_.setExternalState(storage, bytes); }
  bool setup() { return parser_.init(this, startElement, endElement, characterData, nullptr, true); }
  bool feed(const uint8_t* data, const size_t size) { return parser_.feed(data, size); }
  void finalize() { parser_.finalize(); }
};

// Pass B: SAX scan of one target spine document capturing note text at wanted anchors.
// Handles both real-world shapes:
//  - container id (<p id="n3">text</p>, <aside epub:type="rearnote" id=...>): subtree text.
//  - empty inline anchor (<a id="filepos123"/>text…</p>, Calibre/MOBI): the subtree
//    yields nothing, so capture continues past the anchor until its parent block closes
//    or the NEXT wanted anchor starts (sequential rearnote lists).
//
// Two outputs. A preview (the store's) is the note's text alone, flattened onto one line and cut
// at MAX_TEXT_BYTES. A popup note (captureNote) keeps the markup a reader sees in a note --
// paragraphs, line breaks, lists and inline emphasis -- as a small XHTML fragment in the caller's
// larger buffer, every other element reduced to its text. Which note is found, and where it ends,
// is decided the same way for both, by the TEXT captured: tags never count towards it.
class NoteCapturer {
 public:
  // Where a finished note goes: a function and its context rather than a std::function, whose handler each caller would
  // instantiate.
  using EmitFn = void (*)(void* ctx, uint32_t keyHash, const char* text, size_t len);

 private:
  SaxParser parser_;
  const int spineIndex_;                  // the document being scanned; anchors the id hashes
  const NoThrowArray<uint32_t>& wanted_;  // key hashes of the targets that live in this spine
  EmitFn emit_;
  void* emitCtx_;
  int depth_ = 0;
  int captureDepth_ = -1;  // depth of the id'd element while capturing, -1 = idle
  int skipDepth_ = -1;     // depth of a chrome element being skipped over, -1 = not skipping
  bool tailMode_ = false;  // id element closed short; capturing following siblings
  size_t activeIdx_ = 0;   // wanted_ index being captured
  char text_[FootnotePreviews::MAX_TEXT_BYTES + 1] = {};
  // Where the capture goes: text_ for a preview, the caller's buffer for a popup note. `cap_` bytes before the
  // terminator.
  char* buf_ = text_;
  size_t cap_ = FootnotePreviews::MAX_TEXT_BYTES;
  size_t textLen_ = 0;   // bytes in buf_, tags included
  size_t plainLen_ = 0;  // text bytes among them: what says whether a note is here at all
  bool truncated_ = false;

  // Markup mode (the popup note): the kept elements open in the capture, innermost last, and the bytes their end tags
  // need. Those bytes, and three for the "..." of a cut note, are held back from the text, so a note cut short still
  // closes every element it opened and stays a well-formed fragment.
  struct OpenTag {
    uint8_t tag;  // index into kKeptTags
    int16_t depth;
  };
  static constexpr uint8_t kMaxOpenTags = 12;
  bool markup_ = false;
  OpenTag open_[kMaxOpenTags] = {};
  uint8_t openCount_ = 0;
  size_t closeBytes_ = 0;

  // The elements a note keeps in markup mode: what the reader sees of its structure and emphasis. Anything else -- a
  // span, a table, a link (isChrome() drops a back-link) -- passes its text through without its tags, so no attribute
  // or class reaches the fragment and nothing in it needs the book's stylesheet. "br" is the one void element.
  static constexpr const char* const kKeptTags[] = {"p",   "div",   "br", "i",          "em",   "b",  "strong", "sup",
                                                    "sub", "small", "u",  "blockquote", "cite", "ol", "ul",     "li"};
  static constexpr uint8_t kBreakTag = 2;
  static int keptTag(const char* name) {
    for (size_t i = 0; i < sizeof(kKeptTags) / sizeof(kKeptTags[0]); ++i) {
      if (strcmp(name, kKeptTags[i]) == 0) return static_cast<int>(i);
    }
    return -1;
  }

  // Whether `bytes` more fit, keeping back in markup mode what the open elements' end tags and a cut note's "..." will
  // need. For a preview it is the plain capacity test it always was.
  bool room(const size_t bytes) const { return textLen_ + bytes + (markup_ ? closeBytes_ + 3 : 0) <= cap_; }
  void put(const char* bytes, const size_t n) {
    memcpy(buf_ + textLen_, bytes, n);
    textLen_ += n;
  }

  void openTag(const char* name) {
    const int tag = keptTag(name);
    if (tag < 0 || truncated_) return;
    const size_t nameLen = strlen(kKeptTags[tag]);
    if (tag == kBreakTag) {
      if (room(5)) put("<br/>", 5);
      return;
    }
    // Too deep to track: the element's text still comes through, without its tags.
    if (openCount_ >= kMaxOpenTags) return;
    if (!room(nameLen + 2 + nameLen + 3)) {
      truncated_ = true;
      return;
    }
    put("<", 1);
    put(kKeptTags[tag], nameLen);
    put(">", 1);
    closeBytes_ += nameLen + 3;
    open_[openCount_++] = {static_cast<uint8_t>(tag), static_cast<int16_t>(depth_)};
  }

  // The innermost open element's end tag, from the bytes held back for it.
  void closeTag() {
    const char* name = kKeptTags[open_[--openCount_].tag];
    const size_t nameLen = strlen(name);
    closeBytes_ -= nameLen + 3;
    put("</", 2);
    put(name, nameLen);
    put(">", 1);
  }

  // Hash the id exactly as Pass A hashed the href fragment that points at it, so the two sides
  // cannot drift — the same rule the key comment states. Costs one snprintf per id'd element,
  // and saves holding every fragment string in RAM for the whole gather.
  int findWanted(const char* id) const {
    if (!id || *id == '\0') return -1;
    const uint32_t key = makeKeyHash(spineIndex_, id);
    for (size_t i = 0; i < wanted_.size(); ++i) {
      if (wanted_[i] == key) return static_cast<int>(i);
    }
    return -1;
  }

  // Chrome inside a note container that is not part of the note's prose: the number repeated as
  // a heading, and the "back to the text" link most converters append. Both are noise in a
  // preview — the reader is looking at the marker already, and a preview reading
  // "1 Or, if you are a believer in Omnianism, the Pole. note_1" (Small Gods, device-observed)
  // spends a third of its width saying nothing. The capture root itself is never skipped: in the
  // Calibre pattern the anchor IS an <a>.
  //
  // A preview, one line cut short, drops every link. A popup note (markup mode) is read whole, and a
  // link in its text is its words: "See <a>Chapter 4</a> or <a>www.example.org</a>." came out as
  // "See or .". There a link is chrome only as the note's back-link: the one before any of its text,
  // or one that says it is a back-link (EPUB 3's "backlink", ARIA's "doc-backlink", which Pandoc
  // puts on the arrow at a note's end).
  bool isChrome(const char* name, const char** atts) const {
    if (name[0] == 'h' && name[1] >= '1' && name[1] <= '6' && name[2] == '\0') return true;
    if (strcmp(name, "a") != 0) return false;
    if (!markup_ || plainLen_ == 0) return true;
    return FootnoteShape::hasAttributeToken(getAttribute(atts, "epub:type"), "backlink") ||
           FootnoteShape::hasAttributeToken(getAttribute(atts, "role"), "doc-backlink");
  }

  // True when the element carrying the wanted id is itself a LINK — an <a> with an href.
  //
  // That is a caller, not a note. A notes document's entries each open with a link back to the
  // caller they belong to ("<a href="chapter.xhtml#fnen1">1</a>"), and those back-links are
  // marker-shaped, so Pass A collects them like any other footnote-shaped link. Pass B then found
  // the caller <a> in the chapter, saw a subtree of one character ("1"), took that for the empty
  // inline anchor of the Calibre filepos pattern, and captured the text FOLLOWING it — the
  // chapter's next sentence, stored as if it were the note.
  //
  // On The Anarchy that put 512 entries of chapter prose in the store and spliced them into the
  // endnotes page: every note there rendered as its number, then a parenthesised sentence lifted
  // out of the chapter, then the note. 329 of them in one spine.
  //
  // An <a> WITH an href is the discriminator, and it leaves the pattern this was mistaken for
  // intact: a Calibre filepos anchor is <a id="filepos123"></a> — an id and no href.
  static bool isCallerAnchor(const char* name, const char** atts) {
    if (strcmp(name, "a") != 0) return false;
    const char* href = getAttribute(atts, "href");
    return href != nullptr && *href != '\0';
  }

  void resetCapture() {
    textLen_ = 0;
    plainLen_ = 0;
    truncated_ = false;
    openCount_ = 0;
    closeBytes_ = 0;
  }

  void beginCapture(const size_t targetIdx, const int idDepth) {
    activeIdx_ = targetIdx;
    captureDepth_ = idDepth;
    skipDepth_ = -1;
    tailMode_ = false;
    resetCapture();
  }

  // Drops the capture in progress without emitting: what we were standing on turned out not to
  // be a note.
  void abandonCapture() {
    captureDepth_ = -1;
    skipDepth_ = -1;
    tailMode_ = false;
    resetCapture();
  }

  void finishCapture() {
    for (;;) {
      if (textLen_ > 0 && buf_[textLen_ - 1] == ' ') {
        --textLen_;
      } else if (textLen_ >= 2 && unicodeSpaceLen(buf_, textLen_ - 2, textLen_) == 2) {
        textLen_ -= 2;
      } else if (textLen_ >= 3 && unicodeSpaceLen(buf_, textLen_ - 3, textLen_) == 3) {
        textLen_ -= 3;
      } else {
        break;
      }
    }
    if (markup_) {
      if (truncated_) {
        // Cut at a byte, so possibly inside a character: back off to the last whole one (a whole one at the very end
        // goes too, which costs a letter before the "..." and nothing else). Its three bytes were held back.
        while (textLen_ > 0 && (static_cast<uint8_t>(buf_[textLen_ - 1]) & 0xC0) == 0x80) --textLen_;
        if (textLen_ > 0 && static_cast<uint8_t>(buf_[textLen_ - 1]) >= 0xC0) --textLen_;
        put("...", 3);
      }
      while (openCount_ > 0) closeTag();
    } else if (truncated_ && textLen_ >= 3) {
      buf_[textLen_ - 3] = '.';
      buf_[textLen_ - 2] = '.';
      buf_[textLen_ - 1] = '.';
    }
    buf_[textLen_] = '\0';
    if (plainLen_ > 0) emit_(emitCtx_, wanted_[activeIdx_], buf_, textLen_);
    captureDepth_ = -1;
    skipDepth_ = -1;
    tailMode_ = false;
    openCount_ = 0;
    closeBytes_ = 0;
  }

  static void startElement(void* ctx, const char* name, const char** atts) {
    auto* self = static_cast<NoteCapturer*>(ctx);
    const char* id = getAttribute(atts, "id");
    if (id == nullptr && strcmp(name, "a") == 0) id = getAttribute(atts, "name");  // as the anchor map takes it
    const int wantedIdx = self->findWanted(id);
    if (wantedIdx >= 0) {
      // A new wanted anchor always terminates the previous note's tail capture, whether or not
      // it goes on to start one of its own — in sequential rearnote lists that is what ends each
      // note.
      if (self->captureDepth_ >= 0) self->finishCapture();
      if (!isCallerAnchor(name, atts)) {
        self->beginCapture(static_cast<size_t>(wantedIdx), self->depth_);
      }
    } else if (self->captureDepth_ >= 0 && self->skipDepth_ < 0 && self->isChrome(name, atts)) {
      // A LINK as the very first thing in a tail capture means the id we are standing on is a
      // caller, not a note -- the other half of isCallerAnchor, for converters that put the id
      // on a separate empty element instead of on the link itself:
      //
      //   <span id="Px9r_...10561"></span><a href="notes.xhtml#Px9r_...10845">158</a>
      //
      // The span is empty, so the capture falls into tail mode looking for the Calibre filepos
      // pattern, and then swallows the chapter's own prose after the marker. That pattern is
      // "<a id=...></a>Note text" -- PROSE follows the anchor, not a link. So a link arriving
      // first says this is the wrong end of the reference.
      //
      // Costs a preview for a note whose text genuinely opens with a link, which is rare and
      // merely cosmetic; the alternative is chapter prose stored and displayed as a note, and
      // 101 of them injected into one chapter of the book this was found on.
      if (self->tailMode_ && self->plainLen_ == 0 && isCallerAnchor(name, atts)) {
        self->abandonCapture();
        ++self->depth_;
        return;
      }
      self->skipDepth_ = self->depth_;
    } else if (self->markup_ && self->captureDepth_ >= 0 && self->skipDepth_ < 0) {
      self->openTag(name);
    }
    ++self->depth_;
  }

  static void characterData(void* ctx, const char* text, const int length) {
    auto* self = static_cast<NoteCapturer*>(ctx);
    if (self->captureDepth_ < 0 || self->skipDepth_ >= 0) return;
    for (int i = 0; i < length; ++i) {
      const bool space = isSpaceChar(text[i]);
      if (space && (self->plainLen_ == 0 || self->buf_[self->textLen_ - 1] == ' ')) continue;
      // A Unicode space before any text is skipped the same way, so a target holding nothing else
      // (a contents entry padded with U+2005 around its link) captures nothing and is no note.
      // Inside the note it stays as written: an NBSP keeps its no-break.
      if (self->plainLen_ == 0) {
        const size_t n = unicodeSpaceLen(text, static_cast<size_t>(i), static_cast<size_t>(length));
        if (n > 0) {
          i += static_cast<int>(n) - 1;
          continue;
        }
      }
      const char c = space ? ' ' : text[i];
      // Markup mode writes the three characters XML reserves as entities; the parser handed them over decoded.
      const char* escaped = nullptr;
      if (self->markup_) escaped = c == '&' ? "&amp;" : c == '<' ? "&lt;" : c == '>' ? "&gt;" : nullptr;
      const size_t n = escaped ? strlen(escaped) : 1;
      if (!self->room(n)) {
        self->truncated_ = true;
        return;
      }
      if (escaped) {
        self->put(escaped, n);
      } else {
        self->buf_[self->textLen_++] = c;
      }
      ++self->plainLen_;
    }
  }

  static void endElement(void* ctx, const char*) {
    auto* self = static_cast<NoteCapturer*>(ctx);
    --self->depth_;
    if (self->captureDepth_ < 0) return;
    if (self->skipDepth_ >= 0) {
      if (self->depth_ == self->skipDepth_) self->skipDepth_ = -1;
      return;  // chrome closes before anything else is decided
    }
    // A cut note's end tags wait for finishCapture(), which writes the "..." before them.
    if (!self->truncated_ && self->openCount_ > 0 && self->open_[self->openCount_ - 1].depth == self->depth_) {
      self->closeTag();
    }
    if (!self->tailMode_ && self->depth_ == self->captureDepth_) {
      // The id'd element itself closed. Enough subtree text = container pattern, done;
      // near-empty = inline anchor pattern, keep capturing the following siblings.
      if (self->plainLen_ >= FootnotePreviews::MIN_SUBTREE_BYTES || self->truncated_) {
        self->finishCapture();
      } else {
        self->tailMode_ = true;
      }
    } else if (self->depth_ < self->captureDepth_) {
      // Parent of the anchor closed — the enclosing block is over either way.
      self->finishCapture();
    }
  }

 public:
  NoteCapturer(const int spineIndex, const NoThrowArray<uint32_t>& wanted, const EmitFn emit, void* emitCtx)
      : spineIndex_(spineIndex), wanted_(wanted), emit_(emit), emitCtx_(emitCtx) {}
  // Markup mode, into `buffer`, which holds `capacity` bytes and a terminator.
  NoteCapturer(const int spineIndex, const NoThrowArray<uint32_t>& wanted, const EmitFn emit, void* emitCtx,
               char* buffer, const size_t capacity)
      : spineIndex_(spineIndex),
        wanted_(wanted),
        emit_(emit),
        emitCtx_(emitCtx),
        buf_(buffer),
        cap_(capacity),
        markup_(true) {}
  NoteCapturer(const NoteCapturer&) = delete;
  NoteCapturer& operator=(const NoteCapturer&) = delete;
  // Scans chapter XHTML (HTML-flavored): enable bare-void-tag repair.
  // Parser state from caller-provided storage (the build arena); call before setup().
  void useExternalState(void* storage, const size_t bytes) { parser_.setExternalState(storage, bytes); }
  bool setup() { return parser_.init(this, startElement, endElement, characterData, nullptr, true); }
  bool feed(const uint8_t* data, const size_t size) { return parser_.feed(data, size); }
  void finalize() {
    parser_.finalize();
    if (captureDepth_ >= 0) finishCapture();  // note ran to end-of-document
  }
};

// One spine document, read a chunk at a time, from wherever it is cheapest.
//
// Prefers the inflated XHTML the section builder already left on SD (sections/html_<spine>.bin,
// keyed on the spine alone) over re-opening and re-inflating the ZIP entry. Every spine the
// reader has actually built is sitting there in plain text: inflating it again repeats work a
// build just did, and needs the ZIP's 4 KB EOCD window plus a ~32 KB inflate ring at exactly the
// moment — mid-read, framebuffer resident — the heap can least afford them. Same staleness test
// as the builder: a size mismatch means partial or out-of-date, so fall back to the ZIP (and
// leave the file alone; the next build re-validates it).
//
// next() yields AT MOST one chunk per call and keeps its position, which is what lets the
// resolver spread a document across as many slices as it takes. The one-shot helpers below are
// written on top of it so the two paths cannot drift.
class DocStream {
 public:
  ~DocStream() { close(); }

  // bankIt: write the inflated bytes to the spine's HTML cache as they stream past, so the next
  // chapter pointing into this document reads SD instead of inflating. Ignored when the document
  // is already being read from that cache.
  bool open(Epub& epub, ZipFile& zip, const int spineIndex, const std::string& bankedHtmlPath, const bool bankIt,
            BuildArena* arena = nullptr) {
    close();
    size_t inflatedSize = 0;
    const std::string htmlPath =
        bankedHtmlPath.empty() ? Section::sectionHtmlCachePath(epub.getCachePath(), spineIndex) : bankedHtmlPath;
    if (epub.getSpineItemInflatedSize(spineIndex, &inflatedSize) && inflatedSize > 0) {
      if (Storage.openFileForRead("FNP", htmlPath, file_)) {
        if (file_.size() == inflatedSize) {
          return true;
        }
        file_.close();
      }
    }
    // Only the ZIP path allocates anything worth placing: a read buffer plus an inflate ring
    // sized to the entry (up to 32 KB). Put both in the build's arena when there is room — a
    // resolve runs in slices, so a heap-backed ring would sit on the reading heap across every
    // page render in between. EntryReader does NOT fall back if an arena alloc fails, so the
    // capacity is checked here (mirrors Section::runBuildParse's extract).
    const size_t arenaWanted =
        STREAM_CHUNK_BYTES + InflateReader::ringSizeFor(inflatedSize) + 2 * alignof(std::max_align_t);
    BuildArena* useArena =
        (arena && arena->valid() && arena->capacity() - arena->used() >= arenaWanted) ? arena : nullptr;
    reader_ = makeUniqueNoThrow<ZipFile::EntryReader>(zip, STREAM_CHUNK_BYTES, useArena);
    if (!reader_ || !reader_->open(FsHelpers::normalisePath(epub.getSpineItem(spineIndex).href).c_str())) {
      reader_.reset();
      return false;
    }
    banking_ = bankIt && Storage.openFileForWrite("FNP", htmlPath, bank_);
    return true;
  }

  // Fills `out` with up to `cap` bytes. Returns the byte count and sets *done when the document
  // is exhausted; -1 on a read/inflate error.
  int next(uint8_t* out, const size_t cap, bool* done) {
    *done = false;
    if (file_) {
      const int n = file_.read(out, cap);
      if (n <= 0) {
        *done = true;
        return n < 0 ? -1 : 0;
      }
      return n;
    }
    if (!reader_) {
      *done = true;
      return 0;
    }
    size_t produced = 0;
    if (!reader_->step(out, cap, &produced, done)) {
      return -1;
    }
    // Bank the inflated bytes as they pass. A banked file is only usable if it is complete: the
    // builder's staleness test is a size match, so a stream abandoned part-way simply fails that
    // test later and is re-inflated — nothing to undo here.
    if (banking_ && produced > 0) bank_.write(out, produced);
    return static_cast<int>(produced);
  }

  void close() {
    if (file_) file_.close();
    reader_.reset();
    if (banking_) {
      bank_.close();
      banking_ = false;
    }
  }

 private:
  FsFile file_;                                   // banked XHTML (preferred), unset on the ZIP path
  std::unique_ptr<ZipFile::EntryReader> reader_;  // ZIP path; heap because EntryReader is not movable-in-place
  FsFile bank_;
  bool banking_ = false;
};

// Feeds one whole spine document to a SAX consumer in one call. Returns false on ZIP/read
// errors; SAX-level errors are tolerated (the consumer keeps whatever it saw — same policy as
// the section parser, which survives loose real-world HTML).
template <typename Consumer>
bool streamSpineDocument(Epub& epub, ZipFile& zip, const int spineIndex, const std::string& bankedHtmlPath,
                         uint8_t* chunk, Consumer& consumer, const bool bankIt = false) {
  DocStream doc;
  if (!doc.open(epub, zip, spineIndex, bankedHtmlPath, bankIt)) {
    return false;
  }
  bool done = false;
  while (!done) {
    const int n = doc.next(chunk, STREAM_CHUNK_BYTES, &done);
    if (n < 0) {
      return false;
    }
    if (n > 0 && !consumer.feed(chunk, static_cast<size_t>(n))) {
      break;  // malformed markup mid-stream: keep partial results
    }
  }
  consumer.finalize();
  return true;
}

// Phases of one spine's resolve. Linear: each falls through to the next, and every one of them
// does a BOUNDED amount of work per step() so the caller keeps control of the loop task.
enum class ResolvePhase : uint8_t {
  ScanSpine,    // pass A: SAX-scan this spine's document for footnote-shaped links
  OpenStore,    // read the store, work out which of those targets are missing
  PlanNotes,    // group the missing targets by the document they live in, open the append
  OpenNote,     // start (or finish) one note document
  CaptureNote,  // pass B: SAX-scan that document, capturing text at the wanted anchors
  Commit,       // write the merged index, set the resolved bit
  Finished,
  Failed,
};

}  // namespace

namespace FootnotePreviews {

bool cacheExists(const std::string& bookCachePath) { return Storage.exists((bookCachePath + CACHE_FILENAME).c_str()); }

bool spineResolved(const std::string& bookCachePath, const int spineIndex) {
  if (spineIndex < 0 || spineIndex >= RESOLVED_BITMAP_SPINES) {
    return false;  // outside the bitmap: never claim resolved, so the build still scans
  }
  FsFile file;
  if (!Storage.openFileForRead("FNP", bookCachePath + CACHE_FILENAME, file)) {
    return false;
  }
  StoreHeader header;
  uint8_t byte = 0;
  const bool ok = readHeader(file, header) && header.magic == CACHE_MAGIC && header.version == CACHE_VERSION &&
                  file.seekSet(HEADER_BYTES + static_cast<uint32_t>(spineIndex / 8)) && file.read(&byte, 1) == 1;
  file.close();
  return ok && (byte & (1u << (spineIndex % 8))) != 0;
}

namespace {

// The store's on-disk shape: a header, the resolved-spine bitmap, a blob of length-prefixed
// texts, then the hash index sorted by key. It GROWS -- each resolve pass writes its blobs over
// the old index and then writes a merged index after them.
//
// NOTHING about it is resident in proportion to how much it holds. The index used to be: open()
// read all of it into a NoThrowArray, contains() scanned that linearly, and commit() sorted and
// rewrote it. At 8 bytes a row that made MAX_ENTRIES a RAM budget -- which is why it was 512, and
// why a book with more notes than that silently lost the feature partway through (an 1,100-note
// history stopped expanding notes five chapters in, measured).
//
// Now the index stays on disk end to end. contains() binary-searches it in place; a pass spills
// it aside before its blobs overwrite it, and commit() merges that spill with the pass's own rows
// -- at most MAX_TARGETS_PER_SPINE of them, ~1 KB -- straight back out to the file. The cap is
// now a question about SD space and lookup depth, both cheap (8 bytes a row, log2 reads a
// lookup), rather than about heap. Same shape as BookMetadataCache's spine.bin.tmp pass and the
// section cache's anchor spill.
class Store {
  std::string path_;
  FsFile file_;
  uint8_t resolved_[RESOLVED_BITMAP_BYTES] = {};
  uint32_t blobEnd_ = BLOB_START;      // where the next blob record goes
  uint32_t indexOffset_ = BLOB_START;  // where the index sat when this pass began
  uint16_t existing_ = 0;              // rows present before this pass
  // Only THIS pass's rows. A pass resolves at most one spine's outstanding targets, so this is
  // bounded by MAX_TARGETS_PER_SPINE (~1 KB) whatever MAX_ENTRIES is.
  NoThrowArray<IndexRow> newRows_;
  bool onCard_ = false;  // open() found the store there
  bool spilled_ = false;
  bool allWritten_ = true;  // what this pass put into the store, so far

  // Where the pre-pass index is parked while the pass writes over it. Keyed on the store rather
  // than the spine: only one resolve runs at a time, stepped from the build that owns it.
  std::string spillPath() const { return parkedIndexPath(path_); }

  // HalFile::close() on a handle that was never opened aborts on device, and this class has
  // several paths that reach a close without knowing whether the last one opened anything.
  void closeIfOpen() {
    if (file_) file_.close();
  }

  // An empty store, and nothing beside it that could be taken for its index later: false when that stays.
  bool startAnew() {
    onCard_ = false;
    indexOffset_ = blobEnd_ = BLOB_START;
    existing_ = 0;
    return Storage.lookUp(spillPath().c_str()) == HalStorage::Found::No || Storage.remove(spillPath().c_str());
  }

  // Header + bitmap at the current position. The caller positions and closes.
  bool writeHeader(const uint16_t count, const uint32_t indexOffset) {
    const StoreHeader header{CACHE_MAGIC, CACHE_VERSION, count, indexOffset};
    return file_.write(reinterpret_cast<const uint8_t*>(&header), sizeof(header)) == sizeof(header) &&
           file_.write(resolved_, RESOLVED_BITMAP_BYTES) == RESOLVED_BITMAP_BYTES;
  }

  // Ends a pass: a new header for an index of `count` rows that was written at blobEnd_, and the parked one goes.
  //
  // Closed before the header and opened again for it. The card learns a file's new length with the close, and what is
  // written into the store's first sector goes out before that: a power cut between the two left a header that speaks
  // of more than the file holds, and the whole store was thrown away. It is also what tells that the rows are on the
  // card. Until the new header is there too, the old one stands and the parked index is good.
  bool putHeader(const uint16_t count) {
    if (!file_.close() || !Storage.openFileForUpdate("FNP", path_, file_)) return false;
    const bool written = writeHeader(count, blobEnd_);
    if (!file_.close() || !written) return false;
    if (spilled_) Storage.remove(spillPath().c_str());
    spilled_ = false;
    existing_ = count;
    indexOffset_ = blobEnd_;
    return true;
  }

 public:
  ~Store() { closeIfOpen(); }

  // Reads an existing store's header, or starts an empty one. False means "cannot work with this
  // store" -- the caller leaves the file alone. The index is NOT read: contains() searches it
  // where it lies, which is why the handle is left open here.
  bool open(const std::string& path) {
    path_ = path;
    newRows_.clear();
    spilled_ = false;
    allWritten_ = true;
    // Not exists(), which says no for a card error too: the store would be written anew over the one there.
    const HalStorage::Found found = Storage.lookUp(path.c_str());
    if (found == HalStorage::Found::No) return startAnew();
    if (found == HalStorage::Found::Unknown || !Storage.openFileForRead("FNP", path, file_)) {
      LOG_ERR("FNP", "Card error: the store is left alone");
      return false;
    }
    StoreHeader header;
    // No other pass runs, so a parked index is from one that a restart ended half way, or a full card.
    FsFile parked;
    ParkedIndex parkedIndex = ParkedIndex::Unknown;
    if (readHeader(file_, header)) {
      parkedIndex = header.valid() ? openParkedIndex(path, header.count, parked) : ParkedIndex::None;
    }
    if (parkedIndex == ParkedIndex::Unknown) {
      LOG_ERR("FNP", "Card error: the store is left alone");
      file_.close();
      return false;
    }
    const bool cutOff = parkedIndex == ParkedIndex::Open;
    if (cutOff) parked.close();
    const uint32_t size = file_.size();
    if (!header.valid() || !header.fits(size, cutOff)) {
      LOG_ERR("FNP", "Store is not usable (magic=%08lx version=%u count=%u); starting a new one",
              static_cast<unsigned long>(header.magic), header.version, header.count);
      file_.close();
      Storage.remove(path.c_str());
      return startAnew();
    }
    if (file_.read(resolved_, RESOLVED_BITMAP_BYTES) != static_cast<int>(RESOLVED_BITMAP_BYTES)) {
      file_.close();
      return false;
    }
    onCard_ = true;
    existing_ = header.count;
    indexOffset_ = header.indexOffset;
    blobEnd_ = header.indexOffset;
    if (cutOff) {
      LOG_INF("FNP", "A pass was cut off; putting the index of %u notes back", header.count);
      // Its last row ends the file, whatever the file's length was when the power went: a full card has room for it.
      blobEnd_ = size - header.indexBytes();
      file_.close();
      if (!Storage.openFileForUpdate("FNP", path_, file_)) return false;
      spilled_ = true;
      abandon();
      return !spilled_ && Storage.openFileForRead("FNP", path_, file_);
    }
    return true;
  }

  // Do we already hold this note? Searched on disk against the handle open() left open, so it
  // costs ~log2(count) eight-byte reads and nothing resident.
  bool contains(const uint32_t keyHash) {
    for (const IndexRow& row : newRows_) {
      if (row.keyHash == keyHash) return true;
    }
    if (existing_ == 0 || !file_) return false;
    uint32_t blobOffset = 0;
    return findIndexRow(file_, indexOffset_, existing_, keyHash, blobOffset);
  }

  bool full() const { return static_cast<size_t>(existing_) + newRows_.size() >= FootnotePreviews::MAX_ENTRIES; }
  size_t added() const { return newRows_.size(); }

  static bool inBitmap(const int spineIndex) { return spineIndex >= 0 && spineIndex < RESOLVED_BITMAP_SPINES; }
  bool isResolved(const int spineIndex) const {
    return inBitmap(spineIndex) && (resolved_[spineIndex / 8] & (1u << (spineIndex % 8))) != 0;
  }
  void markResolved(const int spineIndex) {
    if (inBitmap(spineIndex)) resolved_[spineIndex / 8] |= static_cast<uint8_t>(1u << (spineIndex % 8));
  }

  // Patches the bitmap where it lies, touching neither blob nor index. This is the path for a
  // chapter with nothing to add -- no notes, or none outstanding -- which is most chapters in
  // most books (20 of The Anarchy's 40 spines). It used to go the long way through
  // beginAppend()/commit(), rewriting the entire index to flip one bit.
  bool writeBitmapInPlace() {
    if (!onCard_) return false;
    closeIfOpen();
    if (!Storage.openFileForUpdate("FNP", path_, file_)) return false;
    const bool ok =
        file_.seekSet(HEADER_BYTES) && file_.write(resolved_, RESOLVED_BITMAP_BYTES) == RESOLVED_BITMAP_BYTES;
    file_.close();
    return ok;
  }

  // Parks the existing index in the spill file, then opens the store positioned where that index
  // started: the first blob written here lands on top of it, which is safe precisely because the
  // copy that matters is now the spill.
  bool beginAppend() {
    closeIfOpen();
    if (existing_ > 0) {
      FsFile in, out;
      if (!Storage.openFileForRead("FNP", path_, in)) return false;
      if (!Storage.openFileForWrite("FNP", spillPath(), out)) {
        in.close();
        return false;
      }
      const bool copied = in.seekSet(indexOffset_) &&
                          serialization::copyBytes(in, out, static_cast<uint32_t>(existing_) * INDEX_ROW_BYTES);
      in.close();
      if (!out.close() || !copied) {
        LOG_ERR("FNP", "Could not park the index before appending; leaving the store alone");
        Storage.remove(spillPath().c_str());
        return false;
      }
      spilled_ = true;
    }
    const bool opened =
        onCard_ ? Storage.openFileForUpdate("FNP", path_, file_) : Storage.openFileForWrite("FNP", path_, file_);
    if (!opened) {
      if (spilled_) Storage.remove(spillPath().c_str());
      spilled_ = false;
      return false;
    }
    onCard_ = true;
    if (existing_ == 0) {
      // Fresh store: lay down a placeholder header and an empty bitmap, patched by commit().
      allWritten_ = writeHeader(0, 0);
    }
    return file_.seekSet(blobEnd_);
  }

  void addNote(const uint32_t keyHash, const char* text, const size_t len) {
    if (full()) return;
    // Remember it BEFORE writing: a row we cannot record is a blob nothing could ever find, and
    // writing it anyway would push blobEnd_ past bytes the index does not describe.
    if (!newRows_.push({keyHash, blobEnd_})) return;
    const auto length = static_cast<uint16_t>(len);
    allWritten_ = allWritten_ &&
                  file_.write(reinterpret_cast<const uint8_t*>(&length), sizeof(length)) == sizeof(length) &&
                  file_.write(reinterpret_cast<const uint8_t*>(text), len) == len;
    blobEnd_ += static_cast<uint32_t>(sizeof(uint16_t) + len);
  }

  // Merges the parked index with this pass's rows and patches the header. Both sides are sorted,
  // so this is one streaming pass over the spill against one walk of newRows_: the merged index
  // is written straight out, never assembled in memory.
  //
  // False when the card did not take all of it: the store has its old header then and the parked index beside it, and
  // the next open() puts that one back.
  bool commit() {
    std::sort(newRows_.begin(), newRows_.end());
    if (!allWritten_ || !file_.seekSet(blobEnd_)) return false;

    FsFile spill;
    if (spilled_ && !Storage.openFileForRead("FNP", spillPath(), spill)) {
      LOG_ERR("FNP", "Lost the parked index; the store keeps what it had");
      return false;
    }

    uint16_t written = 0;
    size_t next = 0;  // cursor into newRows_
    uint16_t remaining = spilled_ ? existing_ : 0;
    IndexRow old{0, 0};
    bool haveOld = false;
    while (true) {
      if (!haveOld && remaining > 0) {
        uint32_t row[2] = {0, 0};
        if (spill.read(reinterpret_cast<uint8_t*>(row), sizeof(row)) != static_cast<int>(sizeof(row))) {
          spill.close();
          return false;
        }
        old = {row[0], row[1]};
        haveOld = true;
        --remaining;
      }
      const bool haveNew = next < newRows_.size();
      if (!haveOld && !haveNew) break;
      // On a tie the stored row wins. Belt and braces rather than load-bearing: OpenStore filters
      // this pass's targets through contains() before any of this runs, so a key already on disk
      // never reaches newRows_ and the tie cannot currently occur. It costs one comparison and
      // keeps the merge correct on its own terms if that filtering ever moves.
      const bool takeOld = haveOld && (!haveNew || old.keyHash <= newRows_[next].keyHash);
      const IndexRow& row = takeOld ? old : newRows_[next];
      const uint32_t bytes[2] = {row.keyHash, row.blobOffset};
      allWritten_ = allWritten_ && file_.write(reinterpret_cast<const uint8_t*>(bytes), sizeof(bytes)) == sizeof(bytes);
      ++written;
      if (takeOld) {
        haveOld = false;
      } else {
        ++next;
      }
    }
    if (spilled_) spill.close();

    if (!allWritten_ || !putHeader(written)) return false;
    // What this pass wrote is now the store's state, so a second commit -- or an abandon after
    // one -- is a no-op rather than merging the same rows a second time.
    newRows_.clear();
    return true;
  }

  // Drops what THIS pass appended and puts the parked index back, so the store stays exactly as
  // complete as it was. The abandoned blobs are left as an unreferenced gap ahead of the restored
  // index -- deliberately: the file's length has to stay exactly indexOffset + count*8 for open()
  // and Lookup to accept it, and there is no truncate.
  void abandon() {
    newRows_.clear();
    if (!file_) return;
    bool ok = file_.seekSet(blobEnd_);
    if (ok && spilled_) {
      FsFile spill;
      if (Storage.openFileForRead("FNP", spillPath(), spill)) {
        ok = serialization::copyBytes(spill, file_, static_cast<uint32_t>(existing_) * INDEX_ROW_BYTES);
        spill.close();
      } else {
        ok = false;
      }
    }
    if (!ok || !putHeader(existing_)) {
      LOG_ERR("FNP", "Could not put the parked index back; it waits for the next open");
    }
    closeIfOpen();
  }
};

// Sets a spine's bit and writes the store back. Used on the paths that have nothing to append —
// a chapter with no notes, or one whose notes are all stored already — where commit() is just the
// bitmap write plus an unchanged index.
bool markSpineResolved(Store& store, const int spineIndex) {
  if (store.isResolved(spineIndex) || !Store::inBitmap(spineIndex)) {
    return true;
  }
  store.markResolved(spineIndex);
  // The bitmap sits at a fixed offset, so an existing store takes the bit in place -- no index
  // work at all. Only a store that does not exist yet has to be laid down first.
  if (store.writeBitmapInPlace()) {
    return true;
  }
  if (!store.beginAppend()) {
    return false;
  }
  return store.commit();
}

}  // namespace

struct Resolver::State {
  Epub* epub = nullptr;
  int spineIndex = -1;
  std::string banked;
  BuildArena* arena = nullptr;
  uint32_t startMs = 0;
  ResolvePhase phase = ResolvePhase::ScanSpine;

  std::unique_ptr<uint8_t[]> chunk;
  // The live SAX parser's state -- the link scanner's in pass A, a note capturer's in pass B --
  // from a block of the build's arena when it has room (memory audit 2026-09, build inventory:
  // 9 832 B that sat on the heap between extraction and layout, while the arena held ~4 KB).
  // Taken before the parser's document opens, released after it closes: DocStream's own arena
  // block sits above this one. Declared before `doc` so that teardown, which destroys members in
  // reverse order, releases doc's block first and this one after it.
  struct SaxStateBlock {
    BuildArena* arena = nullptr;
    BuildArena::Block block;
    void* take(BuildArena* const a) {
      release();
      if (a == nullptr || !a->valid()) return nullptr;
      block = a->reserveBlock();
      void* state = a->alloc(SaxParser::stateBytes());
      if (state == nullptr) {
        a->release(block);
        return nullptr;
      }
      arena = a;
      return state;
    }
    void release() {
      if (arena != nullptr && block.valid()) arena->release(block);
      arena = nullptr;
    }
    SaxStateBlock() = default;
    SaxStateBlock(const SaxStateBlock&) = delete;
    SaxStateBlock& operator=(const SaxStateBlock&) = delete;
    ~SaxStateBlock() { release(); }
  };
  SaxStateBlock saxState;
  // Declared before `doc`: members destroy in reverse order and the reader inside DocStream
  // holds a handle (and possibly an arena block) that must go first.
  std::unique_ptr<ZipFile> zip;
  DocStream doc;
  bool docOpen = false;

  NoThrowArray<Target> targets;
  std::unique_ptr<LinkScanner> scanner;

  Store store;
  bool appending = false;  // beginAppend() succeeded; teardown must roll the store back
  NoThrowArray<Target> missing;
  NoThrowArray<uint16_t> noteSpines;
  size_t noteCursor = 0;
  bool noteFileMissing = false;  // one of them is not in the archive
  NoThrowArray<uint32_t> wanted;
  std::unique_ptr<NoteCapturer> capturer;

  // Rolls back a half-finished append so the store stays exactly as complete as it was. Safe to
  // call repeatedly, and called from the destructor: a resolve preempted mid-way (the reader
  // turned a page and Background-B handed its buffer back) must leave nothing behind.
  void rollBack() {
    if (appending) {
      appending = false;
      store.abandon();
    }
  }
};

Resolver::Resolver() = default;
Resolver::~Resolver() {
  if (state_) state_->rollBack();
}

bool Resolver::begin(Epub& epub, const int spineIndex, const std::string& bankedHtmlPath, BuildArena* arena) {
  state_ = makeUniqueNoThrow<State>();
  if (!state_) {
    LOG_ERR("FNP", "OOM: cannot allocate the resolver");
    return false;
  }
  State& st = *state_;
  st.epub = &epub;
  st.spineIndex = spineIndex;
  st.banked = bankedHtmlPath;
  st.arena = arena;
  st.startMs = millis();

  // Already done, in this session or an earlier one: no scan, no parser, no file reads beyond
  // one 13-byte peek. Without this every rebuild of a spine — a font change, a variant miss —
  // re-scanned the whole document with a 9.2 KB parser only to learn that nothing was missing.
  if (spineResolved(epub.getCachePath(), spineIndex)) {
    st.phase = ResolvePhase::Finished;
    return true;
  }

  st.chunk = makeUniqueNoThrow<uint8_t[]>(STREAM_CHUNK_BYTES);
  if (!st.chunk || !st.targets.reserve(16)) {
    LOG_ERR("FNP", "OOM: cannot allocate the resolver's scan buffers");
    return false;
  }
  // Reuse the book's cached central-directory details: without this every pass re-scans for the
  // EOCD record, a 4 KB contiguous allocation before a single byte is read. Spines served from
  // banked XHTML never touch the ZIP at all.
  st.zip = makeUniqueNoThrow<ZipFile>(epub.getPath());
  if (!st.zip) {
    LOG_ERR("FNP", "OOM: cannot allocate the archive reader");
    return false;
  }
  epub.primeZip(*st.zip);
  return true;
}

Resolver::Step Resolver::step() {
  if (!state_) {
    return Step::Failed;
  }
  State& st = *state_;
  const auto fail = [&st](const char* what) {
    LOG_ERR("FNP", "%s (spine=%d)", what, st.spineIndex);
    // Parsers first (their state may live in saxState's block), then the document (its block sits
    // above saxState's), then saxState.
    st.scanner.reset();
    st.capturer.reset();
    st.doc.close();
    st.saxState.release();
    st.rollBack();
    st.phase = ResolvePhase::Failed;
    return Step::Failed;
  };

  switch (st.phase) {
    case ResolvePhase::Finished:
      return Step::Done;
    case ResolvePhase::Failed:
      return Step::Failed;

    case ResolvePhase::ScanSpine: {
      if (!st.docOpen) {
        st.scanner = makeUniqueNoThrow<LinkScanner>(*st.epub, st.spineIndex, st.targets);
        if (st.scanner) {
          if (void* state = st.saxState.take(st.arena)) st.scanner->useExternalState(state, SaxParser::stateBytes());
        }
        if (!st.scanner || !st.scanner->setup()) {
          return fail("Link scanner setup failed");
        }
        if (!st.doc.open(*st.epub, *st.zip, st.spineIndex, st.banked, /*bankIt=*/false, st.arena)) {
          return fail("Could not read the spine for its link scan");
        }
        st.docOpen = true;
        return Step::More;
      }
      bool done = false;
      const int n = st.doc.next(st.chunk.get(), STREAM_CHUNK_BYTES, &done);
      if (n < 0) {
        return fail("Read error during the link scan");
      }
      // A short feed means malformed markup: keep the partial results, exactly as the section
      // parser does, and stop reading this document.
      if (n > 0 && !st.scanner->feed(st.chunk.get(), static_cast<size_t>(n))) {
        done = true;
      }
      if (!done) {
        return Step::More;
      }
      st.scanner->finalize();
      const bool oom = st.scanner->outOfMemory();
      st.scanner.reset();
      st.doc.close();
      st.docOpen = false;
      st.saxState.release();
      if (oom) {
        return fail("OOM growing the target list");
      }
      st.phase = ResolvePhase::OpenStore;
      return Step::More;
    }

    case ResolvePhase::OpenStore: {
      if (!st.store.open(st.epub->getCachePath() + CACHE_FILENAME)) {
        return fail("Could not open the preview store");
      }
      // A chapter with no notes still gets its bit, and that matters: the bit means "scanned,
      // nothing outstanding", not "has notes". Background-B reads it to size the gates it puts
      // in front of a build, and a book without footnotes must not look permanently unresolved.
      // The same is true of a chapter whose every target another chapter already stored.
      if (!st.missing.reserve(st.targets.size() > 0 ? st.targets.size() : 1)) {
        return fail("OOM sizing the missing-target list");
      }
      for (const Target& t : st.targets) {
        if (!st.store.contains(t.keyHash)) st.missing.push(t);
      }
      if (st.missing.size() == 0) {
        LOG_DBG("FNP", "Spine %d: %u note targets, all already resolved", st.spineIndex,
                static_cast<uint32_t>(st.targets.size()));
        st.phase = ResolvePhase::Commit;
        return Step::More;
      }
      if (st.store.full()) {
        // Not a failure: the book is simply larger than the budget. No bit either — the targets
        // really are outstanding, so a later pass with room should still try.
        LOG_ERR("FNP", "Preview store is at its %u-entry cap; spine %d keeps plain markers",
                static_cast<uint32_t>(MAX_ENTRIES), st.spineIndex);
        st.phase = ResolvePhase::Finished;
        return Step::Done;
      }
      st.phase = ResolvePhase::PlanNotes;
      return Step::More;
    }

    case ResolvePhase::PlanNotes: {
      if (!st.noteSpines.reserve(st.missing.size())) {
        return fail("OOM planning the note documents");
      }
      for (const Target& t : st.missing) {
        if (std::find(st.noteSpines.begin(), st.noteSpines.end(), t.spineIndex) == st.noteSpines.end()) {
          st.noteSpines.push(t.spineIndex);
        }
      }
      if (!st.store.beginAppend()) {
        return fail("Could not open the preview store for append");
      }
      st.appending = true;
      st.phase = ResolvePhase::OpenNote;
      return Step::More;
    }

    case ResolvePhase::OpenNote: {
      if (st.noteCursor >= st.noteSpines.size()) {
        st.phase = ResolvePhase::Commit;
        return Step::More;
      }
      const uint16_t noteSpine = st.noteSpines[st.noteCursor];
      st.wanted.clear();
      if (!st.wanted.reserve(st.missing.size())) {
        return fail("OOM listing the anchors wanted from one note document");
      }
      for (const Target& t : st.missing) {
        if (t.spineIndex == noteSpine) st.wanted.push(t.keyHash);
      }
      st.capturer = makeUniqueNoThrow<NoteCapturer>(
          noteSpine, st.wanted,
          [](void* ctx, const uint32_t keyHash, const char* text, const size_t len) {
            static_cast<Store*>(ctx)->addNote(keyHash, text, len);
          },
          &st.store);
      if (st.capturer) {
        if (void* state = st.saxState.take(st.arena)) st.capturer->useExternalState(state, SaxParser::stateBytes());
      }
      if (!st.capturer || !st.capturer->setup()) {
        return fail("Note capturer setup failed");
      }
      // A note document the reader has already visited is banked like any other spine; one that
      // has not is streamed from the ZIP and banked on the way past, so the next chapter that
      // points into it pays an SD read instead of an inflate.
      if (!st.doc.open(*st.epub, *st.zip, noteSpine, {}, /*bankIt=*/true, st.arena)) {
        size_t size = 0;
        if (!st.epub->getSpineItemInflatedSize(noteSpine, &size) || size > 0) {
          return fail("Could not read a note document");
        }
        // The book lists the file, and its archive has none. Trying again would not bring it, so this is no failure:
        // the notes of the other files are kept, and these keep their plain markers.
        LOG_INF("FNP", "Spine %u is not in the archive; its notes keep plain markers",
                static_cast<unsigned>(noteSpine));
        st.capturer.reset();
        st.saxState.release();
        st.noteFileMissing = true;
        st.noteCursor++;
        return Step::More;
      }
      st.docOpen = true;
      st.phase = ResolvePhase::CaptureNote;
      return Step::More;
    }

    case ResolvePhase::CaptureNote: {
      bool done = false;
      const int n = st.doc.next(st.chunk.get(), STREAM_CHUNK_BYTES, &done);
      if (n < 0) {
        return fail("Read error inside a note document");
      }
      if (n > 0 && !st.capturer->feed(st.chunk.get(), static_cast<size_t>(n))) {
        done = true;
      }
      if (!done) {
        return Step::More;
      }
      st.capturer->finalize();
      st.capturer.reset();
      st.doc.close();
      st.docOpen = false;
      st.saxState.release();
      st.noteCursor++;
      st.phase = ResolvePhase::OpenNote;
      return Step::More;
    }

    case ResolvePhase::Commit: {
      const size_t added = st.store.added();
      if (st.appending) {
        st.appending = false;  // commit() consumes the append; nothing left to roll back
        // Without its bit, as with a full store, where a note file is missing: a later layout looks again.
        if (!st.noteFileMissing) st.store.markResolved(st.spineIndex);
        if (!st.store.commit()) {
          return fail("Could not write the preview store");
        }
      } else if (!markSpineResolved(st.store, st.spineIndex)) {
        // Nothing was appended, so the store is not open: markSpineResolved does its own
        // beginAppend/commit, and it must see the bit still unset — hence no markResolved here.
        return fail("Could not write the preview store");
      }
      st.epub->adoptZipDetails(*st.zip);
      if (added > 0) {
        LOG_INF("FNP", "Spine %d: resolved %u of %u note targets from %u document(s) in %lums", st.spineIndex,
                static_cast<uint32_t>(added), static_cast<uint32_t>(st.missing.size()),
                static_cast<uint32_t>(st.noteSpines.size()), millis() - st.startMs);
      }
      st.phase = ResolvePhase::Finished;
      return Step::Done;
    }
  }
  return Step::Failed;
}

bool resolveSpine(Epub& epub, const int spineIndex, const std::string& bankedHtmlPath) {
  Resolver resolver;
  if (!resolver.begin(epub, spineIndex, bankedHtmlPath)) {
    return false;
  }
  Resolver::Step step = Resolver::Step::More;
  while (step == Resolver::Step::More) {
    step = resolver.step();
  }
  return step == Resolver::Step::Done;
}

bool captureNote(Epub& epub, const int fromSpineIndex, const char* href, std::string& outMarkup, BuildArena* arena) {
  outMarkup.clear();
  const char* hash = href ? strchr(href, '#') : nullptr;
  if (!hash || hash[1] == '\0' || strlen(hash + 1) > MAX_HREF_BYTES) return false;
  const int targetSpine = epub.resolveLinkToSpineIndex(href, fromSpineIndex);
  if (targetSpine < 0) return false;
  const unsigned long startMs = millis();

  NoThrowArray<uint32_t> wanted;
  if (!wanted.push(makeKeyHash(targetSpine, hash + 1))) {
    LOG_ERR("FNP", "OOM: cannot start a note capture");
    return false;
  }
  // Declared before the stream: the reader inside DocStream holds the archive, so it has to go first. The markup and
  // the read chunk share one block.
  auto zip = makeUniqueNoThrow<ZipFile>(epub.getPath());
  auto block = makeUniqueNoThrow<uint8_t[]>(MAX_NOTE_MARKUP_BYTES + 1 + STREAM_CHUNK_BYTES);
  if (!zip || !block) {
    LOG_ERR("FNP", "OOM: cannot allocate a note capture's buffers");
    return false;
  }
  char* const markup = reinterpret_cast<char*>(block.get());
  uint8_t* const chunk = block.get() + MAX_NOTE_MARKUP_BYTES + 1;
  epub.primeZip(*zip);

  // The capturer writes the note into `markup` and only says here how long it came out; it is copied once, after.
  size_t capturedLen = 0;
  auto capturer = makeUniqueNoThrow<NoteCapturer>(
      targetSpine, wanted, [](void* ctx, uint32_t, const char*, const size_t len) { *static_cast<size_t*>(ctx) = len; },
      &capturedLen, markup, MAX_NOTE_MARKUP_BYTES);
  if (!capturer || !capturer->setup()) {
    LOG_ERR("FNP", "Note capture: no parser");
    return false;
  }
  DocStream doc;
  // Not banked: the read stops at the note's end, and a part-written bank would only fail its size test later.
  if (!doc.open(epub, *zip, targetSpine, {}, /*bankIt=*/false, arena)) {
    LOG_ERR("FNP", "Note capture: could not read spine %d", targetSpine);
    return false;
  }
  bool done = false;
  // Only as far as the note: one near the top of a long notes document costs a chunk or two.
  while (!done && capturedLen == 0) {
    const int n = doc.next(chunk, STREAM_CHUNK_BYTES, &done);
    if (n < 0) {
      LOG_ERR("FNP", "Note capture: read error in spine %d", targetSpine);
      return false;
    }
    // Malformed markup mid-stream ends the read; what was captured before it stands, as in a resolve.
    if (n > 0 && !capturer->feed(chunk, static_cast<size_t>(n))) break;
  }
  // A note that runs to the end of its document closes there.
  if (capturedLen == 0) capturer->finalize();
  doc.close();
  epub.adoptZipDetails(*zip);
  // At most MAX_NOTE_MARKUP_BYTES, so one block for the copy is all it takes.
  if (capturedLen == 0 || !heapHasBlockFor(capturedLen + 1)) {
    LOG_DBG("FNP", "Note capture: nothing at %s (spine %d)", href, targetSpine);
    return false;
  }
  outMarkup.assign(markup, capturedLen);
  LOG_DBG("FNP", "Captured the note at %s: %u bytes from spine %d in %lums", href,
          static_cast<unsigned>(outMarkup.size()), targetSpine, millis() - startMs);
  return true;
}

bool Lookup::open(const std::string& bookCachePath, const Epub* epub, const int currentSpineIndex) {
  entryCount_ = 0;
  if (parkedIndex_) parkedIndex_.close();
  epub_ = epub;
  currentSpineIndex_ = currentSpineIndex;
  const std::string path = bookCachePath + CACHE_FILENAME;
  if (!Storage.openFileForRead("FNP", path, file_)) {
    unreadable_ = Storage.lookUp(path.c_str()) != HalStorage::Found::No;
    return false;
  }
  StoreHeader header;
  unreadable_ = !readHeader(file_, header);
  // In the middle of a pass, or after one that was cut off, the index is the parked one.
  bool parked = false;
  if (!unreadable_ && header.valid()) {
    const ParkedIndex index = openParkedIndex(path, header.count, parkedIndex_);
    parked = index == ParkedIndex::Open;
    unreadable_ = index == ParkedIndex::Unknown;
  }
  if (unreadable_) {
    LOG_ERR("FNP", "Card error at footnotes.bin; previews skipped");
    file_.close();
    return false;
  }
  if (!header.valid() || !header.fits(file_.size(), parked)) {
    LOG_ERR("FNP", "Invalid footnotes.bin (magic=%08lx version=%u count=%u); previews skipped",
            static_cast<unsigned long>(header.magic), header.version, header.count);
    file_.close();
    if (parked) parkedIndex_.close();
    return false;
  }
  if (header.count == 0) {
    file_.close();
    return false;  // valid-but-empty: nothing to look up, keep the parser fast path off
  }
  // No allocation: find() searches the index where it lies.
  indexOffset_ = header.indexOffset;
  entryCount_ = header.count;
  lastPathLen_ = 0;  // the memo below is keyed within one open store
  lastPathSpine_ = -1;
  return true;
}

int Lookup::resolveTargetSpine(const char* href, const size_t pathLen) {
  // Every caller in a chapter points at the same one or two note documents -- the whole point of
  // a rearnotes file -- so the same path is resolved over and over. Epub::resolveHrefToSpineIndex
  // answers it by walking the ENTIRE spine and reading each entry out of book.bin (two seeks, two
  // reads and a std::string per item), which is why the repetition is worth avoiding rather than
  // merely inelegant: a chapter of a heavily annotated history with 162 callers over a 40-item
  // spine spent ~6,500 book.bin entry reads and ~13,000 short-lived string allocations on one
  // question with one answer. That runs inside the section build, where the heap is at its
  // tightest, and again on the loop task every time the footnote list is opened.
  //
  // One slot is enough for that access pattern, and it is a fixed buffer rather than a
  // std::string so the saving does not itself land on the heap. A path too long to memo (or an
  // empty one, which cannot occur for a href with a '#' after position 0) simply resolves the
  // long way, as before.
  const bool memoable = pathLen > 0 && pathLen < sizeof(lastPath_);
  if (memoable && lastPathLen_ == pathLen && memcmp(lastPath_, href, pathLen) == 0) {
    return lastPathSpine_;
  }
  // Relative to the chapter the lookup serves, which holds the link; the memo is per open store, so per chapter.
  const int spine = epub_->resolveLinkToSpineIndex(href, currentSpineIndex_);
  if (memoable) {
    memcpy(lastPath_, href, pathLen);
    lastPathLen_ = pathLen;
    lastPathSpine_ = spine;
  }
  return spine;
}

bool Lookup::find(const char* href, std::string& outText) {
  const uint32_t place = locate(href);
  return place != NO_TEXT && readTextAt(file_, place, outText);
}

uint32_t Lookup::locate(const char* href) {
  if (entryCount_ == 0 || !href) return NO_TEXT;
  const char* hash = strchr(href, '#');
  if (!hash || hash[1] == '\0') return NO_TEXT;
  int targetSpine = currentSpineIndex_;
  if (href[0] != '#') {
    if (!epub_) return NO_TEXT;
    targetSpine = resolveTargetSpine(href, static_cast<size_t>(hash - href));
    if (targetSpine < 0) return NO_TEXT;
  }
  const uint32_t keyHash = makeKeyHash(targetSpine, hash + 1);

  // Searched where it lies, by the same helper the Store uses to ask whether it already holds a
  // note -- one implementation of the format for both sides.
  uint32_t blobOffset = NO_TEXT;
  const bool found = parkedIndex_ ? findIndexRow(parkedIndex_, 0, entryCount_, keyHash, blobOffset)
                                  : findIndexRow(file_, indexOffset_, entryCount_, keyHash, blobOffset);
  return found ? blobOffset : NO_TEXT;
}

bool TextReader::read(const uint32_t place, std::string& outText) {
  if (place == NO_TEXT) return false;
  if (!opened_) {
    opened_ = true;
    if (!Storage.openFileForRead("FNP", path_, file_)) LOG_ERR("FNP", "No note texts: %s does not open", path_.c_str());
  }
  return file_ && readTextAt(file_, place, outText);
}

}  // namespace FootnotePreviews
