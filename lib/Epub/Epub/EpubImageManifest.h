#pragma once

#include <HalStorage.h>
#include <ZipFile.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

class BuildArena;        // lib/Memory — optional ring storage for the deferred walk
struct ImageDimensions;  // converters/ImageToFramebufferDecoder.h — by reference only, kept out of this header

// Incremental, persisted image-dimension cache. The book is NOT scanned up front: the
// manifest starts from whatever images.bin holds (possibly empty) and grows one image at a
// time via resolve() as section indexing first encounters each image. Each image's header is
// therefore read at most once in the book's lifetime. (Eagerly building the whole thing cost
// tens of seconds and shredded the heap on image-heavy books — see git history.)
//
// Sized for any number of images: nothing in memory grows with them.
//   - a resolved image is a 12-byte record (64-bit FNV-1a of its normalised entry path, width,
//     height) in images.bin on the card, sorted by the hash, and is looked up there. All of them
//     used to be held in one block while the book was open, 12 KB for 1,000 images.
//   - the images resolved since images.bin was last written wait in memory for the time of a
//     build, kAddedRecords at most: then, and at the build's end, they are merged into it. Where
//     the heap or the card refuses that, the image is still answered for this build, it just is
//     not remembered.
//   - an image whose header lies beyond the probe window (Photoshop-style exports: 10-29 KB of
//     Exif/IPTC/XMP/ICC before SOF) waits in images.pending on the card -- key + ZIP stat, 22 B
//     each, unbounded -- for the streaming walk. That queue survives a reboot, which is exactly
//     when a fresh heap makes the walk possible. It used to be an in-memory queue of 16; past
//     that, images were laid out as alt text with no retry.
class EpubImageManifest {
 public:
  // v5: fixed-size hashed records (see above) and the on-disk pending queue. Bumping invalidates
  // older caches, which then refill incrementally. (v4 dropped unused per-entry fields.)
  static constexpr uint8_t VERSION = 5;

  // Takes up the images.bin in cachePath. A missing (or stale-version) file is NOT an
  // error: it yields an empty but loaded manifest that resolve() fills incrementally.
  // Always remembers cachePath for later persistIfDirty().
  bool load(const std::string& cachePath);

  bool isLoaded() const { return loaded_; }

  // Outcome of resolve(): Resolved (out set), Unreadable (missing entry, unknown format, corrupt
  // header — alt text for good), or Deferred (a valid JPEG whose SOF lies beyond the header probe
  // window; queued for the streaming walk -- resolveDeferredNow / resolvePending -- or, with nothing queued, a card
  // that failed: the chapter is not final with the alt text in the image's place).
  enum class Resolve : uint8_t { Resolved, Unreadable, Deferred };
  // Look up an image's dimensions, resolving + caching them on a miss. On a miss reads just
  // the image header (by central-directory offset) from epubPath. epubEntryPath must be the
  // normalised path (matches find()'s key).
  // `scratch`: the section build's lent arena. When given, the 4 KB probe window and the probe's
  // inflate ring come from a block in it, released before returning, instead of the heap.
  Resolve resolve(const std::string& epubPath, const std::string& epubEntryPath, ImageDimensions& out,
                  BuildArena* scratch = nullptr);
  // resolve() == Resolved.
  bool ensureResolved(const std::string& epubPath, const std::string& epubEntryPath, ImageDimensions& out);

  // True when at least one image is queued for the walk.
  bool hasPending() const { return pendingLive_ > 0; }

  // The walk of a deferred image runs in stages: first over the entry's leading kWalkStageBytes
  // (a ring of that size -- a deflate back-reference never reaches further back than the bytes
  // produced, so a capped read needs only a capped ring), then, only if the header continues past
  // that, over the whole entry (ring ≤ 32 KB). SOF sits within the first stage for every
  // Photoshop-style export measured (9.7-18.4 KB in, "Strange Pictures"), so the 32 KB ring the
  // walk used to demand outright -- the block an X3 reader heap never holds mid-parse -- is
  // now the exception. A stored entry has no ring at all.
  static constexpr size_t kWalkStageBytes = 16 * 1024;
  // What the walk's largest stage takes from a build arena: the whole-entry ring (32 KB at most), the read chunk and
  // the alignment padding, 33,312 B, rounded up. On a C3-sized lent region a laid-out line's TextBlock object goes into
  // the page block only while this much stays free after it; and while the page's objects there hold room their line
  // bytes have not given back, line bytes that would leave less than this free go to the heap and give it back
  // (ChapterHtmlSlimParser::lineObjectKeepFree, TextBlock::ArenaRoom, memory-and-parsing 9b); a grid row whose block is
  // released takes its share of that count with it. So on a page whose blocks only grow or are released that way, its
  // lines take more of the region than they did before the objects went there only while this much stays free: an
  // image later on the page finds its stage wherever it did then. ArenaRoom names the one exception, a heap that
  // refuses the bytes being given back.
  static constexpr size_t kWalkArenaReserve = 34 * 1024;
  // Heap the cheapest stage of a deferred image's walk takes (read chunk + ring). 0 when the image
  // is not pending. Lets the parser gate the walk on what it will actually allocate.
  size_t deferredWalkBytes(const std::string& epubEntryPath) const;
  enum class Walk : uint8_t {
    Resolved,    // recorded like a probe-window hit
    NeedsHeap,   // a stage's ring did not fit `heapBudget` (or its allocation failed): retry later
    Unreadable,  // the entry ends with no SOF: no walk can do better
  };
  // Walk one deferred image now, mid-parse. Ring storage comes from `arena` when it has room for
  // the stage (a borrowed build's lent region, idle by ~25 KB during the layout -- memory audit
  // 2026-09, run 12: with the heap alone, every image of a chapter was deferred to the build's end
  // and the whole chapter laid out twice), else from the heap, where every stage must fit
  // `heapBudget` (contiguous bytes the caller can spare). On Resolved the entry is recorded and
  // no longer pending.
  Walk resolveDeferredNow(const std::string& epubPath, const std::string& epubEntryPath, ImageDimensions& out,
                          size_t heapBudget, BuildArena* arena = nullptr);
  // Walk every queued image through the streaming header reader and record what it finds.
  // Returns how many were resolved. Meant for a build's end, with the build's now-idle arena
  // (the borrowed secondary framebuffer) as ring storage when the caller has one — on the C3 the
  // heap alone rarely holds a full ring while reading. An image whose walk was short of memory
  // stays queued (hasPending) for a caller with a bigger region, and so does one that could not be kept; an unreadable
  // one is dropped.
  // epubPath: the book the queue belongs to, needed when no resolve() has bound one yet (a
  // manifest reloaded from the card); empty keeps the one already open.
  size_t resolvePending(BuildArena* walkArena = nullptr, const std::string& epubPath = std::string());

  // False when the entry is not (yet) in the manifest.
  bool find(const std::string& epubEntryPath, ImageDimensions& out);
  size_t entryCount() const { return static_cast<size_t>(storedCount_) + addedCount_; }

  // Merge the entries added since the last persist into images.bin. Cheap no-op without any.
  // Also releases the files kept open (see closeHandles): callers invoke this at
  // each build's end, which is also when the run of resolves is finished.
  // `scratch`: an idle arena for the merge's buffers.
  void persistIfDirty(BuildArena* scratch = nullptr);

  // Persist, then give back every heap block the manifest holds (the added records, the kept
  // files) and mark it unloaded; Epub::loadImageManifest() takes images.bin up again.
  // The pending queue lives on the card and is untouched. No build may hold the manifest across
  // this call.
  void releaseMemory();

 private:
  struct Record {
    uint32_t keyLo;
    uint32_t keyHi;
    int16_t width;
    int16_t height;
  };
  static uint64_t keyFor(const std::string& epubEntryPath);
  static uint64_t keyOf(const Record& r) { return (static_cast<uint64_t>(r.keyHi) << 32) | r.keyLo; }

  // What images.pending holds per image: the key and the central-directory stat, so the walk
  // skips the rescan.
  struct PendingImage {
    uint64_t key;
    ZipFile::FileStatSlim stat;
  };
  static constexpr size_t kPendingRecordBytes = 8 + 2 + 4 + 4 + 4;

  // Close the SD descriptors that resolve() keeps open across a build's images. Run from
  // persistIfDirty() whatever there is to write, so a build that resolved nothing new (or only
  // failed lookups) still releases them.
  void closeHandles();

  // images.bin: how many records it holds, sorted by key, and the file while a build looks up in it.
  uint16_t storedCount_ = 0;
  FsFile stored_;
  // The records it does not hold yet, sorted by key as well: 1.5 KB from a build's first new image to its end, or a
  // quarter of that where the heap has no such block. Every merge writes all of images.bin, so few of them make many
  // new images slow in a book that knows thousands.
  static constexpr uint16_t kAddedRecords = 128;
  static constexpr uint16_t kFewAddedRecords = 32;
  std::unique_ptr<Record[]> added_;
  uint16_t addedRoom_ = 0;
  uint16_t addedCount_ = 0;
  bool mergeRefused_ = false;  // in this build; its end tries once more
  // The records found there last, for as long as a build runs: a sign set as a picture comes hundreds of times in a
  // chapter, and each time is asked for.
  static constexpr uint8_t kRecentRecords = 32;
  std::unique_ptr<Record[]> recent_;
  uint8_t recentCount_ = 0;
  uint8_t recentNext_ = 0;  // the one replaced next, the oldest
  std::string cachePath_;
  bool loaded_ = false;
  // Queued images not yet resolved. A record resolved inline (resolveDeferredNow) stays in the
  // file as a dead entry until resolvePending() next compacts it; this count excludes it, but for
  // one that a power cut left before that.
  uint16_t pendingLive_ = 0;

  std::string pendingPath() const;
  // Records the dimensions under the key; false when they could not be kept (the caller
  // still has the dimensions -- the image is answered, just not remembered).
  bool insertEntry(uint64_t key, const ImageDimensions& dims, BuildArena* scratch);
  // `cardError`: none was found, and there may be one, which the card did not give.
  std::optional<Record> findRecord(uint64_t key, bool& cardError);
  void keepRecent(const Record& record);
  std::optional<Record> findStored(uint64_t key, bool& cardError);
  std::optional<Record> searchStored(uint64_t key, bool& cardError);
  // Writes images.bin anew with the added records in it. They stay in memory where that fails, and images.bin is as it
  // was.
  bool mergeAdded(BuildArena* scratch);

  bool openResolveZip(const std::string& epubPath);
  // Queue the image for the walk (no-op if already queued) and report Deferred.
  Resolve deferFor(uint64_t key, const ZipFile::FileStatSlim& stat);
  bool findPending(uint64_t key, ZipFile::FileStatSlim* stat) const;
  // Read chunk + ring for one stage: `outputCap` bytes of the entry, 0 = all of it.
  static size_t walkBytesFor(const ZipFile::FileStatSlim& stat, size_t outputCap);
  // Stream the entry's header through an inflate ring until SOF, stage by stage (see
  // kWalkStageBytes). Each stage's ring is held only for that stage: a scoped block of `arena`
  // when one is given and can host it, else the heap when the stage fits `heapBudget` (0 = no
  // limit). NeedsHeap when neither could host a stage the walk still needed.
  Walk walkEntry(const ZipFile::FileStatSlim& stat, ImageDimensions& dims, BuildArena* arena, size_t heapBudget);

  // One ZipFile reused across resolve() misses (see the .cpp). ZipFile caches the EOCD
  // details and a sequential central-directory cursor in its members, so consecutive image
  // lookups resume the scan instead of re-reading the whole central directory each time.
  std::unique_ptr<ZipFile> resolveZip_;
  std::string resolveEpubPath_;
};
