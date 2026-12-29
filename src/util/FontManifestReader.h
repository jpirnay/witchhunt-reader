#pragma once

#include <HalStorage.h>

#include <cstddef>
#include <cstdint>
#include <string>

#include "FontCatalog.h"

// Where the Font Manager and the web font API fetch the manifest. fonts-v3.json lists every hosted family, each with
// its format; fonts.json lists the .cpfont families alone, for firmware that reads versions 1 and 2 only
// (scripts/generate-font-manifest.py writes both).
#ifndef FONT_MANIFEST_URL
#define FONT_MANIFEST_URL \
  "https://raw.githubusercontent.com/jpirnay/witchhunt-reader/master/assets/sd-fonts/fonts-v3.json"
#endif

struct FontManifestFile;
struct FontManifestCallbacks;

enum class FontManifestStatus : uint8_t { Ok, Invalid, UnsupportedVersion, OutOfMemory };

// Reads the downloaded font manifest family by family: the part the Font Manager (FontDownloadActivity), Check for
// updates and the web font API (CrossPointWebServer) share.
//
// The file is streamed through FontManifestParser a block at a time; a whole-document parse of the 24 KB manifest of
// the time aborted the X3 for want of heap. Neither the document nor its families are held: what a read takes is the
// parser and one family's block, however long the manifest is. Two passes: the first checks the document and finds the
// largest family, so nothing is handed over from a manifest that is rejected; the second builds each family in a block
// of that size and hands it over. Each family is checked when it closes, as a whole-document parse checked it: its
// name, then its file names in order. The first that fails is logged (in the second pass) and the family left out. A
// family of a format this reader does not know (version 3 names each family's) is left out the same way, and so is one
// with a file that is not of its format.
class FontManifestReader {
 public:
  using NameCheck = bool (*)(const char* name);

  // A family name this long or longer is rejected without asking the check. FontInstaller allows 31.
  static constexpr size_t FAMILY_NAME_BUF_SIZE = 64;

  // `takesPacks`: the hyphenation packs (format "hyphenation") and the UI language packs (format "language") are read
  // too. The Font Manager and the web font API install them; a reader that installs fonts alone leaves them out as
  // formats it does not know.
  FontManifestReader(const char* logTag, NameCheck familyNameOk, NameCheck fileNameOk, bool takesPacks = false)
      : logTag(logTag), familyNameOk(familyNameOk), fileNameOk(fileNameOk), takesPacks(takesPacks) {}

  FontManifestReader(const FontManifestReader&) = delete;
  FontManifestReader& operator=(const FontManifestReader&) = delete;

  // What forEachFamily() hands over, in order.
  struct FamilyVisitor {
    void* ctx = nullptr;
    // The document passed its check: the families follow, each in a block of `largestBlock` bytes at most
    // (FontCatalog::blockBytes()). Called once, before the first of them.
    void (*checked)(void* ctx, size_t largestBlock) = nullptr;
    // One family the manifest keeps, alone in `family` (index 0). It is the reader's for the call only, unless the
    // visitor swaps it out.
    void (*family)(void* ctx, FontCatalog& family) = nullptr;
  };

  // Reads `file` from its start and hands its families over. On Ok, `baseUrl` is the manifest's; otherwise it is left
  // empty. OutOfMemory: the parser or a family's block could not be allocated, or a family is too large for one. A
  // failure in the second pass comes after `checked` and some families.
  FontManifestStatus forEachFamily(HalFile& file, const FamilyVisitor& visitor, std::string& baseUrl);

  // Why forEachFamily() did not return Ok, for the log.
  const char* failure() const { return failureReason; }
  // The manifest's version, once the document has been checked; 0 if it gives none.
  int version() const { return manifestVersion; }

 private:
  struct Work;

  bool fail(const char* why) {
    failureReason = why;
    return false;
  }
  bool feedFile(HalFile& file);
  static FontManifestCallbacks parserCallbacks(FontManifestReader* reader);

  void familyBegin();
  void familyName(const char* value, size_t len);
  void familyDescription(const char* value, size_t len);
  void familyFormat(const char* value, size_t len);
  void familyInDownloadAll(bool value);
  void fileEntry(const FontManifestFile& f);
  void familyEnd();
  bool keepOrDrop();
  void familyCounted();
  void familyBuilt();

  const char* logTag;
  NameCheck familyNameOk;
  NameCheck fileNameOk;
  bool takesPacks;

  // These live only inside forEachFamily(). `visitor` is set for the second pass.
  Work* work = nullptr;
  FontCatalog::Builder* builder = nullptr;
  const FamilyVisitor* visitor = nullptr;

  const char* failureReason = nullptr;
  int manifestVersion = 0;
};
