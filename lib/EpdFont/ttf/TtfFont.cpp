#include "TtfFont.h"

#include <GlyphKey.h>
#include <Logging.h>
#include <Memory.h>
#include <OtFace.h>
#include <OtFilterWriter.h>
#include <Utf8.h>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>

#include "TtfShaping.h"

using glyphstore::kIdentityBytes;
using Commit = FlashGlyphStore::Commit;
using Lookup = FlashGlyphStore::Lookup;
using OpenResult = FlashGlyphStore::OpenResult;

namespace {

TtfFont::Hooks hooks;

// TtfFontSet::storeEvents(): written under RenderLock, read from any task.
std::atomic<uint32_t> storeFills{0};
std::atomic<uint32_t> storeWipes{0};
std::atomic<uint32_t> lastWipeMs{0};
std::atomic<uint32_t> storeRooms{0};
std::atomic<uint32_t> storeRebuilds{0};
std::atomic<uint32_t> storeDropped{0};
std::atomic<uint32_t> lastRoomMs{0};
std::atomic<uint32_t> lastInstallMs{0};

// What a default-ignorable codepoint draws as: no advance and no ink, as the converter makes them (spec 8.1).
const EpdGlyph kIgnorable{};

constexpr uint32_t kCopyBytes = 4096;  // install: one SD read and one flash write per chunk
constexpr uint8_t kMaxFailuresLogged = 16;
// An accent family is copied whole (flash mode) only while the log keeps this much, about 5,000 Latin glyphs: an
// accent draws a few headings and words, the log every glyph of the books read until a wipe.
constexpr uint32_t kAccentFlashLogBytes = 8 * glyphstore::kPageBytes;

// What an install holds while it runs: the copy buffer, the SD-mode block being planned or copied, every style block's
// header record and CPac room, and the shaping face a block's CPac is written from (120 B on the C3, 224 on the host).
// Freed when it ends; on the heap, as its buffer alone is 4 KB.
struct InstallWork {
  uint8_t buffer[kCopyBytes];
  ttf::SdBlock block;
  glyphstore::StyleInfo info[glyphstore::kMaxStyles];
  uint32_t cpacBytes[glyphstore::kMaxStyles];  // each file's CPac room (ttf::filterTableBytes()), counted once
  ot::Face face;
};

// Where a style block's CPac goes: `at` bytes in, `bytes` long (0: none). The block's tables lie in its first `tables`
// bytes: the file in flash mode; in SD mode the directory and the tables before the room, its CPac record past them.
struct CpacRoom {
  uint32_t at = 0;
  uint32_t bytes = 0;
  uint32_t tables = 0;
};

// Makes `face` over the tables of a block mapped at `mapped`, its first `tables` bytes, without their CPac and CPpl
// records: the face whose lookups the block's CPac filters. No lookups when the tables cannot be read.
void faceOver(const uint8_t* mapped, const uint32_t tables, ot::Face* face) {
  *face = ot::Face{};
  ot::FaceTables found;
  if (!ot::tablesFromSfnt(mapped, tables, &found)) return;
  found[ot::FaceTables::CPAC] = ot::Table();
  found[ot::FaceTables::CPPL] = ot::Table();
  if (!face->init(found)) *face = ot::Face{};
}

// The CPac an install writes into a block's room: the writer's table when it fits the room the probe reserved, else
// none. The probe counts the subtables lookups declare, the writer what Face::lookup() reads, so a crafted font (an
// Extension lookup mixing types, a second GSUB or GPOS record) can want more than its room, or a room of 0 where the
// writer would write. Only a whole table is written: without one the room reads erased, which ot::Face's check of the
// CPac refuses (its version reads 0xFFFF), and the face shapes on filters it computes.
uint32_t fittingTable(const ot::FilterTableWriter& writer, const uint32_t room) {
  return writer.bytes() > 0 && writer.bytes() <= room ? writer.bytes() : 0;
}

// The largest native size whose glyphs all fit EpdGlyphRef's int8 top and left, by the face's bounding box: the
// pixel size is rounded, and a glyph's edges round outwards, so a pixel is kept in hand.
uint8_t nativeCeilingPx(const ttf::Face& face) {
  uint32_t px = TtfFont::kMaxNativePx;
  if (face.unitsPerEm == 0) return static_cast<uint8_t>(px);
  if (face.yMax > 0) px = std::min<uint32_t>(px, INT8_MAX * static_cast<uint32_t>(face.unitsPerEm) / face.yMax - 1);
  if (face.xMin < 0) {
    px = std::min<uint32_t>(px, -INT8_MIN * static_cast<uint32_t>(face.unitsPerEm) / -face.xMin - 1);
  }
  return static_cast<uint8_t>(px);
}

// Whether the stem fitter is built in (TtfStemFit.h); then, its gate by size.
constexpr bool fitsStems() { return ttf::kStemFitVersion != 0; }
bool fitsStems(const uint32_t ppem26_6) { return fitsStems() && ppem26_6 <= ttf::kStemFitMaxPpem26_6; }
// Whose rules fit the glyph of `codepoint` (design 2.13): a shaped run's glyph, keyed by glyph ID, the face's shaped
// script's.
ttf::FitScript fitScriptFor(const uint32_t codepoint) {
  return glyph_key::is(codepoint) ? ttf::FitScript::Shaped : ttf::fitScriptOf(codepoint);
}

// Whether the Font Weight leaves the advance of `codepoint`'s glyph as the font has it: a shaped run's glyph, whose
// advance the shaper reads from the font; a CJK character, which fills its em (a wider one would cost a full line a
// character); and the punctuation and symbols that a CJK font draws in an em of their own (quotes, dashes, ①).
bool keepsAdvance(const uint32_t codepoint, const uint16_t advance12_4, const uint32_t ppem26_6) {
  if (glyph_key::is(codepoint) || utf8IsCjkBreakable(codepoint)) return true;
  const int32_t less = static_cast<int32_t>(ppem26_6) - 4 * static_cast<int32_t>(advance12_4);
  return codepoint >= 0x2000 && less >= -4 && less <= 4;
}

// EpdGlyphRef carries left and top as int8 (spec 8.1): a glyph reaching further from the pen cannot be placed.
ttf::Status placeable(const ttf::Status loaded, const EpdGlyph& metrics) {
  if (loaded != ttf::Status::Ok) return loaded;
  const bool fits =
      metrics.left >= INT8_MIN && metrics.left <= INT8_MAX && metrics.top >= INT8_MIN && metrics.top <= INT8_MAX;
  return fits ? loaded : ttf::Status::Unsupported;
}

void checkLock() {
  static bool logged = false;
  if (hooks.renderLockHeld && !logged && !hooks.renderLockHeld()) {
    logged = true;
    LOG_ERR("TTF", "glyph rendered without RenderLock (spec 3.4)");
  }
}

// What the flash at a style block's place holds: the block's bytes already, others, or not known (a read failed).
enum class Held : uint8_t { Same, Differs, Unread };

// Whether the flash at `offset` holds the source's bytes [from, to) already, compared in halves of the install's copy
// buffer (the source's beside the flash's); a range that differs stops at its first chunk that does.
Held holdsRange(const NorFlash& flash, const uint32_t offset, const ttf::FileSource& source, const uint32_t from,
                const uint32_t to, uint8_t* buffer) {
  constexpr uint32_t kHalf = kCopyBytes / 2;
  for (uint32_t at = from; at < to; at += kHalf) {
    const uint32_t len = std::min(kHalf, to - at);
    if (!source.read(source.ctx, at, buffer, len) || !flash.read(offset + at, buffer + kHalf, len)) return Held::Unread;
    if (std::memcmp(buffer, buffer + kHalf, len) != 0) return Held::Differs;
    if (hooks.yield) hooks.yield();
  }
  return Held::Same;
}

// Whether the flash at `offset` holds a style block as the install writes it from `source`: the source's bytes outside
// the CPac room, then the room as the install leaves it (fittingTable(), erased past it). The room is worked out again
// from the flash's copy of the tables, just found to be the source's, mapped as the install maps them, and compared a
// half buffer at a time. So a CPac torn by a cut before the header was written differs, and the block is written
// again. One that cannot be mapped differs too: writing it again costs time, never a wrong table.
Held holdsBlock(NorFlash& flash, const uint32_t offset, const ttf::FileSource& source, const CpacRoom& room,
                InstallWork& work) {
  Held held = holdsRange(flash, offset, source, 0, std::min(room.at, source.size), work.buffer);
  const uint32_t past = room.at + room.bytes;
  if (held == Held::Same && past < source.size) {
    held = holdsRange(flash, offset, source, past, source.size, work.buffer);  // SD mode's rebuilt CFF table
  }
  if (held != Held::Same || room.bytes == 0) return held;
  const uint8_t* mapped = flash.map(offset, room.at);
  if (!mapped) return Held::Differs;
  faceOver(mapped, room.tables, &work.face);
  ot::FilterTableWriter writer(work.face);
  const uint32_t table = fittingTable(writer, room.bytes);
  constexpr uint32_t kHalf = kCopyBytes / 2;
  for (uint32_t at = 0; held == Held::Same && at < room.bytes; at += kHalf) {
    const uint32_t len = std::min(kHalf, room.bytes - at);
    const uint32_t fromTable = at < table ? writer.write(work.buffer, std::min(len, table - at)) : 0;
    std::memset(work.buffer + fromTable, 0xFF, len - fromTable);
    if (!flash.read(offset + room.at + at, work.buffer + kHalf, len)) {
      held = Held::Unread;
    } else if (std::memcmp(work.buffer, work.buffer + kHalf, len) != 0) {
      held = Held::Differs;
    }
    if (hooks.yield) hooks.yield();
  }
  flash.unmap(mapped);
  return held;
}

// Writes style block `block`'s CPac (fittingTable()) into its room, at `offset` in the flash, from the block's tables
// just copied there, mapped (an install runs with the store closed, so nothing else is mapped), a buffer at a time.
// One that cannot be mapped is left erased, as one that does not fit. False: a write failed.
bool writeCpac(NorFlash& flash, FlashGlyphStore& store, const uint8_t block, const uint32_t offset,
               const CpacRoom& room, InstallWork& work) {
  if (room.bytes == 0) {
    // Not a CPac left erased: the probe reserved no room (a font that names no script the shaper handles, has no
    // lookups, or has more than the caps), so the block is its tables alone.
    LOG_INF("TTF", "style block %u: no CPac room reserved, none written", block);
    return true;
  }
  const uint8_t* mapped = flash.map(offset, room.at);
  if (!mapped) {
    LOG_ERR("TTF", "style block %u: CPac left erased, its %u B of tables cannot be mapped", block,
            static_cast<unsigned>(room.at));
    return true;
  }
  faceOver(mapped, room.tables, &work.face);
  ot::FilterTableWriter writer(work.face);
  const uint32_t table = fittingTable(writer, room.bytes);
  bool written = true;
  for (uint32_t done = 0; written && done < table;) {
    const uint32_t n = writer.write(work.buffer, std::min(kCopyBytes, table - done));
    if (n == 0) break;
    written = store.writeStyleData(block, room.at + done, work.buffer, n);
    done += n;
    if (hooks.yield) hooks.yield();
  }
  flash.unmap(mapped);
  if (table == 0 && writer.bytes() > 0) {
    LOG_INF("TTF", "style block %u: CPac of %u B does not fit its %u B room; left erased", block,
            static_cast<unsigned>(writer.bytes()), static_cast<unsigned>(room.bytes));
  } else {
    LOG_INF("TTF", "style block %u: CPac %u of %u B", block, static_cast<unsigned>(table),
            static_cast<unsigned>(room.bytes));
  }
  return written;
}

// Glyph 0 is a font's .notdef. A character the font does not map has no glyph of its own, but U+FFFD is what EpdFont
// asks for in its place, so a font that does not map U+FFFD either draws its .notdef for it: the character shows as the
// font's box and keeps an advance, where it would otherwise vanish from the line. Ported from crosspoint-reader
// PR #4256 (Phạm Bình An).
bool hasNoGlyph(const uint16_t index, const uint32_t codepoint) { return index == 0 && codepoint != REPLACEMENT_GLYPH; }
}  // namespace

void TtfFont::setHooks(const Hooks& newHooks) { hooks = newHooks; }

// --- The set: install, open, wipe ---

TtfFontSet::TtfFontSet(NorFlash& flash) : flash_(flash), store_(flash) {}

bool TtfFontSet::load(const Files* families, const uint8_t count, const uint8_t identity[kIdentityBytes],
                      const std::function<void()>& onBusy, const Install mode) {
  count_ = 0;
  failedForNow_ = false;
  if (count == 0 || count > kMaxFamilies) return false;
  for (uint8_t f = 0; f < count; ++f) {
    if (families[f][0].size == 0) {
      LOG_ERR("TTF", "family %u has no regular style", f);
      return false;
    }
    fonts_[f].reset(new (std::nothrow) TtfFont(*this, f));
    if (!fonts_[f]) {
      LOG_ERR("TTF", "OOM: family %u", f);
      failedForNow_ = true;
      return false;
    }
  }
  bool installed = false;
  const uint32_t reserved = hooks.reservedMapPages ? hooks.reservedMapPages() : 0;
  store_.close();  // as install() plans: the free mapping pages with nothing of the store mapped
  const uint32_t freeMapPages = flash_.freeMapPages();
  OpenResult opened = store_.open(identity);
  if (opened == OpenResult::NotInstalled || opened == OpenResult::OtherFamily || opened == OpenResult::MapFailed) {
    if (mode == Install::Never) {
      LOG_INF("TTF", "the store does not hold the set (%u); not installed here", static_cast<unsigned>(opened));
      return false;
    }
    if (!install(families, count, identity, onBusy)) return false;
    installed = true;
    opened = store_.open(identity);
  }
  if (opened != OpenResult::Ready) {
    LOG_ERR("TTF", "glyph store did not open (%u)", static_cast<unsigned>(opened));
    failedForNow_ = opened == OpenResult::NoMemory;
    return false;
  }

  ttf::ScratchPlan plan;
  kerningPredatesGdef_ = false;
  kerningPredatesScripts_ = false;
  TtfFont::StylesResult styles = openStyles(families, count, &plan);
  // A store whose pairs predate the reader's kerning, read-only (Install::Never): drawn as it is, its pairs as they
  // were.
  const bool kerningChanged = styles == TtfFont::StylesResult::Ok && (kerningPredatesGdef_ || kerningPredatesScripts_);
  // A store installed before the pages were reserved, or for a smaller trie, whose log leaves a book's trie no room
  // to map: on an X4 German's (4 pages) found 3 free beside a 17-page log and was read from the card, building its
  // chapters about 5 times slower (docs/design/flash-area.md).
  const bool reserveMissing = styles == TtfFont::StylesResult::Ok && !kerningChanged && !installed &&
                              mode == Install::IfNeeded && !leavesReservedPages(freeMapPages, reserved);
  if ((styles == TtfFont::StylesResult::MapFailed || styles == TtfFont::StylesResult::Changed || kerningChanged ||
       reserveMissing) &&
      !installed && mode == Install::IfNeeded) {
    // The regions opened but a style no longer maps, as the mapping budget shrank since the install (a firmware
    // update), an SD-mode style's file is not the one installed, the store predates GDEF-aware kerning or kerning by
    // script and a style now kerns otherwise, or its log leaves fewer pages to other mappings than today's plan does.
    // Install again, with a plan for today's budget and today's files (spec 6.2); a fresh install that still cannot
    // open its styles is refused below rather than installed again at every load.
    LOG_INF("TTF", "%s; installing the families again",
            styles == TtfFont::StylesResult::MapFailed ? "a style no longer fits the mapping budget"
            : styles == TtfFont::StylesResult::Changed ? "a style's file on the card changed since the install"
            : reserveMissing                           ? "the log leaves too few mapping pages to a hyphenation trie"
            : kerningPredatesGdef_                     ? "the stored kerning predates GDEF lookup flags"
                                                       : "the stored kerning predates kerning by script");
    kerningPredatesGdef_ = false;
    kerningPredatesScripts_ = false;
    if (!install(families, count, identity, onBusy)) return false;
    opened = store_.open(identity);
    if (opened != OpenResult::Ready) {
      LOG_ERR("TTF", "glyph store did not open after a reinstall (%u)", static_cast<unsigned>(opened));
      failedForNow_ = opened == OpenResult::NoMemory;
      return false;
    }
    plan = ttf::ScratchPlan{};
    styles = openStyles(families, count, &plan);
  }
  if (styles != TtfFont::StylesResult::Ok) return false;
  // A store from before GDEF-aware kerning whose every style was checked and found to kern as before: remembered, so
  // later loads skip the check (it reads each style's kern lookups whole).
  if (!kerningPredatesGdef_ && !store_.kerningHonoursGdef() && mode == Install::IfNeeded) {
    store_.markKerningHonoursGdef();
  }
  // The same for kerning by script; the check reads each style's script, feature and lookup lists and its kern
  // subtables' coverage.
  if (!kerningPredatesScripts_ && !store_.kerningByScript() && mode == Install::IfNeeded) {
    store_.markKerningByScript();
  }

  // One block for every family: the output region doubles as the batch buffer, so it also holds the record header
  // of its largest bitmap. Planned only: the first miss makes it (beginMiss()).
  plan.outputBytes = std::min(plan.outputBytes + glyphstore::kRecordHeaderBytes + 3, ttf::kMaxOutputBytes);
  releaseMissMemory();
  if (!rasterizer_.setPlan(plan)) return false;
  count_ = count;
  readsCard_ = false;
  sdPageReads_ = 0;
  for (uint8_t f = 0; f < count; ++f) readsCard_ = readsCard_ || fonts_[f]->readsCard();
  if (store_.wipePending() && mode == Install::IfNeeded) wipeIfPending(onBusy);
  LOG_INF("TTF",
          "%u famil%s loaded: %u B scratch, %u B SD pages (made on a miss), %u B per native size and style, log %lu of "
          "%lu B used",
          count, count == 1 ? "y" : "ies", static_cast<unsigned>(rasterizer_.scratchBytes()),
          static_cast<unsigned>(readsCard_ ? sizeof(ttf::SdPageCache) : 0),
          static_cast<unsigned>(sizeof(TtfFont::Size::StyleFont)), static_cast<unsigned long>(store_.logUsed()),
          static_cast<unsigned long>(store_.geometry().logSize));
  for (uint8_t f = 0; f < count; ++f) {
    LOG_INF("TTF", "family %u regular style: %u kern lookups and subtables%s, %u ligatures", f,
            fonts_[f]->styles_[0].kerning.entryCount(),
            fonts_[f]->styles_[0].kerning.legacy() ? " (legacy kern table)" : "",
            fonts_[f]->styles_[0].ligatures.count);
  }
  // Last: the counts' session-long block must not take the heap the set's own blocks need (a reload after an image
  // decode runs with the heap at its shortest). A refusal only leaves them unkept.
  store_.keepCountsIfDue();
  return true;
}

TtfFont::StylesResult TtfFontSet::openStyles(const Files* families, const uint8_t count, ttf::ScratchPlan* plan) {
  // Every family's present styles take the store's style blocks in the set's order, at install as here.
  uint8_t block = 0;
  for (uint8_t f = 0; f < count; ++f) {
    const TtfFont::StylesResult result = fonts_[f]->openStyles(families[f], block, plan);
    if (result != TtfFont::StylesResult::Ok) return result;
  }
  return TtfFont::StylesResult::Ok;
}

bool TtfFontSet::install(const Files* families, const uint8_t count, const uint8_t* identity,
                         const std::function<void()>& onBusy) {
  const uint32_t startMs = hooks.nowMs ? hooks.nowMs() : 0;
  store_.close();  // the plan needs the free mapping pages with nothing of the store mapped
  // Every family's present styles, in the set's order: the store's style blocks.
  const ttf::FileSource* files[glyphstore::kMaxStyles] = {};
  uint8_t familyOf[glyphstore::kMaxStyles] = {};
  uint8_t styles = 0;
  for (uint8_t f = 0; f < count; ++f) {
    for (const ttf::FileSource& file : families[f]) {
      if (file.size == 0) continue;
      if (styles == glyphstore::kMaxStyles) {
        LOG_ERR("TTF", "the families have more than %u styles", glyphstore::kMaxStyles);
        return false;
      }
      files[styles] = &file;
      familyOf[styles++] = f;
    }
  }
  const auto work = makeUniqueNoThrow<InstallWork>();
  if (!work) {
    LOG_ERR("TTF", "install: no %u B to work in", static_cast<unsigned>(sizeof(InstallWork)));
    failedForNow_ = true;
    return false;
  }
  // A failure for now (no memory, a card read) before anything is erased: the install stops there, the store kept
  // as it is, and the load fails without asking for fewer families (failedForNow()).
  const auto stopForNow = [this]([[maybe_unused]] const char* what, [[maybe_unused]] const uint8_t family,
                                 [[maybe_unused]] const uint8_t block) {  // only the log reads them
    LOG_ERR("TTF", "install: %s family %u's style block %u failed for now; nothing erased", what, family, block);
    failedForNow_ = true;
    return false;
  };
  // Each file's size, and the room of its CPac: a flash-mode block is the file and then that room, and an SD-mode block
  // holds the same room.
  for (uint8_t b = 0; b < styles; ++b) {
    work->info[b].fileSize = files[b]->size;
    if (!ttf::filterTableBytes(*files[b], &work->cpacBytes[b])) return stopForNow("counting", familyOf[b], b);
  }

  // Flash mode while the whole set fits; past that the families go to SD mode from the last on, the least used
  // accent first and the body last of all (from family `sdFrom` on, every one is in SD mode). An accent family keeps
  // flash mode only while the log keeps kAccentFlashLogBytes, or where the card would leave it no more: one style is
  // mapped at a time, so a large body style can be what holds the log down. A style that can have no SD-mode block
  // keeps size 0 there, which the planner refuses.
  glyphstore::PlanInput in{};
  in.styleCount = styles;
  in.usableBytes = flash_.size();
  in.freeMapPages = flash_.freeMapPages();
  in.reservedMapPages = hooks.reservedMapPages ? hooks.reservedMapPages() : 0;
  glyphstore::Layout layout{};  // of the plans that fit, the one with the largest log: of equals, the most in flash
  bool planned = false;
  bool enough = false;
  for (int sdFrom = count; sdFrom >= 0 && !enough; --sdFrom) {
    for (uint8_t b = 0; b < styles; ++b) {
      glyphstore::StyleInfo& info = work->info[b];
      if (sdFrom == count - 1) {
        // The SD-mode blocks, planned once from each file's table directory, when first wanted.
        const ttf::SdPlan block = work->block.plan(*files[b], &work->cpacBytes[b]);
        if (block == ttf::SdPlan::Transient) return stopForNow("planning", familyOf[b], b);
        if (block == ttf::SdPlan::Ok) {
          info.size = work->block.bytes();
          info.fileStamp = files[b]->stamp;
          info.outlines = work->block.outlines();
        }
      }
      const bool card = familyOf[b] >= sdFrom;
      in.styleMode[b] = card ? glyphstore::kModeSd : glyphstore::kModeFlash;
      in.styleBytes[b] = card ? info.size : ttf::flashBlockBytes(files[b]->size, work->cpacBytes[b]);
    }
    glyphstore::Layout plan{};
    if (!glyphstore::planLayout(in, plan)) continue;
    enough = sdFrom <= 1 || plan.geometry.logSize >= kAccentFlashLogBytes;
    if (!planned || plan.geometry.logSize > layout.geometry.logSize) layout = plan;
    planned = true;
  }
  if (!planned) {
    // Not an error yet: the manager tries again without the last accent family, and logs if even the body cannot.
    LOG_INF("TTF", "families do not fit the font partition (%u styles, %lu free mapping pages)", styles,
            static_cast<unsigned long>(in.freeMapPages));
    return false;
  }
  if (onBusy) onBusy();

  // A block's bytes as a file, and where its CPac goes: the style's own file in flash mode, the CPac after it at
  // align4(); else its SD-mode block made from it, the CPac a table of its directory, read as erased. Planned above
  // already, so a plan that fails here failed for now, or the file changed meanwhile: no block to write either way.
  const auto blockSource = [&](const uint8_t b, ttf::FileSource* source, CpacRoom* room) {
    if (layout.styleMode[b] == glyphstore::kModeFlash) {
      *source = *files[b];
      const glyphstore::CpacRoom flash =
          glyphstore::cpacRoomOf(source->size, ttf::flashBlockBytes(source->size, work->cpacBytes[b]));
      room->bytes = flash.bytes;
      room->at = flash.at;
      room->tables = source->size;
      return true;
    }
    if (work->block.plan(*files[b], &work->cpacBytes[b]) != ttf::SdPlan::Ok) return false;
    *source = work->block.source();
    room->bytes = work->block.cpacBytes();
    room->at = room->bytes > 0 ? work->block.cpacAt() : source->size;
    room->tables = room->at;
    return true;
  };
  // A style block that holds its bytes already where this layout puts it, its CPac too, stays as it is, neither erased
  // nor copied: a set that keeps its leading families (a TrueType reader font beside another book's accent families,
  // or beside none) copies only the rest. Reading a kept block costs a fraction of erasing and writing it again. A
  // block that cannot be read now stops the install before anything is erased, rather than be erased as if it differed.
  uint8_t kept = 0;
  unsigned onCard = 0;
  for (uint8_t b = 0; b < styles; ++b) {
    ttf::FileSource source;
    CpacRoom room;
    if (!blockSource(b, &source, &room)) return stopForNow("planning", familyOf[b], b);
    const Held held = holdsBlock(flash_, layout.styleOffset[b], source, room, *work);
    if (held == Held::Unread) return stopForNow("reading", familyOf[b], b);
    if (held == Held::Same) kept |= static_cast<uint8_t>(1u << b);
    onCard += layout.styleMode[b] == glyphstore::kModeSd ? 1 : 0;
  }
  bool noHeaderMemory = false;
  // Its pairs are kerned as the GPOS reader kerns now: a later load need not check the families again.
  layout.geometry.flags |= glyphstore::kFlagGdefKerning | glyphstore::kFlagScriptKerning;
  if (!store_.beginInstall(layout, identity, work->info, kept, &noHeaderMemory)) {
    failedForNow_ = noHeaderMemory;  // its header, made before anything is erased
    return false;
  }
  // Copies the source's bytes [from, to) into block `b`; false when a read (`*read` then false) or a write failed.
  const auto copy = [&](const uint8_t b, const ttf::FileSource& source, const uint32_t from, const uint32_t to,
                        bool* read) {
    for (uint32_t offset = from; offset < to; offset += kCopyBytes) {
      const uint32_t len = std::min(kCopyBytes, to - offset);
      *read = source.read(source.ctx, offset, work->buffer, len);
      const bool written = *read && store_.writeStyleData(b, offset, work->buffer, len);
      if (hooks.yield) hooks.yield();
      if (!written) return false;
    }
    return true;
  };
  for (uint8_t b = 0; b < styles; ++b) {
    if ((kept & (1u << b)) != 0) continue;
    ttf::FileSource source;
    CpacRoom room;
    bool read = blockSource(b, &source, &room);
    // What lies before the room, then the CPac, made from the tables just copied, then what lies past the room (SD
    // mode's rebuilt CFF table).
    const bool copied = read && copy(b, source, 0, std::min(room.at, source.size), &read) &&
                        writeCpac(flash_, store_, b, layout.styleOffset[b], room, *work) &&
                        copy(b, source, room.at + room.bytes, source.size, &read);
    if (!copied) {
      LOG_ERR("TTF", "install: copying family %u's style block %u failed", familyOf[b], b);
      // The header is still erased: the next load installs again. After a read that failed (memory, the card), the
      // same set, not fewer families.
      failedForNow_ = !read;
      return false;
    }
  }
  if (!store_.finishInstall()) return false;
  lastInstallMs = hooks.nowMs ? hooks.nowMs() - startMs : 0;
  LOG_INF("TTF",
          "%u famil%s installed: %u styles (%d kept, %u in SD mode), log %lu B, %lu ms (%lu mapping pages free, %lu "
          "asked for beside it)",
          count, count == 1 ? "y" : "ies", styles, __builtin_popcount(kept), onCard,
          static_cast<unsigned long>(layout.geometry.logSize), static_cast<unsigned long>(lastInstallMs.load()),
          static_cast<unsigned long>(in.freeMapPages), static_cast<unsigned long>(in.reservedMapPages));
  return true;
}

bool TtfFontSet::leavesReservedPages(const uint32_t freeMapPages, const uint32_t reserved) const {
  if (reserved == 0 || !store_.isOpen()) return true;
  glyphstore::PlanInput in{};
  in.styleCount = store_.styleCount();
  in.usableBytes = flash_.size();
  in.freeMapPages = freeMapPages;
  in.reservedMapPages = reserved;
  for (uint8_t s = 0; s < in.styleCount; ++s) {
    glyphstore::StyleInfo info{};
    if (!store_.styleInfo(s, info)) return true;  // unread: the store stays as it is
    in.styleMode[s] = info.mode;
    in.styleBytes[s] = info.size;
  }
  glyphstore::Layout layout{};
  // A plan that cannot keep the pages is made without them, so it is no smaller than the store's own log and a store
  // installed so is not installed again at every load.
  if (!glyphstore::planLayout(in, layout)) return true;
  return layout.geometry.logSize >= store_.geometry().logSize;
}

bool TtfFontSet::wipeIfPending(const std::function<void()>& onBusy) {
  if (!store_.isOpen() || !store_.wipePending()) return false;
  if (hooks.renderLockHeld && !hooks.renderLockHeld()) {
    // A lookup or a draw (a pre-render among them) may hold a record of the log: they all run under RenderLock.
    LOG_INF("TTF", "glyph store wipe deferred: RenderLock is not held");
    return false;
  }
  if (onBusy) onBusy();
  const uint32_t start = hooks.nowMs ? hooks.nowMs() : 0;
  if (!store_.wipe()) return false;  // stays pending: the next chapter or book open tries again
  noteWiped(start);
  return true;
}

// The store was wiped, by wipe() or by a rebuild with a full journal: the ring has no store to wait for, and every
// size claims its index again at its next lookup.
void TtfFontSet::noteWiped(const uint32_t startMs) {
  lastWipeMs = hooks.nowMs ? hooks.nowMs() - startMs : 0;
  ++storeWipes;
  LOG_INF("TTF", "glyph store wiped");
  ringMode_ = false;
  freeRing();
  // The log may map elsewhere now.
  for (uint8_t f = 0; f < count_; ++f) {
    TtfFont& font = *fonts_[f];
    font.rebase(font.body_);
    for (auto& size : font.native_) {
      if (size) font.rebase(*size);
    }
  }
}

bool TtfFontSet::makeRoom(const FlashGlyphStore::Budget budget, const std::function<void()>& onBusy) {
  if (!store_.isOpen()) return false;
  if (hooks.renderLockHeld && !hooks.renderLockHeld()) {
    LOG_INF("TTF", "making room deferred: RenderLock is not held");
    return false;
  }
  // A write failure left a wipe pending: only the wipe goes on from there, and the store's makeRoom() would fail. A
  // wipe takes seconds: an Idle step leaves it to the next Open, behind the busy indicator.
  if (budget == FlashGlyphStore::Budget::Idle && store_.wipePending()) return false;
  const bool wiped = wipeIfPending(onBusy);
  if (store_.wipePending()) return wiped;
  // A commit, inside a draw or a section build, only marks the use counts due. Their session-long block is taken here,
  // room to make or not: an idle tick, or the top of a chapter's build, before it releases any of the reader's memory.
  store_.keepCountsIfDue();
  if (!store_.needsRoom(budget)) return wiped;
  if (budget == FlashGlyphStore::Budget::Open && onBusy) onBusy();
  const uint32_t start = hooks.nowMs ? hooks.nowMs() : 0;
  const uint32_t generation = store_.generation();
  FlashGlyphStore::RoomWork work;
  const FlashGlyphStore::Room room = store_.makeRoom(budget, &work);
  if (store_.generation() != generation) {
    noteWiped(start);  // the rebuild's journal was full: the store is wiped instead, and every face index is void
  } else if (room == FlashGlyphStore::Room::Failed) {
    if (store_.wipePending()) noteCommit(Commit::WriteFailed);
  } else if (ringMode_ && !store_.writesStopped()) {
    ringMode_ = false;
    freeRing();
  }
  const bool did = work.reclaimed > 0 || work.rebuilt || store_.generation() != generation;
  if (did) {
    ++storeRooms;
    if (work.rebuilt) ++storeRebuilds;
    storeDropped += work.dropped;
    lastRoomMs = hooks.nowMs ? hooks.nowMs() - start : 0;
    LOG_INF("TTF", "room made: %u reclaimed (%u kept, %u dropped)%s", work.reclaimed, work.kept, work.dropped,
            work.rebuilt ? ", index rebuilt" : "");
  }
  return wiped || did;
}

bool TtfFontSet::markFull() {
  if (!store_.isOpen()) return false;
  store_.markFull();
  noteCommit(Commit::Full);
  return true;
}

bool TtfFontSet::needsIdleRoom() const {
  return store_.isOpen() && !store_.wipePending() && (store_.countsDue() || store_.idleWorkDue());
}

bool TtfFontSet::needsOpenRoom() const {
  return store_.isOpen() && (store_.wipePending() || store_.needsRoom(FlashGlyphStore::Budget::Open));
}

TtfFontSet::Stats TtfFontSet::stats() const {
  Stats s;
  s.families = count_;
  s.readsCard = readsCard_;
  s.ringMode = ringMode_;
  s.wipePending = store_.isOpen() && store_.wipePending();
  s.logUsed = store_.logUsed();
  s.logSize = store_.isOpen() ? store_.geometry().logSize : 0;
  s.usedSlots = store_.usedSlots();
  s.segments = static_cast<uint16_t>(store_.segmentCount());
  s.freeSegments = static_cast<uint16_t>(store_.freeSegments());
  s.liveSlots = store_.liveSlots();
  s.drawsCounted = store_.drawsCounted();
  for (uint8_t f = 0; f < count_; ++f) {
    s.renders += fonts_[f]->renders();
    s.hits += fonts_[f]->storeHits();
  }
  return s;
}

TtfFontSet::StoreEvents TtfFontSet::storeEvents() {
  return {storeFills.load(),    storeWipes.load(),   lastWipeMs.load(), storeRooms.load(),
          storeRebuilds.load(), storeDropped.load(), lastRoomMs.load(), lastInstallMs.load()};
}

// --- The set: what only a miss needs ---

// The memory one render() or prefetch() draws its glyphs in: made (or found) before the first outline is read, and,
// when it came from the lent arena, given back as the call returns.
class TtfFontSet::MissScope {
 public:
  explicit MissScope(TtfFontSet& set) : set_(set), ready_(set.beginMiss()) {}
  ~MissScope() { set_.endMiss(); }
  MissScope(const MissScope&) = delete;
  MissScope& operator=(const MissScope&) = delete;
  bool ready() const { return ready_; }

 private:
  TtfFontSet& set_;
  bool ready_ = false;
};

bool TtfFontSet::beginMiss() {
  if (rasterizer_.allocated() && (!readsCard_ || sdPages_)) return true;  // on the heap since an earlier miss
  // Room for all of it, the worst padding included: a refused allocation would read in the arena's own log as its
  // owner running out.
  const size_t want = rasterizer_.scratchBytes() + alignof(std::max_align_t) +
                      (readsCard_ ? sizeof(ttf::SdPageCache) + alignof(ttf::SdPageCache) : 0);
  BuildArena* const arena = glyph_miss::lendingArena(want);
  if (arena && !rasterizer_.allocated() && !sdPages_ && arena->capacity() - arena->used() >= want) {
    // All of it from the lent region, for this lookup alone: endMiss() gives it back, so the arena's owner finds its
    // blocks as it left them.
    lent_ = arena->reserveBlock();
    auto* const scratch = static_cast<uint8_t*>(arena->alloc(rasterizer_.scratchBytes()));
    void* const pages =
        scratch && readsCard_ ? arena->alloc(sizeof(ttf::SdPageCache), alignof(ttf::SdPageCache)) : nullptr;
    if (scratch && (pages || !readsCard_)) {
      rasterizer_.attach(scratch);
      if (pages) usePages(new (pages) ttf::SdPageCache());
      lentFrom_ = arena;
      return true;
    }
    arena->release(lent_);  // no room left in it: the heap then
  }
  // On the heap, until releaseMissMemory(). When the heap cannot hold it, what the app can spare goes first, once;
  // after that the misses of the pass go without at once, rather than ask a heap that just said no for each glyph.
  for (bool reclaimed = false; !missesStarved_; reclaimed = true) {
    if (rasterizer_.allocate() && (!readsCard_ || sdPages_ || heapPages())) return true;
    missesStarved_ = reclaimed || !hooks.reclaim || !hooks.reclaim();
  }
  return false;
}

void TtfFontSet::endMiss() {
  if (!lentFrom_) return;
  rasterizer_.release();
  if (sdPages_) sdPageReads_ += sdPages_->misses();
  usePages(nullptr);
  lentFrom_->release(lent_);
  lentFrom_ = nullptr;
}

void TtfFontSet::noMemory(const uint32_t codepoint) {
  (void)codepoint;  // only logged, and logging may be compiled out
  glyph_miss::noteStarved();
  if (failuresLogged_ < kMaxFailuresLogged) {
    ++failuresLogged_;
    LOG_ERR("TTF", "U+%04lX: no %lu B to draw it in, drawn as missing", static_cast<unsigned long>(codepoint),
            static_cast<unsigned long>(rasterizer_.scratchBytes() + (readsCard_ ? sizeof(ttf::SdPageCache) : 0)));
  }
}

bool TtfFontSet::heapPages() {
  ownedPages_ = makeUniqueNoThrow<ttf::SdPageCache>();
  usePages(ownedPages_.get());
  return sdPages_ != nullptr;
}

void TtfFontSet::usePages(ttf::SdPageCache* pages) {
  // Every SD-mode style reads its outlines through it, a FontBytes made before it was too (fontBytes()).
  sdPages_ = pages;
  for (uint8_t f = 0; f < count_; ++f) {
    TtfFont& font = *fonts_[f];
    for (uint8_t i = 0; i < font.styleCount_; ++i) font.styles_[i].sd.cache = pages;
  }
}

uint32_t TtfFontSet::missMemoryBytes() const {
  return (rasterizer_.allocated() ? rasterizer_.scratchBytes() : 0) +
         (ownedPages_ ? static_cast<uint32_t>(sizeof(ttf::SdPageCache)) : 0) + ringBytes();
}

void TtfFontSet::releaseShapingFaces() {
  checkLock();  // a section build's plans read the faces under it, and go first
  for (uint8_t f = 0; f < count_; ++f) fonts_[f]->releaseShapingFaces();
}

bool TtfFontSet::releaseStyleMapping() {
  checkLock();
  return store_.unmapStyle();
}

uint32_t TtfFontSet::releaseMissMemory() {
  missesStarved_ = false;                                                      // the next pass asks the heap again
  if (!rasterizer_.allocated() && !ownedPages_ && ringBytes() == 0) return 0;  // as RenderLock goes back, mostly
  const uint32_t freed = missMemoryBytes();
  rasterizer_.release();
  if (sdPages_) sdPageReads_ += sdPages_->misses();
  usePages(nullptr);
  ownedPages_.reset();
  freeRing();
  return freed;
}

// --- The set: the ring, and what a failed write means ---

const EpdGlyph* TtfFontSet::drawToRing(const EpdGlyph& metrics) {
  const uint8_t slot = ringNext_;
  ringNext_ = static_cast<uint8_t>((ringNext_ + 1) % kRingSlots);
  if (metrics.dataLength > ringCapacity_[slot]) {
    // One heap block per slot, kept and reused while it is large enough, until the pass ends (releaseMissMemory()):
    // the ring exists only after the store filled up, for oversized glyphs, for a size the store had no room for, or
    // without a store. A record is promised only until the next miss, so the oldest slots give way when the ring
    // would pass its budget.
    freeRingSlot(slot);
    for (uint8_t age = 1; age < kRingSlots && ringBytes() + metrics.dataLength > kRingBudgetBytes; ++age) {
      freeRingSlot(static_cast<uint8_t>((slot + age) % kRingSlots));  // the slot after this one is the oldest
    }
    ringBitmaps_[slot] = makeUniqueNoThrow<uint8_t[]>(metrics.dataLength);
    ringCapacity_[slot] = ringBitmaps_[slot] ? metrics.dataLength : 0;
    if (!ringBitmaps_[slot]) {
      LOG_ERR("TTF", "ring: no %u B for a glyph", static_cast<unsigned>(metrics.dataLength));
      return nullptr;
    }
  }
  if (metrics.dataLength > 0 && rasterizer_.rasterize(ringBitmaps_[slot].get()) != ttf::Status::Ok) return nullptr;
  ringGlyphs_[slot] = metrics;
  ringGlyphs_[slot].dataOffset = 0;
  return &ringGlyphs_[slot];
}

void TtfFontSet::freeRingSlot(const uint8_t slot) {
  ringBitmaps_[slot].reset();
  ringCapacity_[slot] = 0;
}

void TtfFontSet::freeRing() {
  for (uint8_t i = 0; i < kRingSlots; ++i) freeRingSlot(i);
}

uint32_t TtfFontSet::ringBytes() const {
  uint32_t bytes = 0;
  for (const uint16_t capacity : ringCapacity_) bytes += capacity;
  return bytes;
}

bool TtfFontSet::ownsBitmap(const EpdGlyph* glyph, const uint8_t*& bitmap) const {
  // An address-range check: every glyph drawn from the store pays this call.
  const auto at = reinterpret_cast<uintptr_t>(glyph);
  const auto first = reinterpret_cast<uintptr_t>(ringGlyphs_);
  if (at >= first && at < first + sizeof ringGlyphs_) {
    const uint32_t slot = static_cast<uint32_t>((at - first) / sizeof(EpdGlyph));
    bitmap = ringGlyphs_[slot].dataLength > 0 ? ringBitmaps_[slot].get() : nullptr;
    return true;
  }
  if (glyph == &kIgnorable) {
    bitmap = nullptr;
    return true;
  }
  // A record of the log, drawn: a use for the reclaims (nothing happens while the store keeps no counts).
  if (!hooks.countsDraw || hooks.countsDraw()) store_.noteDrawn(glyph);
  return false;
}

void TtfFontSet::failed(const uint8_t style, const uint32_t codepoint, const ttf::Status status, const bool haveKey,
                        const uint32_t key) {
  (void)style;  // both only logged, and logging may be compiled out
  (void)codepoint;
  // Transient (no memory to draw it in, an SD read failed): drawn as missing this time, asked again at the next lookup.
  if (!ttf::isPermanent(status)) return;
  if (haveKey && !ringMode_) noteCommit(store_.markNoGlyph(key));
  if (failuresLogged_ < kMaxFailuresLogged) {
    ++failuresLogged_;
    LOG_INF("TTF", "U+%04lX style %u: %s, drawn as missing", static_cast<unsigned long>(codepoint), style,
            ttf::statusName(status));
  }
}

void TtfFontSet::noteCommit(const Commit result) {
  if (result == Commit::Full || result == Commit::WriteFailed) {
    if (!ringMode_) {
      // Room is made in idle time or at the next chapter or book open; a wipe only at the open.
      if (result == Commit::Full && !store_.wipePending()) {
        LOG_INF("TTF", "glyph store full: new glyphs are not stored until room is made");
      } else {
        LOG_INF("TTF", "glyph store %s: new glyphs are not stored until the wipe at the next chapter or book open",
                result == Commit::Full ? "full" : "write failed");
      }
      ++storeFills;
    }
    ringMode_ = true;
  } else if (result == Commit::Refused) {
    LOG_ERR("TTF", "glyph store refused a write");
  }
}

// --- A family: its styles and sizes ---

TtfFont::~TtfFont() = default;  // out of line: its styles and sizes are freed in one place, not in every set's

TtfFont::StylesResult TtfFont::openStyles(const ttf::FileSource (&files)[4], uint8_t& block, ttf::ScratchPlan* plan) {
  maxNativePx_ = kMaxNativePx;
  if (!styles_) {
    // The styles the family has files for, each drawn from its own. Opened again after an install, the family keeps
    // them: its files are the same.
    uint8_t count = 0;
    for (uint8_t s = 0; s < 4; ++s) {
      fileSlot_[s] = files[s].size != 0 ? count++ : kNoSlot;
      source_[s] = files[s].size != 0 ? s : kNoSlot;
    }
    styles_ = makeUniqueNoThrow<Style[]>(count);
    if (!styles_) {
      LOG_ERR("TTF", "OOM: family %u's %u styles", family_, count);
      set_.failedForNow_ = true;
      return StylesResult::Failed;
    }
    styleCount_ = count;
  }
  // Planned for the largest size drawn: a native size (5 x 26 pt's pixels per em, about) above the body sizes.
  const uint32_t largest = std::max(ttf::ppemFromPoints(kMaxPointSize), static_cast<uint32_t>(kMaxNativePx) << 6);
  for (uint8_t s = 0; s < 4; ++s) {
    if (files[s].size == 0) continue;
    Style& style = styles_[fileSlot_[s]];
    style.present = false;
    style.onCard = false;
    style.sd = {};
    style.face = {};
    style.shaping.reset();  // its tables may be mapped elsewhere, or be another file's
    style.kerning = ttf::Kerning{};
    style.ligatures = ttf::Ligatures{};
    std::fill_n(style.uncoveredLeft, sizeof style.uncoveredLeft, 0);
    style.block = block++;
    glyphstore::StyleInfo info{};
    if (!set_.store_.styleInfo(style.block, info)) return StylesResult::Failed;
    style.bytes = info.size;
    style.fileBytes = info.fileSize;
    if (info.mode == glyphstore::kModeSd) {
      // The outlines are read from the file the block was made from, or from none: another file's would not be where
      // its loca says (spec 6.2).
      if (files[s].stamp != info.fileStamp || files[s].size != info.fileSize) return StylesResult::Changed;
      style.onCard = true;
      style.sd = {files[s], info.outlines.fontOffset, info.outlines.fileOffset, info.outlines.length, nullptr};
    }
    FontBytes bytes;
    if (!fontBytes(s, &bytes)) return StylesResult::MapFailed;
    if (style.onCard) {
      // The stamp misses a file rewritten in place at the same size and time; its table directory does not. A plan
      // that fails for now (no memory, a card read) says nothing of the file: the load fails, and installs nothing.
      auto block = makeUniqueNoThrow<ttf::SdBlock>();
      const ttf::SdPlan planned = block ? block->plan(files[s]) : ttf::SdPlan::Transient;
      if (planned == ttf::SdPlan::Transient) {
        LOG_ERR("TTF", "family %u style %u: its file could not be checked for now", family_, s);
        set_.failedForNow_ = true;
        return StylesResult::Failed;
      }
      if (planned != ttf::SdPlan::Ok || !block->sameAs(bytes.span(0, style.bytes), style.bytes) ||
          block->outlines().fileOffset != style.sd.fileOffset) {
        return StylesResult::Changed;
      }
    }
    if (ttf::parseFace(bytes, &style.face) != ttf::FaceStatus::Ok) {
      LOG_ERR("TTF", "family %u style %u is not a font the engine draws", family_, s);
      continue;
    }
    style.present = true;
    // Kerning and ligatures, resolved once per style (spec 5.4): a style without them draws without.
    style.kerning.resolve(bytes, style.face);
    // A store installed before kerning honoured GDEF holds this style's pairs as they were kerned then: the load
    // installs the families again (TtfFontSet::load()).
    if (!set_.store_.kerningHonoursGdef() && !set_.kerningPredatesGdef_ && ttf::kernsByGdefClass(bytes, style.face)) {
      LOG_INF("TTF", "family %u style %u kerns by GDEF class; the store's pairs predate that", family_, s);
      set_.kerningPredatesGdef_ = true;
    }
    // A store installed before kerning took the primary script's lookups first holds this style's pairs as every
    // script's lookups kerned them: the load installs the families again when the tiers change them.
    if (!set_.store_.kerningByScript() && !set_.kerningPredatesScripts_ && ttf::splitsKernByScript(bytes, style.face)) {
      LOG_INF("TTF", "family %u style %u kerns by script; the store's pairs predate that", family_, s);
      set_.kerningPredatesScripts_ = true;
    }
    ttf::resolveLigatures(bytes, style.face, &style.ligatures);
    maxNativePx_ = std::min(maxNativePx_, nativeCeilingPx(style.face));
    // For every Font Weight step: the body's may change while the set is loaded.
    *plan = ttf::mergePlans(*plan, ttf::planScratch(style.face, largest, false, false, fitsStems(), ttf::kMaxWeight));
  }
  if (!draws(0)) return StylesResult::Failed;
  if (!body_.styles) {
    // The styles the family draws, a synthetic one too, and the body size's fonts of them.
    chooseSynthetic();
    body_.styles = makeUniqueNoThrow<Size::StyleFont[]>(fontCount_);
    if (!body_.styles) {
      LOG_ERR("TTF", "OOM: family %u's %u fonts", family_, fontCount_);
      set_.failedForNow_ = true;
      return StylesResult::Failed;
    }
  }
  // A synthetic glyph outgrows its file's plan: wider emboldened, wider again slanted.
  for (uint8_t s = 0; s < 4; ++s) {
    if (!synthetic(s) || !draws(s)) continue;
    const Style& source = *styleAt(s);
    *plan = ttf::mergePlans(
        *plan, ttf::planScratch(source.face, largest, emboldened(s), slanted(s), fitsStems(), ttf::kMaxWeight));
  }
  return StylesResult::Ok;
}

void TtfFont::chooseSynthetic() {
  // Spec 7.1: a family gets synthetic bold only when none of its files is bold. A file in the bold or bold italic slot
  // counts as bold whatever its face says; so does any file whose face says bold (macStyle, or a weight of 600 or
  // more), such as a bold file serving as the regular.
  // Spec 7.4 reads italic alike: a file in the italic or bold italic slot, or a face that says italic (macStyle,
  // fsSelection, italicAngle). Both rules read the files before either changes source_.
  // Derived from the files each time, so a second call gives the first's result (a synthetic source it set must not
  // read as a file below).
  for (uint8_t s = 0; s < 4; ++s) source_[s] = fileSlot_[s] != kNoSlot ? s : kNoSlot;
  emboldened_ = slanted_ = 0;
  bool bold = fileSlot_[1] != kNoSlot || fileSlot_[3] != kNoSlot;
  bool italic = fileSlot_[2] != kNoSlot || fileSlot_[3] != kNoSlot;
  for (uint8_t s = 0; s < 4; ++s) {
    if (!draws(s)) continue;
    bold = bold || styleAt(s)->face.bold;
    italic = italic || styleAt(s)->face.italic;
  }
  if (!bold) {
    // Bold from the regular; bold italic from the italic when the family draws one, else from the regular too.
    source_[1] = 0;
    source_[3] = draws(2) ? 2 : 0;
    emboldened_ = static_cast<uint8_t>((1u << 1) | (1u << 3));
  }
  if (!italic) {
    // Italic from the regular. Bold italic: the emboldened regular above, else the Bold file. A family that is bold
    // only by its faces (a bold or heavy file serving as the regular) has neither: its bold italic falls back to the
    // italic.
    source_[2] = 0;
    if (source_[3] == kNoSlot && fileSlot_[1] != kNoSlot && draws(1)) source_[3] = 1;
    slanted_ = static_cast<uint8_t>((1u << 2) | (source_[3] != kNoSlot ? 1u << 3 : 0u));
  }
  fontCount_ = 0;
  for (uint8_t s = 0; s < 4; ++s) slot_[s] = source_[s] != kNoSlot ? fontCount_++ : kNoSlot;
}

bool TtfFont::configure(Size& size, const uint32_t ppem, const uint8_t weight) {
  ttf::LineMetrics metrics[4];
  for (uint8_t s = 0; s < 4; ++s) {
    if (!draws(s)) continue;
    metrics[s] = ttf::lineMetrics(styleAt(s)->face, ppem);
    if (metrics[s].advanceY <= 0 || metrics[s].advanceY > 255) {
      LOG_ERR("TTF", "style %u at %lu/64 px: line height %ld does not fit", s, static_cast<unsigned long>(ppem),
              static_cast<long>(metrics[s].advanceY));
      return false;
    }
  }
  size.ppem = ppem;
  size.weight = weight;
  size.claimTried = false;
  for (uint8_t s = 0; s < 4; ++s) {
    if (slot_[s] == kNoSlot) continue;
    Size::StyleFont& style = size.styles[slot_[s]];
    style.provider.owner = this;
    style.provider.size = &size;
    style.provider.style = s;
    style.data = EpdFontData{};
    if (!draws(s)) continue;
    style.data.advanceY = static_cast<uint8_t>(metrics[s].advanceY);
    style.data.ascender = metrics[s].ascender;
    style.data.descender = metrics[s].descender;
    style.data.is2Bit = true;
    style.data.bitmap = set_.store_.logBase();
    style.data.provider = &style.provider;
    const ttf::Ligatures& ligatures = styleAt(s)->ligatures;
    style.data.ligaturePairs = ligatures.count != 0 ? ligatures.pairs : nullptr;
    style.data.ligaturePairCount = ligatures.count;
  }
  return true;
}

void TtfFont::rebase(Size& size) {
  if (size.ppem == 0) return;
  for (uint8_t s = 0; s < 4; ++s) {
    if (draws(s)) size.styles[slot_[s]].data.bitmap = set_.store_.logBase();
  }
}

bool TtfFont::setBodySize(const uint8_t pointSize, const uint8_t weight) {
  if (pointSize == 0 || pointSize > kMaxPointSize || weight > ttf::kMaxWeight || !draws(0)) return false;
  if (!configure(body_, ttf::ppemFromPoints(pointSize), weight)) return false;
  pointSize_ = pointSize;
  claimSize(body_);
  return true;
}

const EpdFont* TtfFont::font(const uint8_t style) const {
  return draws(style) && body_.ppem != 0 ? &body_.styles[slot_[style]].font : nullptr;
}

bool TtfFont::ringMode() const { return set_.ringMode(); }

bool TtfFont::readsCard() const {
  for (uint8_t i = 0; i < styleCount_; ++i) {
    if (styles_[i].present && styles_[i].onCard) return true;
  }
  return false;
}

TtfFont::Size* TtfFont::nativeSize(const uint8_t px, const uint8_t weight) {
  if (px < kMinNativePx || px > maxNativePx_ || weight > ttf::kMaxWeight || !draws(0)) return nullptr;
  const uint32_t ppem = static_cast<uint32_t>(px) << 6;
  std::unique_ptr<Size>* free = nullptr;
  for (auto& size : native_) {
    if (size && size->ppem == ppem && size->weight == weight) return size.get();
    if (!size && !free) free = &size;
  }
  if (!free) {
    LOG_ERR("TTF", "%u px: all %u native sizes in use; the nearest serves", px, kMaxNativeSizes);
    return nearestNative(ppem, weight);
  }
  checkLock();
  auto size = makeUniqueNoThrow<Size>();
  if (size) size->styles = makeUniqueNoThrow<Size::StyleFont[]>(fontCount_);
  if (!size || !size->styles) {
    LOG_ERR("TTF", "%u px: no memory for a native size; the nearest serves", px);
    return nearestNative(ppem, weight);
  }
  if (!configure(*size, ppem, weight)) return nullptr;
  *free = std::move(size);
  return free->get();
}

TtfFont::Size* TtfFont::nearestNative(const uint32_t ppem, const uint8_t weight) {
  Size* nearest = nullptr;
  uint32_t distance = UINT32_MAX;
  for (auto& size : native_) {
    if (!size || size->weight != weight) continue;
    const uint32_t d = size->ppem > ppem ? size->ppem - ppem : ppem - size->ppem;
    if (d < distance) {
      distance = d;
      nearest = size.get();
    }
  }
  return nearest;
}

bool TtfFont::nativeFonts(const uint8_t px, const EpdFont* (&fonts)[4], uint32_t* servedPpem, const uint8_t weight) {
  Size* size = nativeSize(px, weight);
  if (!size) return false;
  for (uint8_t s = 0; s < 4; ++s) fonts[s] = draws(s) ? &size->styles[slot_[s]].font : nullptr;
  if (servedPpem) *servedPpem = size->ppem;
  return true;
}

void TtfFont::dropNativeSizes() {
  for (auto& size : native_) size.reset();
  // No record is in use either (the same safe point): the ring's blocks, which a native size grew, go too.
  set_.freeRing();
}

uint8_t TtfFont::nativeSizeCount() const {
  uint8_t count = 0;
  for (const auto& size : native_) count += size ? 1 : 0;
  return count;
}

// --- A family: its glyphs ---

bool TtfFont::claimSize(Size& size) {
  // A wipe voids every face index: claimed again once the store's generation moved. A claim the full table
  // refused is not asked again before then; that size's glyphs come from the ring.
  FlashGlyphStore& store = set_.store_;
  if (size.claimTried && size.generation == store.generation()) return size.indexValid;
  size.claimTried = true;
  size.generation = store.generation();
  size.indexValid = store.faceIndex(family_, size.ppem, &size.index, size.weight);
  return size.indexValid;
}

bool TtfFont::storeKey(Size& size, const uint8_t style, const uint32_t codepoint, uint32_t* key) {
  if (!set_.store_.isOpen() || size.ppem == 0 || !claimSize(size)) return false;
  *key = glyphstore::makeKey(codepoint, style, size.index);
  return true;
}

bool TtfFont::mapsCodepoint(const uint32_t codepoint) {
  if (!draws(0)) return false;
  checkLock();
  FontBytes bytes;
  return fontBytes(0, &bytes) && ttf::glyphIndex(bytes, styleAt(0)->face, codepoint) != 0;
}

bool TtfFont::fontBytes(const uint8_t style, FontBytes* bytes) {
  // The store maps one style block at a time, every family's, so the pointer is fetched again for every render.
  Style& s = *styleAt(style);
  const uint8_t* mapped = set_.store_.mapStyle(s.block);
  if (!mapped) {
    LOG_ERR("TTF", "family %u style %u could not be mapped", family_, style);
    return false;
  }
  s.sd.cache = set_.sdPages_;  // the set's while a miss has one (usePages())
  // Flash mode: the file, not the CPac after it. SD mode: the whole block, whose directory places its CPac.
  *bytes = s.onCard ? FontBytes(mapped, s.bytes, &s.sd) : FontBytes(mapped, s.fileBytes);
  return true;
}

// A style's shaping tables where its block is mapped now: the store maps one block at a time, every family's, so the
// base is asked for again on every use (ShapingFace::current()).
class TtfFont::FileShapingFace final : public ShapingFace {
 public:
  FileShapingFace(FlashGlyphStore& store, const Style& style) : store_(store), style_(style) {}

 protected:
  const uint8_t* map() override {
    checkLock();  // the store's mappings are RenderLock's, as a glyph lookup's are
    return store_.mapStyle(style_.block);
  }
  bool tables(const uint8_t* base, ot::FaceTables* out) override {
    return ttf::shapingTables(base, style_.bytes, style_.onCard ? 0 : style_.fileBytes, out);
  }

 private:
  FlashGlyphStore& store_;
  const Style& style_;
};

ShapingFace* TtfFont::shapingFace(const uint8_t style, bool* const refused) {
  if (!draws(style)) return nullptr;
  checkLock();
  Style& file = *styleAt(style);
  if (!file.shaping) {
    // 130 B on the C3 (the face's views and the mapping it was read at): made for a section build, freed after it.
    file.shaping = makeUniqueNoThrow<FileShapingFace>(set_.store_, file);
    if (!file.shaping) {
      // Said apart from a style that cannot shape: a layout without this face is not what the font draws.
      LOG_ERR("TTF", "OOM: family %u style %u's shaping face", family_, style);
      if (refused != nullptr) *refused = true;
    }
  }
  return file.shaping.get();
}

void TtfFont::releaseShapingFaces() {
  for (uint8_t s = 0; s < styleCount_; ++s) styles_[s].shaping.reset();
}

const EpdGlyph* TtfFont::glyph(Size& size, const uint8_t style, const uint32_t codepoint) {
  if (!draws(style) || size.ppem == 0) return nullptr;
  if (utf8IsDefaultIgnorable(codepoint)) return &kIgnorable;
  uint32_t key = 0;
  const bool haveKey = storeKey(size, style, codepoint, &key);
  if (haveKey) {
    const EpdGlyph* stored = nullptr;
    switch (set_.store_.find(key, &stored)) {
      case Lookup::Found:
        ++hits_;
        return stored;
      case Lookup::NoGlyph:
        if (codepoint != REPLACEMENT_GLYPH) return nullptr;
        // A store from before hasNoGlyph() holds this mark for good: a slot is written once and find() stops at it, so
        // a record behind it could never be found. Drawn into the ring each time, and nothing goes to the store.
        return render(size, style, codepoint, false, key);
      case Lookup::NotStored:
        break;
    }
  }
  return render(size, style, codepoint, haveKey, key);
}

bool TtfFont::hasGlyph(Size& size, const uint8_t style, const uint32_t codepoint) {
  if (!draws(style) || size.ppem == 0) return false;
  if (codepoint == REPLACEMENT_GLYPH || utf8IsDefaultIgnorable(codepoint)) return true;  // as glyph() has it
  uint32_t key = 0;
  const bool haveKey = storeKey(size, style, codepoint, &key);
  if (haveKey) {
    const EpdGlyph* stored = nullptr;
    const Lookup found = set_.store_.find(key, &stored);
    if (found != Lookup::NotStored) return found == Lookup::Found;
  }
  checkLock();
  FontBytes bytes;
  if (!fontBytes(style, &bytes)) return true;  // cannot tell (GlyphProvider::hasGlyph)
  const Style& drawn = *styleAt(style);
  const uint16_t index = drawn.ligatures.glyphFor(bytes, drawn.face, codepoint);
  if (bytes.ioError() || !hasNoGlyph(index, codepoint)) return true;
  // Marked, as render() does: the next ask is one lookup in the store.
  if (haveKey && !set_.ringMode_) set_.noteCommit(set_.store_.markNoGlyph(key));
  return false;
}

const EpdGlyph* TtfFont::render(const Size& size, const uint8_t style, const uint32_t codepoint, const bool haveKey,
                                const uint32_t key) {
  checkLock();
  FontBytes bytes;
  if (!fontBytes(style, &bytes)) return nullptr;
  TtfFontSet& set = set_;
  const Style& drawn = *styleAt(style);
  const ttf::Face& face = drawn.face;
  const uint16_t index = drawn.ligatures.glyphFor(bytes, face, codepoint);
  if (hasNoGlyph(index, codepoint)) {
    // The font has no glyph for it. An I/O error is not an answer (SD mode): ask again next time.
    if (haveKey && !set.ringMode_ && !bytes.ioError()) set.noteCommit(set.store_.markNoGlyph(key));
    return nullptr;
  }
  // A glyph to draw: in what the set's first miss makes (spec 5.3).
  const TtfFontSet::MissScope miss(set);
  if (!miss.ready()) {
    set.noMemory(codepoint);
    return nullptr;
  }
  glyph_miss::noteDrawn();
  EpdGlyph metrics{};
  const ttf::Status loaded = load(bytes, face, index, size, style, codepoint, &metrics);
  if (loaded != ttf::Status::Ok) {
    set.failed(style, codepoint, loaded, haveKey, key);
    return nullptr;
  }
  ++renders_;
  if (haveKey && !set.ringMode_ && glyphstore::recordBytes(metrics.dataLength) <= set.batchCapacity()) {
    // Drawn straight into a one-record batch in the output region, then stored.
    GlyphBatch batch(set.rasterizer_.output(), set.batchCapacity());
    uint8_t* bitmap = batch.add(key, metrics);
    if (bitmap) {
      const ttf::Status drawn = set.rasterizer_.rasterize(bitmap);
      if (drawn != ttf::Status::Ok) {
        batch.dropLast();
        set.failed(style, codepoint, drawn, haveKey, key);
        return nullptr;
      }
      const Commit committed = set.store_.commit(batch);
      const EpdGlyph* stored = nullptr;
      if (committed == Commit::Stored && set.store_.find(key, &stored) == Lookup::Found) return stored;
      set.noteCommit(committed);
    }
  }
  return set.drawToRing(metrics);
}

// The rasterizer's load(), then embolden(), fit() and slant() as the style, the size and its Font Weight, and
// `codepoint`'s script ask (spec 7.2, 7.4; TtfStemFit.h; docs/design/font-weight.md), for a glyph EpdGlyphRef can
// place. Fitted after the emboldening, so the fitter sees the bold stems and gaps; before the slant, whose shear keeps
// the fitted rows. A glyph that these make too large (the output region's cap, the box or advance limits, EpdGlyphRef's
// 8-bit offsets), though its file's glyph fits, is drawn without the weight, then without the slant, then without the
// emboldening too, rather than missing; each form unfitted when only the fitting's moves keep it from fitting. A
// Transient stays so.
ttf::Status TtfFont::load(FontBytes& bytes, const ttf::Face& face, const uint16_t index, const Size& size,
                          const uint8_t style, const uint32_t codepoint, EpdGlyph* metrics) {
  ttf::Rasterizer& rasterizer = set_.rasterizer_;
  const bool fit = fitsStems(size.ppem);
  bool bold = emboldened(style);
  bool slant = slanted(style);
  uint8_t weight = size.weight;
  bool fileLoads = true;
  const auto draw = [&](const ttf::StemFitReferences* references) {
    ttf::Status loaded = rasterizer.load(bytes, face, index, size.ppem, metrics);
    if (loaded != ttf::Status::Ok) {
      fileLoads = false;  // no form of it will
      return loaded;
    }
    if (bold || weight > 0) {
      const bool kept = weight > 0 && keepsAdvance(codepoint, metrics->advanceX, size.ppem);
      loaded = rasterizer.embolden(ttf::drawnStrength(size.ppem, bold, weight, kept), metrics);
    }
    // The x axis stays for a slanted style: the shear would move the fitted columns off the grid again.
    if (references && loaded == ttf::Status::Ok) loaded = rasterizer.fit(*references, !face.italic && !slant, metrics);
    if (slant && loaded == ttf::Status::Ok) loaded = rasterizer.slant(metrics);
    return placeable(loaded, *metrics);
  };
  ttf::StemFitReferences references;
  const ttf::FitScript script = fitScriptFor(codepoint);
  for (;;) {
    bool fitted = fit;
    if (fit) {  // measured as heavy as the glyph is drawn: again once the weight or the emboldening goes
      const ttf::Status measured = set_.fitReferences(bytes, face, size.ppem, bold, weight, script, &references);
      if (measured != ttf::Status::Ok) return measured;
      fitted = references.fits;
    }
    ttf::Status loaded = draw(fitted ? &references : nullptr);
    if (loaded == ttf::Status::Unsupported && fileLoads && fitted) loaded = draw(nullptr);
    if (!fileLoads || loaded != ttf::Status::Unsupported || (weight == 0 && !bold && !slant)) return loaded;
    if (weight > 0) {
      weight = 0;  // the Font Weight first: the style still shows
    } else if (slant) {
      slant = false;  // upright next
    } else {
      bold = false;  // then the file's own weight
    }
  }
}

// The fitter's references for `script`'s glyphs, measured as the style draws its glyphs (emboldened when it is, and at
// the Font Weight), once per face, size, weight and script while fits_ keeps them: the glyph to draw is loaded after
// them, since both use the scratch block. Default: the standard widths and x-height row from the face's 'o'
// (design 2.12); a face without an 'o', or whose 'o' does not load, fits by its OS/2 lines alone. A shaped script: from
// its own characters (2.13); Unfitted, none. Only an SD read that failed is not an answer: the glyph is tried again
// later.
ttf::Status TtfFontSet::fitReferences(FontBytes& bytes, const ttf::Face& face, const uint32_t ppem26_6, const bool bold,
                                      const uint8_t weight, const ttf::FitScript script,
                                      ttf::StemFitReferences* references) {
  if (script == ttf::FitScript::Unfitted) {  // nothing to measure, and no entry to take
    *references = ttf::StemFitReferences{};
    references->fits = false;
    return ttf::Status::Ok;
  }
  for (const FitEntry& entry : fits_) {
    if (entry.face == face.stamp && entry.ppem == ppem26_6 && entry.bold == bold && entry.weight == weight &&
        entry.script == script) {
      *references = entry.references;
      return ttf::Status::Ok;
    }
  }
  const ttf::Strength strength = ttf::drawnStrength(ppem26_6, bold, weight);
  ttf::StemFitReferences measured;
  if (script == ttf::FitScript::Default) {
    measured = ttf::stemFitLines(face, ppem26_6, strength.y);
    const uint16_t o = ttf::glyphIndex(bytes, face, 'o');
    if (bytes.ioError()) return ttf::Status::Transient;
    if (o != 0) {
      EpdGlyph metrics{};
      ttf::Status loaded = rasterizer_.load(bytes, face, o, ppem26_6, &metrics);
      if (loaded == ttf::Status::Ok && strength.any()) loaded = rasterizer_.embolden(strength, &metrics);
      if (loaded == ttf::Status::Transient) return loaded;
      if (rasterizer_.measureStemFit(&measured) != ttf::Status::Ok) return ttf::Status::Transient;
    }
  } else {
    const ttf::Status loaded = rasterizer_.measureScript(bytes, face, ppem26_6, strength, script, &measured);
    if (loaded != ttf::Status::Ok) return loaded;
  }
  FitEntry& entry = fits_[nextFit_];
  nextFit_ = static_cast<uint8_t>((nextFit_ + 1) % kFitEntries);
  entry.face = face.stamp;
  entry.ppem = static_cast<uint16_t>(ppem26_6);  // at most kStemFitMaxPpem26_6
  entry.bold = bold;
  entry.weight = weight;
  entry.script = script;
  entry.references = measured;
  *references = measured;
  return ttf::Status::Ok;
}

int8_t TtfFont::kerning(const Size& size, const uint8_t drawn, const uint32_t left, const uint32_t right) {
  Style* const found = styleAt(drawn);
  if (!found || !found->present || !found->kerning.any() || size.ppem == 0) return 0;
  Style& s = *found;
  // A synthetic style kerns as its file does, with the file's style's pairs: every glyph is the same amount wider
  // (bold, and a Font Weight) or unchanged (italic: the shear keeps the advance).
  const uint8_t style = source_[drawn];
  FlashGlyphStore& store = set_.store_;
  // The store keys a pair by its codepoints (BMP only) and keeps font units, so every size shares it.
  const bool storable = left <= 0xFFFF && right <= 0xFFFF;
  int16_t units = 0;
  if (!storable || !store.isOpen() ||
      !store.findPair(static_cast<uint16_t>(left), static_cast<uint16_t>(right), family_, style, &units)) {
    if (s.knownUncovered(left)) return 0;  // without touching the font: no remap of another style
    checkLock();
    FontBytes bytes;
    if (!fontBytes(style, &bytes)) return 0;
    const uint16_t l = s.ligatures.glyphFor(bytes, s.face, left);
    const uint16_t r = l != 0 ? s.ligatures.glyphFor(bytes, s.face, right) : 0;
    const bool looked = l != 0 && r != 0;
    bool covered = false;
    const int32_t value = looked ? s.kerning.pair(bytes, s.face, l, r, &covered) : 0;
    ++kernLookups_;
    if (bytes.ioError()) return 0;  // SD mode: not an answer, ask again
    units = static_cast<int16_t>(value < INT16_MIN ? INT16_MIN : value > INT16_MAX ? INT16_MAX : value);
    // A left glyph that kerns with nothing costs no slot (spec 8.1): the CJK repertoire would fill the index. It is
    // remembered instead, as is a left code point the face has no glyph for (a fallback face asks for every word
    // of a script the body font lacks); whatever the right glyph, coverage depends on the left one only.
    if (!covered) {
      if (l == 0 || looked) s.markUncovered(left);
      return 0;
    }
    if (storable && !set_.ringMode_) {
      store.storePair(static_cast<uint16_t>(left), static_cast<uint16_t>(right), family_, style, units);
    }
  }
  // Font units to 4.4 pixels at this size, rounded, clamped like the converter's kern matrix.
  const int64_t num = static_cast<int64_t>(units) * size.ppem;  // 26.6 ppem: units * ppem / upem * 16
  const int64_t den = 4 * static_cast<int64_t>(s.face.unitsPerEm);
  const int64_t value = (num >= 0 ? num + den / 2 : num - den / 2) / den;
  return static_cast<int8_t>(value < INT8_MIN ? INT8_MIN : value > INT8_MAX ? INT8_MAX : value);
}

bool TtfFont::ownsBitmap(const EpdGlyph* glyph, const uint8_t*& bitmap) const { return set_.ownsBitmap(glyph, bitmap); }

void TtfFont::prefetch(Size& size, const uint8_t style, const char* utf8Text) {
  TtfFontSet& set = set_;
  if (!utf8Text || !draws(style) || set.ringMode_) return;
  uint32_t key = 0;
  if (!storeKey(size, style, 0, &key)) return;
  checkLock();
  FontBytes bytes;
  if (!fontBytes(style, &bytes)) return;
  const Style& drawn = *styleAt(style);
  const ttf::Face& face = drawn.face;
  FlashGlyphStore& store = set.store_;
  TtfFontSet::Pending* const pending = set.pending_;

  // The text's codepoints that are not stored yet, each once. One family and style a call, so the style block is
  // mapped once for the whole batch however the page mixes families (spec 11.1).
  uint8_t count = 0;
  uint32_t asciiSeen[4] = {};
  const auto* text = reinterpret_cast<const unsigned char*>(utf8Text);
  while (count < TtfFontSet::kPrefetchGlyphs) {
    const uint32_t cp = utf8NextCodepoint(&text);
    if (cp == 0) break;
    if (cp < 0x80) {
      if (asciiSeen[cp >> 5] & (1u << (cp & 31))) continue;
      asciiSeen[cp >> 5] |= 1u << (cp & 31);
    }
    if (utf8IsDefaultIgnorable(cp)) continue;
    key = glyphstore::makeKey(cp, style, size.index);
    if (store.find(key, nullptr) != Lookup::NotStored) continue;
    if (std::any_of(pending, pending + count, [cp](const TtfFontSet::Pending& p) { return p.codepoint == cp; })) {
      continue;
    }
    const uint16_t index = drawn.ligatures.glyphFor(bytes, face, cp);
    if (hasNoGlyph(index, cp)) {
      if (!bytes.ioError()) set.noteCommit(store.markNoGlyph(key));
      if (set.ringMode_) return;
      continue;
    }
    pending[count++] = {cp, index};
  }
  renderPending(size, style, count, bytes);
}

void TtfFont::prefetchGlyphs(Size& size, const uint8_t style, const uint16_t* glyphs, const size_t count) {
  TtfFontSet& set = set_;
  if (!glyphs || !draws(style) || set.ringMode_) return;
  uint32_t key = 0;
  if (!storeKey(size, style, 0, &key)) return;
  checkLock();
  FontBytes bytes;
  if (!fontBytes(style, &bytes)) return;
  const Style& drawn = *styleAt(style);
  FlashGlyphStore& store = set.store_;
  TtfFontSet::Pending* const pending = set.pending_;

  // The glyphs not stored yet, each once, as prefetch() collects a text's.
  uint8_t found = 0;
  for (size_t i = 0; i < count && found < TtfFontSet::kPrefetchGlyphs; ++i) {
    const uint32_t cp = glyph_key::of(glyphs[i]);
    key = glyphstore::makeKey(cp, style, size.index);
    if (store.find(key, nullptr) != Lookup::NotStored) continue;
    if (std::any_of(pending, pending + found, [cp](const TtfFontSet::Pending& p) { return p.codepoint == cp; })) {
      continue;
    }
    const uint16_t index = drawn.ligatures.glyphFor(bytes, drawn.face, cp);
    if (index == 0) {
      if (!bytes.ioError()) set.noteCommit(store.markNoGlyph(key));
      if (set.ringMode_) return;
      continue;
    }
    pending[found++] = {cp, index};
  }
  renderPending(size, style, found, bytes);
}

void TtfFont::renderPending(const Size& size, const uint8_t style, const uint8_t count, FontBytes& bytes) {
  if (count == 0) return;
  TtfFontSet& set = set_;
  const ttf::Face& face = styleAt(style)->face;
  FlashGlyphStore& store = set.store_;
  TtfFontSet::Pending* const pending = set.pending_;
  // Glyphs to draw, in what the set's first miss makes (spec 5.3). Without it the lookups ask again, one by one.
  const TtfFontSet::MissScope miss(set);
  if (!miss.ready()) return;
  glyph_miss::noteDrawn();

  // In glyph order, which is file order: in SD mode the outline reads then move forward through the file.
  std::sort(pending, pending + count,
            [](const TtfFontSet::Pending& a, const TtfFontSet::Pending& b) { return a.glyph < b.glyph; });
  GlyphBatch batch(set.rasterizer_.output(), set.batchCapacity());
  for (uint8_t i = 0; i < count && !set.ringMode_; ++i) {
    const TtfFontSet::Pending& p = pending[i];
    const uint32_t key = glyphstore::makeKey(p.codepoint, style, size.index);
    EpdGlyph metrics{};
    const ttf::Status loaded = load(bytes, face, p.glyph, size, style, p.codepoint, &metrics);
    if (loaded != ttf::Status::Ok) {
      set.failed(style, p.codepoint, loaded, true, key);
      continue;
    }
    if (glyphstore::recordBytes(metrics.dataLength) > set.batchCapacity()) continue;  // drawn from the ring when used
    uint8_t* bitmap = batch.add(key, metrics);
    if (!bitmap) {
      set.noteCommit(store.commit(batch));
      if (set.ringMode_) break;
      bitmap = batch.add(key, metrics);
      if (!bitmap) continue;
    }
    const ttf::Status drawn = set.rasterizer_.rasterize(bitmap);
    if (drawn != ttf::Status::Ok) {
      batch.dropLast();
      set.failed(style, p.codepoint, drawn, true, key);
      continue;
    }
    ++renders_;
    if (hooks.yield) hooks.yield();
  }
  if (!set.ringMode_) set.noteCommit(store.commit(batch));
}
