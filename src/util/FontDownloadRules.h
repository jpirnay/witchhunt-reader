#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "FontCatalog.h"

// What the Font Manager and the web font API check of a font download, apart from the card so the host can test it:
// which kind of file a manifest names, what a downloaded file of that kind starts with, whether the card has room for
// the download, and whether a family already on the card is being updated.
namespace FontDownloadRules {

enum class FileKind : uint8_t { Unknown, Cpfont, TrueType, OpenTypeCff, HyphenationPack, LanguagePack };

// By the name's extension, in any case.
inline FileKind kindOf(const char* name) {
  const size_t len = name ? strlen(name) : 0;
  const auto endsWith = [&](const char* ext) {
    const size_t n = strlen(ext);
    if (len < n) return false;
    for (size_t i = 0; i < n; ++i) {
      char c = name[len - n + i];
      if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
      if (c != ext[i]) return false;
    }
    return true;
  };
  if (endsWith(".cpfont")) return FileKind::Cpfont;
  if (endsWith(".ttf")) return FileKind::TrueType;
  if (endsWith(".otf")) return FileKind::OpenTypeCff;
  if (endsWith(".cphyph")) return FileKind::HyphenationPack;
  if (endsWith(".cplang")) return FileKind::LanguagePack;
  return FileKind::Unknown;
}

// By a manifest's `format` value: "cpfont", "ttf" or "otf", exactly, or "uipack": a CJK UI pack
// (CjkUiPacks.h), .cpfont files the interface draws from and no reading font, "hyphenation": one language's
// hyphenation pack (HyphenationPack.h), installed beside the fonts in /.crosspoint/hyphenation/, or "language": one UI
// language's strings (LangPack.h), installed into /.crosspoint/lang/. A firmware from before any of them skips the
// family, as any reader skips a format it does not know.
inline FileKind kindOfFormat(const char* value, const size_t len) {
  if (!value) return FileKind::Unknown;
  const auto is = [&](const char* word) { return strlen(word) == len && memcmp(value, word, len) == 0; };
  if (is("cpfont") || is("uipack")) return FileKind::Cpfont;
  if (is("ttf")) return FileKind::TrueType;
  if (is("otf")) return FileKind::OpenTypeCff;
  if (is("hyphenation")) return FileKind::HyphenationPack;
  if (is("language")) return FileKind::LanguagePack;
  return FileKind::Unknown;
}

// A .ttf or .otf file: drawn by the TrueType engine as it is, at every size.
constexpr bool isOutline(const FileKind kind) { return kind == FileKind::TrueType || kind == FileKind::OpenTypeCff; }

// What a web upload of `name` puts into a family folder, by its name as discovery reads it
// (SdCardFontRegistry::scanDirectory): a .ttf or .otf file in any case, a .cpfont file with the lower-case extension
// discovery takes. Unknown for any other file: a pack, a WOFF, a collection.
inline FileKind uploadKindOf(const char* name) {
  const FileKind kind = kindOf(name);
  if (isOutline(kind)) return kind;
  static constexpr char kCpfont[] = ".cpfont";
  if (kind == FileKind::Cpfont && strcmp(name + strlen(name) - (sizeof kCpfont - 1), kCpfont) == 0) return kind;
  return FileKind::Unknown;
}

// Whether an upload of a file of `kind` may join a family folder that holds .cpfont fonts (`holdsCpfont`) or .ttf and
// .otf files (`holdsOutline`). Discovery reads a folder with a .cpfont font as a .cpfont family, whatever else it
// holds: a .ttf beside one would never be drawn, and a .cpfont put beside .ttf files would hide them. So the two
// kinds never share a folder; a new or empty one takes either.
constexpr bool joinsFolder(const FileKind kind, const bool holdsCpfont, const bool holdsOutline) {
  if (isOutline(kind)) return !holdsCpfont;
  return kind == FileKind::Cpfont && !holdsOutline;
}

// The bytes headOk() reads.
constexpr size_t kHeadBytes = 8;

// Whether a file of `kind` starts as it must: a .cpfont with its magic, a .ttf with TrueType outlines (sfnt version
// 0x00010000 or 'true'), an .otf with CFF outlines ('OTTO'), a .cphyph with a CPHY version 1 header, a .cplang with a
// CPLG version 1 one. A collection
// ('ttcf') and WOFF are files of no kind the reader draws.
inline bool headOk(const FileKind kind, const uint8_t* head, const size_t len) {
  if (len < kHeadBytes) return false;
  if (kind == FileKind::Cpfont) return memcmp(head, "CPFONT\0\0", kHeadBytes) == 0;
  if (kind == FileKind::TrueType) {
    return memcmp(head, "\x00\x01\x00\x00", 4) == 0 || memcmp(head, "true", 4) == 0;
  }
  if (kind == FileKind::OpenTypeCff) return memcmp(head, "OTTO", 4) == 0;
  if (kind == FileKind::HyphenationPack) return memcmp(head, "CPHY", 4) == 0 && head[4] == 1;
  if (kind == FileKind::LanguagePack) return memcmp(head, "CPLG", 4) == 0 && head[4] == 1;
  return false;
}

// Room beyond the files themselves: the manifest and the font list, written beside them, and the card's
// cluster slack on a family's files.
constexpr uint64_t kSpaceMarginBytes = 1024 * 1024;

// Whether a card with `freeBytes` free can take a download of `downloadBytes`. Checked before the first file, so a
// family the card cannot hold fails at once rather than at 90%.
constexpr bool fits(const uint64_t freeBytes, const uint64_t downloadBytes) {
  return freeBytes >= downloadBytes + kSpaceMarginBytes;
}

// Whether downloading a family is an update of what the card holds, from the counts of the manifest's files: `same`
// are on the card at their manifest size, `changed` at another size (a pack's also at its size with another CRC:
// FontInstaller::countFiles), `absent` missing. A folder holding none of them is someone else's family of that name,
// not an update.
// Two accepted limits: a reader's own file with a manifest file name but other bytes counts as an update and is
// replaced; a hosted family whose files are all renamed is never offered an update (never rename hosted files: ship a
// renamed set as a new family).
constexpr bool isUpdate(const size_t same, const size_t changed, const size_t absent) {
  return changed > 0 || (absent > 0 && same > 0);
}

// "Download all" on the device, and the web's "all" with updates: a family that is not on the card and says it
// belongs. An update to an installed family is the caller's `|| catalog.hasUpdate(family)`.
inline bool downloadAllTakes(const FontCatalog& catalog, const size_t family) {
  return !catalog.installed(family) && catalog.inDownloadAll(family);
}

// "Update all" on the device: an installed family with an update. With `packsOnly`, the language and hyphenation packs
// among them alone, which Check for updates counts and has the Font Manager update.
inline bool updateAllTakes(const FontCatalog& catalog, const size_t family, const bool packsOnly) {
  return catalog.installed(family) && catalog.hasUpdate(family) && (!packsOnly || catalog.pack(family));
}

// The web Font Manager's lists of the catalog: Language packs holds the packs (FontCatalog::pack()) and the CJK
// interface packs (`interfacePack`: cjk_ui_pack::isFamily()), which are no reading fonts either; Fonts holds every
// other family. All is both, the one list of the page before them.
enum class WebList : uint8_t { All, Fonts, Packs };

// What the web's "Download all updates" takes in `list`: among the fonts, a missing family Download all takes and
// every update; among the packs, the updates alone, since a pack is for one language and none is fetched unasked.
// All: both, as the page before the two lists asked.
inline bool webAllTakes(const FontCatalog& catalog, const size_t family, const bool interfacePack, const WebList list) {
  const bool inPacks = catalog.pack(family) || interfacePack;
  if (list == WebList::Packs) return inPacks && updateAllTakes(catalog, family, /*packsOnly=*/false);
  if (list == WebList::Fonts && inPacks) return false;
  return downloadAllTakes(catalog, family) || catalog.hasUpdate(family);
}

// What the Font Manager's two action rows offer: "Download all" and "Update all", the families each takes and their
// bytes. Counted as the list goes to the card, and kept up a family at a time: remove() it with the flags it was
// counted with, add() it with its new ones.
struct ListTotals {
  size_t downloads = 0;
  size_t downloadBytes = 0;
  size_t updates = 0;
  size_t updateBytes = 0;

  void add(const FontCatalog& one) { count(one, true); }
  void remove(const FontCatalog& one) { count(one, false); }

 private:
  void count(const FontCatalog& one, const bool in) {
    const auto change = [in](size_t& total, const size_t by) { total = in ? total + by : total - by; };
    if (downloadAllTakes(one, 0)) {
      change(downloads, 1);
      change(downloadBytes, one.totalSize(0));
    } else if (updateAllTakes(one, 0, /*packsOnly=*/false)) {
      change(updates, 1);
      change(updateBytes, one.totalSize(0));
    }
  }
};

}  // namespace FontDownloadRules
