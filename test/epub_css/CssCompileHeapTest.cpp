// What compiling a book's stylesheets takes of a heap as small as the X3's at a first open. The compile kept each
// selector's text in a map: 700 rules with ordinary class names used up what was free, and a plain operator new that
// is refused restarts the reader (-fno-exceptions). Seen on the X3, 2026-12-26: at 800 rules while they were read, at
// 700 while the cache was written, and again at every open, since no cache was left.
#include <Arduino.h>
#include <BuildArena.h>
#include <HalStorage.h>
#include <esp_heap_caps.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <new>
#include <random>
#include <string>

#include "../../lib/Epub/Epub/css/CssParser.h"

namespace {
// Free on the X3 after book.bin was written, before the first stylesheet is read.
constexpr size_t kFirstOpen = 64900;
constexpr size_t kBlockHeader = 4;  // the device's allocator puts one before each block

// The heap operator new hands out from while a Heap stands.
struct Model {
  bool on = false;
  size_t free = 0;
  size_t largest = 0;
  size_t lowest = 0;
  size_t restarts = 0;      // plain operator new, refused
  size_t firstRefused = 0;  // its size
  size_t blocks = 0;
} model;

struct alignas(std::max_align_t) Prefix {
  size_t cost;  // 0: not from the model
};

void report() {
  g_hostFreeHeap = model.free;
  g_hostLargestFreeBlock = std::min(model.free, model.largest);
}

void* take(const size_t bytes, const bool mayFail) {
  size_t cost = model.on ? ((bytes + 3) & ~size_t{3}) + kBlockHeader : 0;
  if (cost > model.free || (cost > 0 && bytes > model.largest)) {
    if (mayFail) return nullptr;
    if (model.restarts++ == 0) model.firstRefused = bytes;
    cost = 0;  // served all the same, so that the test can go on and say so
  }
  auto* const prefix = static_cast<Prefix*>(std::malloc(sizeof(Prefix) + bytes));
  if (prefix == nullptr) std::abort();
  prefix->cost = cost;
  if (cost > 0) {
    model.free -= cost;
    model.lowest = std::min(model.lowest, model.free);
    ++model.blocks;
    report();
  }
  return prefix + 1;
}

void give(void* const p) {
  if (p == nullptr) return;
  Prefix* const prefix = static_cast<Prefix*>(p) - 1;
  if (model.on && prefix->cost > 0) {
    model.free += prefix->cost;
    report();
  }
  std::free(prefix);
}

class Heap {
 public:
  explicit Heap(const size_t free, const size_t largest = SIZE_MAX) {
    model = {true, free, largest, free, 0, 0, 0};
    report();
  }
  ~Heap() { model.on = false; }  // the stub's own figures come back with the two members
  Heap(const Heap&) = delete;
  Heap& operator=(const Heap&) = delete;

 private:
  HostFreeHeap free_{g_hostFreeHeap};
  HostLargestFreeBlock largest_{g_hostLargestFreeBlock};
};

// A book's cache folder with a stylesheet in it, gone with the test.
class Folder {
 public:
  Folder()
      : path_(std::filesystem::temp_directory_path() / ("css_compile_heap_" + std::to_string(std::random_device{}()))) {
    std::filesystem::create_directories(path_);
  }
  ~Folder() {
    std::error_code ec;
    std::filesystem::remove_all(path_, ec);
  }
  std::string path() const { return path_.string(); }
  std::string sheet(const std::string& css, const char* const name = "sheet.css") const {
    const std::string path = (path_ / name).string();
    std::ofstream(path, std::ios::binary) << css;
    return path;
  }

 private:
  std::filesystem::path path_;
};

// As Epub::parseCssFiles does it. False: no cache, and the next open compiles again.
bool compile(CssParser& parser, const std::string& sheet, BuildArena* const lent = nullptr) {
  if (!parser.beginCacheCompile()) return false;
  {
    FsFile file;
    if (Storage.openFileForRead("CSS", sheet.c_str(), file)) parser.appendCompiledFromStream(file);
  }
  return parser.endCacheCompile(lent);
}

// The book's own sheet, and one that stands before it and is read after it (Epub::parseCssFiles, a sheet over 128 KB).
bool compileWithLongSheet(CssParser& parser, const std::string& longSheet, const std::string& own) {
  if (!parser.beginCacheCompile()) return false;
  const CssParser::SheetPlace place = parser.keepPlaceForStylesheet("long.css");
  const auto read = [&parser](const std::string& path) {
    FsFile file;
    if (Storage.openFileForRead("CSS", path.c_str(), file)) parser.appendCompiledFromStream(file);
  };
  parser.setStylesheetPath("own.css");
  read(own);
  parser.setStylesheetPath("long.css", &place);
  read(longSheet);
  return parser.endCacheCompile();
}

std::string number(const size_t i) {
  const std::string digits = std::to_string(i);
  return std::string(4 - digits.size(), '0') + digits;
}
// 48 bytes of CSS a rule, its class as long as a publisher's.
std::string longName(const size_t i) { return "chapter-heading-" + number(i); }
std::string shortName(const size_t i) { return "c" + std::to_string(i); }

std::string sheetOf(const size_t rules, std::string (*const name)(size_t)) {
  std::string css;
  for (size_t i = 0; i < rules; ++i) {
    css += "." + name(i) + " { margin-top: " + std::to_string(i % 9 + 1) + "em; }     \n";
  }
  return css;
}

// Every rule of sheetOf, asked of a parser that has nothing but the cache.
size_t rulesRight(const std::string& folder, const size_t rules, std::string (*const name)(size_t)) {
  CssParser parser(folder);
  if (!parser.loadFromCache() || parser.ruleCount() != rules || parser.rulesTruncated()) return 0;
  size_t right = 0;
  for (size_t i = 0; i < rules; ++i) {
    const CssStyle style = parser.resolveStyle("p", name(i));
    right += style.hasMarginTop() && style.marginTop.value == CssLength::of(i % 9 + 1, 1, CssUnit::Em).value ? 1 : 0;
  }
  return right;
}
}  // namespace

void* operator new(const size_t bytes) { return take(bytes, false); }
void* operator new[](const size_t bytes) { return take(bytes, false); }
void* operator new(const size_t bytes, const std::nothrow_t&) noexcept { return take(bytes, true); }
void* operator new[](const size_t bytes, const std::nothrow_t&) noexcept { return take(bytes, true); }
void operator delete(void* p) noexcept { give(p); }
void operator delete[](void* p) noexcept { give(p); }
void operator delete(void* p, size_t) noexcept { give(p); }
void operator delete[](void* p, size_t) noexcept { give(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { give(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { give(p); }

// The two that restarted the X3 with ordinary class names, one below them, and with short names the first that did, one
// further on and the most a book can have.
TEST(CssCompileHeap, HoldsEveryRuleOfALongStylesheetAtAFirstOpen) {
  const struct {
    size_t rules;
    std::string (*name)(size_t);
  } sheets[] = {{600, longName},   {700, longName},   {800, longName},
                {1150, shortName}, {1450, shortName}, {1500, longName}};
  for (const auto& sheet : sheets) {
    SCOPED_TRACE(std::to_string(sheet.rules) + " rules like ." + sheet.name(7));
    const Folder folder;
    const std::string path = folder.sheet(sheetOf(sheet.rules, sheet.name));
    CssParser parser(folder.path());
    bool compiled = false;
    {
      const Heap heap(kFirstOpen);
      compiled = compile(parser, path);
    }
    std::printf("[ css      ] %zu rules: lowest free %zu of %zu B, %zu blocks\n", sheet.rules, model.lowest, kFirstOpen,
                model.blocks);
    EXPECT_EQ(0u, model.restarts) << "the first over " << model.firstRefused << " B";
    EXPECT_TRUE(compiled);
    EXPECT_EQ(sheet.rules, rulesRight(folder.path(), sheet.rules, sheet.name));
    EXPECT_GE(model.lowest, 24u * 1024);
  }
}

// From next to nothing to more than enough: the cache holds every rule, or there is none and the next open tries again.
// It is not kept with a part of them, as at the 1,500th rule: that would take the rest from the book for good.
TEST(CssCompileHeap, KeepsAllRulesOrNoCacheWhateverIsFree) {
  constexpr size_t kRules = 700;
  const Folder folder;
  const std::string path = folder.sheet(sheetOf(kRules, longName));
  size_t kept = 0;
  size_t refused = 0;
  for (size_t free = 6 * 1024; free <= kFirstOpen; free += 2 * 1024) {
    SCOPED_TRACE(std::to_string(free) + " B free");
    CssParser parser(folder.path());
    std::filesystem::remove(folder.path() + "/css_rules.cache");
    bool compiled = false;
    {
      const Heap heap(free);
      compiled = compile(parser, path);
      parser.clear();
    }
    EXPECT_EQ(0u, model.restarts) << "the first over " << model.firstRefused << " B";
    EXPECT_EQ(compiled, parser.hasCache());
    EXPECT_EQ(compiled ? kRules : 0, compiled ? rulesRight(folder.path(), kRules, longName) : 0);
    // Once it fits, more memory never makes it fail.
    EXPECT_TRUE(compiled || kept == 0);
    ++(compiled ? kept : refused);
  }
  EXPECT_GT(kept, 0u);
  EXPECT_GT(refused, 0u);
}

// The longest stylesheet a book's open reads, with all a compile keeps besides its rules: pictures, fonts, selectors
// with a combinator, @import. Epub::parseCssFiles starts it at 24 KB free, whatever its length is.
TEST(CssCompileHeap, TheLongestStylesheetNeverRestartsTheReader) {
  std::string css;
  for (size_t i = 0; i < 40; ++i) css += "@import url(\"styles/of/the/publisher/part-" + number(i) + ".css\");\n";
  for (size_t i = 0; i < 60; ++i) {
    css += "@font-face { font-family: \"A Family With A Long Name " + number(i) +
           "\"; src: url(../fonts/a-folder-of-its-own/font-file-" + number(i) + ".ttf); }\n";
  }
  for (size_t i = 0; css.size() < 127 * 1024; ++i) {
    css += "." + longName(i) + " { background-image: url(../images/ornaments/a-picture-behind-the-text-" + number(i) +
           ".png); }\ndiv." + longName(i) + " > p.first { text-indent: 1em; font-family: \"A Family " + number(i) +
           "\"; }\n";
  }
  const Folder folder;
  const std::string path = folder.sheet(css);
  size_t kept = 0;
  for (size_t free = 24 * 1024; free <= kFirstOpen; free += 4 * 1024) {
    SCOPED_TRACE(std::to_string(free) + " B free");
    CssParser parser(folder.path());
    std::filesystem::remove(folder.path() + "/css_rules.cache");
    {
      const Heap heap(free);
      kept += compile(parser, path) ? 1 : 0;
      parser.clear();
    }
    std::printf("[ css      ] %zu B free: lowest %zu, %s\n", free, model.lowest,
                parser.hasCache() ? "kept" : "no cache");
    EXPECT_EQ(0u, model.restarts) << "the first over " << model.firstRefused << " B";
  }
  EXPECT_GT(kept, 0u);
}

// The cache's index is one block, 8 B a rule. Enough is free in all, but not in one piece.
TEST(CssCompileHeap, WritesNoCacheWithoutABlockForItsIndex) {
  constexpr size_t kRules = 700;
  constexpr size_t kIndex = kRules * CssParser::CSS_INDEX_BYTES_PER_RULE;
  const Folder folder;
  const std::string path = folder.sheet(sheetOf(kRules, longName));
  for (const size_t largest : {kIndex - 8, kIndex + 64}) {
    SCOPED_TRACE(std::to_string(largest) + " B in one block");
    CssParser parser(folder.path());
    bool compiled = false;
    {
      const Heap heap(kFirstOpen, largest);
      compiled = compile(parser, path);
    }
    EXPECT_EQ(0u, model.restarts) << "the first over " << model.firstRefused << " B";
    EXPECT_EQ(largest > kIndex, compiled);
    EXPECT_EQ(largest > kIndex, parser.hasCache());
  }
  // A first open lends its framebuffer, and the index is written from there. (Loading it back at once then finds no
  // block, which costs this open its styles and nothing else.)
  std::filesystem::remove(folder.path() + "/css_rules.cache");
  BuildArena lent(52272);
  ASSERT_TRUE(lent.valid());
  CssParser parser(folder.path());
  {
    const Heap heap(kFirstOpen, 4096);
    compile(parser, path, &lent);
    parser.clear();
  }
  EXPECT_EQ(0u, model.restarts) << "the first over " << model.firstRefused << " B";
  EXPECT_EQ(0u, lent.used());
  EXPECT_EQ(kRules, rulesRight(folder.path(), kRules, longName));
}

// A selector declared again right after its rule adds to it, one declared again further on is a rule of its own. What
// tells them apart must not be the hash alone: these two class names share it.
TEST(CssCompileHeap, AddsToTheRuleBeforeOnlyWhatIsDeclaredForIt) {
  const auto hash = [](const std::string& selector) {  // CssParser::selectorHash
    uint32_t h = 2166136261u;
    for (const char c : selector) h = (h ^ static_cast<uint8_t>(c)) * 16777619u;
    return h;
  };
  ASSERT_EQ(hash(".bxmm"), hash(".note928030"));
  const Folder folder;
  const std::string path = folder.sheet(
      ".bxmm { font-weight: bold }\n.note928030 { font-style: italic }\n"
      ".a, .b, .c { font-weight: bold }\n.b { font-style: italic }\n.b, .a { text-align: center }\n"
      ".a { font-weight: normal }\n");
  CssParser parser(folder.path());
  ASSERT_TRUE(compile(parser, path));
  // .b of the third line and of the fourth are one rule, as is .b of the fifth. .a of the third is two rules before the
  // fifth line's, .a of the sixth right after it.
  EXPECT_EQ(6u, parser.ruleCount());
  const CssStyle first = parser.resolveStyle("p", "bxmm");
  EXPECT_EQ(CssFontWeight::Bold, first.fontWeight);
  EXPECT_FALSE(first.defined.fontStyle);
  const CssStyle second = parser.resolveStyle("p", "note928030");
  EXPECT_EQ(CssFontStyle::Italic, second.fontStyle);
  EXPECT_FALSE(second.defined.fontWeight);
  const CssStyle a = parser.resolveStyle("p", "a");
  EXPECT_EQ(CssFontWeight::Normal, a.fontWeight);
  EXPECT_EQ(CssTextAlign::Center, a.textAlign);
  const CssStyle b = parser.resolveStyle("p", "b");
  EXPECT_EQ(CssFontWeight::Bold, b.fontWeight);
  EXPECT_EQ(CssFontStyle::Italic, b.fontStyle);
  EXPECT_EQ(CssTextAlign::Center, b.textAlign);
}

// A book without a stylesheet (every text file) gets a cache of no rules, or each open would count as its first. That
// needs no framebuffer lent, and no block to speak of.
TEST(CssCompileHeap, WritesTheEmptyCacheOfABookWithoutRules) {
  for (const bool withSheet : {false, true}) {
    SCOPED_TRACE(withSheet ? "a stylesheet without a rule" : "no stylesheet");
    const Folder folder;
    const std::string path = folder.sheet("/* nothing */\n");
    CssParser parser(folder.path());
    bool compiled = false;
    {
      const Heap heap(kFirstOpen, 1024);
      if (withSheet) {
        compiled = compile(parser, path);
      } else {
        compiled = parser.beginCacheCompile() && parser.endCacheCompile();
      }
    }
    EXPECT_EQ(0u, model.restarts) << "the first over " << model.firstRefused << " B";
    EXPECT_TRUE(compiled);
    EXPECT_TRUE(parser.hasCache());
    CssParser later(folder.path());
    EXPECT_TRUE(later.loadFromCache());
    EXPECT_EQ(0u, later.ruleCount());
  }
}

// The rules are in the cache, but there is no block for them when they are asked for. That is not a cache to compile
// again (rulesRefused), and an element that goes without its rules is counted as one the low heap cost them.
TEST(CssCompileHeap, ALoadWithoutRoomIsToldFromACacheToCompileAgain) {
  constexpr size_t kRules = 700;
  constexpr size_t kIndex = kRules * CssParser::CSS_INDEX_BYTES_PER_RULE;
  const Folder folder;
  // The rules with a combinator are held apart from the index, in one block too.
  std::string css = sheetOf(kRules, longName);
  for (size_t i = 0; i < 100; ++i) css += "div." + longName(i) + " > p { text-indent: 1em }\n";
  {
    CssParser parser(folder.path());
    ASSERT_TRUE(compile(parser, folder.sheet(css)));
  }

  const auto styled = [](CssParser& parser) {
    parser.resetResolveStats();
    return parser.resolveStyle("p", longName(3)).hasMarginTop();
  };
  const auto expectRefused = [&styled](CssParser& parser) {
    EXPECT_FALSE(parser.loadFromCache());
    EXPECT_TRUE(parser.rulesRefused());
    EXPECT_TRUE(parser.hasCache());
    EXPECT_FALSE(styled(parser));
    EXPECT_GT(parser.getResolveStats().lowHeapSkips, 0u);
    EXPECT_FALSE(parser.isArenaResident());
  };
  CssParser parser(folder.path());
  for (const size_t largest : {kIndex - 8, size_t{1024}}) {  // no block for the index, none for the rules held apart
    SCOPED_TRACE(std::to_string(largest) + " B in one block");
    const Heap heap(kFirstOpen, largest);
    expectRefused(parser);
    EXPECT_EQ(0u, model.restarts) << "the first over " << model.firstRefused << " B";
  }
  for (const size_t lent : {kIndex - 8, size_t{1024}}) {
    SCOPED_TRACE(std::to_string(lent) + " B lent");
    BuildArena region(lent);
    ASSERT_TRUE(region.valid());
    parser.setIndexArena(&region);
    expectRefused(parser);
    parser.setIndexArena(nullptr);
  }

  // With the memory back it loads, and nothing is held against it.
  EXPECT_TRUE(parser.loadFromCache());
  EXPECT_FALSE(parser.rulesRefused());
  EXPECT_TRUE(styled(parser));
  EXPECT_EQ(0u, parser.getResolveStats().lowHeapSkips);

  // The cache of another version goes, and is compiled again.
  {
    std::fstream cache(folder.path() + "/css_rules.cache", std::ios::in | std::ios::out | std::ios::binary);
    cache.put(static_cast<char>(CssParser::CSS_CACHE_VERSION - 1));
  }
  CssParser stale(folder.path());
  EXPECT_FALSE(stale.loadFromCache());
  EXPECT_FALSE(stale.rulesRefused());
  EXPECT_FALSE(stale.hasCache());
}

// A parser that found no cache does not look for one again until it is told to: by a load, or by its own compile.
TEST(CssCompileHeap, ACacheThatComesLaterIsFound) {
  for (const bool ownCompile : {false, true}) {
    SCOPED_TRACE(ownCompile ? "compiled by the same parser" : "loaded again");
    const Folder folder;
    const std::string path = folder.sheet(sheetOf(10, longName));
    CssParser parser(folder.path());
    EXPECT_FALSE(parser.loadFromCache());
    EXPECT_FALSE(parser.rulesRefused());
    EXPECT_FALSE(parser.resolveStyle("p", longName(3)).hasMarginTop());
    if (ownCompile) {
      ASSERT_TRUE(compile(parser, path));
    } else {
      CssParser other(folder.path());
      ASSERT_TRUE(compile(other, path));
      EXPECT_TRUE(parser.loadFromCache());
    }
    EXPECT_TRUE(parser.resolveStyle("p", longName(3)).hasMarginTop());
  }
}

// Made without a place for a cache, for inline styles alone.
TEST(CssCompileHeap, AParserWithoutACacheMissesNothing) {
  CssParser parser{std::string()};
  EXPECT_FALSE(parser.resolveStyle("p", longName(3)).hasMarginTop());
  EXPECT_EQ(0u, parser.getResolveStats().lowHeapSkips);
}

// Which lookups count as ones that may have missed a rule (lowHeapSkips), above the resolver's heap floor and below it.
// A chapter built with one is degraded, and the measurements of the body size and of the book's font are void. A book
// without rules misses none; one whose rules did not load does, whatever kept them.
TEST(CssCompileHeap, OnlyRulesOnTheCardAreMissed) {
  enum class Case { NoFile, NoRules, Refused, NotRead, NotOpened };
  for (const Case what : {Case::NoFile, Case::NoRules, Case::Refused, Case::NotRead, Case::NotOpened}) {
    for (const auto& [freeHeap, lends] : {std::pair{200u * 1024, false}, std::pair{20u * 1024, false},
                                          std::pair{200u * 1024, true}, std::pair{20u * 1024, true}}) {
      SCOPED_TRACE(std::to_string(static_cast<int>(what)) + " at " + std::to_string(freeHeap) +
                   (lends ? ", lent" : ""));
      const Folder folder;
      if (what != Case::NoFile) {
        CssParser compiler(folder.path());
        ASSERT_TRUE(compile(compiler, folder.sheet(what == Case::NoRules ? "" : sheetOf(700, longName))));
      }
      CssParser parser(folder.path());
      parser.setLeanResolve(true);  // as every build does
      BuildArena region(what == Case::Refused ? 1024 : 52272);
      if (lends) parser.setIndexArena(&region);
      const uint32_t before = ESP.getFreeHeap();
      {
        const HostLargestFreeBlock largest(what == Case::Refused ? 4096 : g_hostLargestFreeBlock);
        if (what == Case::NotRead) HalFile::failReadAt = 7;
        if (what == Case::NotOpened) HalStorage::failReadOpens = true;
        EXPECT_EQ(what == Case::NoRules, parser.loadFromCache());
        EXPECT_EQ(what == Case::Refused, parser.rulesRefused());
        parser.resetResolveStats();
        ESP.setFreeHeap(freeHeap);
        EXPECT_FALSE(parser.resolveStyle("p", longName(3)).hasMarginTop());
      }
      ESP.setFreeHeap(before);
      HalFile::failReadAt = -1;
      HalStorage::failReadOpens = false;
      const bool missed = what != Case::NoFile && what != Case::NoRules;
      EXPECT_EQ(missed, parser.getResolveStats().lowHeapSkips > 0);
    }
  }
}

// A long sheet that is read last is the one that goes without when memory is short: the book keeps the styles of its
// other sheets wherever it would have them without the long one.
TEST(CssCompileHeap, ALongSheetReadLastNeverCostsTheOthersTheirRules) {
  constexpr size_t kOwn = 100;
  const Folder folder;
  const std::string own = folder.sheet(sheetOf(kOwn, shortName), "own.css");
  const std::string home = folder.sheet(sheetOf(1500, longName), "long.css");
  size_t whole = 0;
  size_t cut = 0;
  // The block for the index is one of its own: a heap in pieces has the bytes and not the block.
  for (const size_t largest : {SIZE_MAX, size_t{9 * 1024}}) {
    for (size_t free = 6 * 1024; free <= kFirstOpen; free += 2 * 1024) {
      SCOPED_TRACE(std::to_string(free) + " B free, " + std::to_string(largest) + " in one block");
      CssParser alone(folder.path());
      bool ownOnly = false;
      {
        const Heap heap(free, largest);
        ownOnly = compile(alone, own);
      }
      alone.deleteCache();
      CssParser parser(folder.path());
      bool compiled = false;
      {
        const Heap heap(free, largest);
        compiled = compileWithLongSheet(parser, home, own);
      }
      EXPECT_EQ(0u, model.restarts) << "the first over " << model.firstRefused << " B";
      if (ownOnly) {
        CssParser reader(folder.path());
        EXPECT_TRUE(reader.loadFromCache());
        for (size_t i = 0; i < kOwn; ++i) EXPECT_TRUE(reader.resolveStyle("p", shortName(i)).hasMarginTop()) << i;
        const bool all = reader.resolveStyle("p", longName(1399)).hasMarginTop();
        EXPECT_EQ(all, !reader.lateSheetCut());
        EXPECT_EQ(all, !reader.lateSheetToRetry()) << "a later open may have the memory";
        ++(all ? whole : cut);
      }
      if (HasFailure()) return;
    }
  }
  EXPECT_GT(whole, 0u);
  EXPECT_GT(cut, 0u);
}

// The open that has the memory compiles once more (Epub::load), which lays the book's chapters out again: whatever
// comes of it, that was the last time.
TEST(CssCompileHeap, ALongSheetThatWasCutIsReadOnceMore) {
  const Folder folder;
  const std::string own = folder.sheet(sheetOf(100, shortName), "own.css");
  const std::string home = folder.sheet(sheetOf(1500, longName), "long.css");
  for (const bool retried : {false, true}) {
    CssParser parser(folder.path());
    if (retried) {
      ASSERT_TRUE(parser.loadFromCache());
      ASSERT_TRUE(parser.lateSheetToRetry());
      parser.deleteCache();
      parser.retryLateSheet();
    }
    {
      const Heap heap(24 * 1024);
      ASSERT_TRUE(compileWithLongSheet(parser, home, own));
    }
    CssParser reader(folder.path());
    ASSERT_TRUE(reader.loadFromCache());
    EXPECT_TRUE(reader.lateSheetCut());
    EXPECT_EQ(!retried, reader.lateSheetToRetry());
    EXPECT_TRUE(reader.resolveStyle("p", shortName(99)).hasMarginTop());
  }
}
