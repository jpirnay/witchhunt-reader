#include <esp_heap_caps.h>
#include <gtest/gtest.h>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "../../lib/Epub/Epub/css/CssParser.h"
#include "../../lib/ZipFile/ZipFile.h"
#include "Arduino.h"
#include "BuildArena.h"
#include "FsHelpers.h"
#include "HalStorage.h"

// A CSS length's number as CssLength holds it (16.16, its magnitude rounded up).
inline int32_t cssNumber(const int64_t n, const int64_t d = 1) { return CssLength::of(n, d, CssUnit::Pixels).value; }

// ---------------------------------------------------------------------------
// Heap instrumentation: malloc/free/calloc/realloc are interposed and every
// allocation gets a hidden header in front of the user pointer. The header
// carries a magic value (so free/realloc can recognize pointers that did NOT
// come from this malloc — e.g. aligned_alloc, posix_memalign, or allocations
// made inside the hooks themselves — and pass them through untouched) and the
// measurement epoch the block was allocated in (so freeing a block from an
// earlier measurement window can never underflow the live-byte counter of the
// current window).
// ---------------------------------------------------------------------------

// ASan interposes malloc itself and calls it while initialising, before thread_local storage
// exists, so a second interposer here segfaults the binary before main() — and ctest's test
// discovery with it. Under ASan the hooks are compiled out and only the footprint bounds skip.
#if defined(__SANITIZE_ADDRESS__)
#define CSS_TEST_HEAP_HOOKS 0
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define CSS_TEST_HEAP_HOOKS 0
#endif
#endif
#ifndef CSS_TEST_HEAP_HOOKS
#define CSS_TEST_HEAP_HOOKS 1
#endif

#if CSS_TEST_HEAP_HOOKS
static std::atomic<size_t> g_liveBytes{0};
static std::atomic<uint32_t> g_epoch{0};  // current measurement window; 0 = not measuring
static std::atomic<bool> g_tracking{false};
static thread_local bool g_inHook = false;

static void trackAlloc(size_t sz) { g_liveBytes.fetch_add(sz); }

// Reaching the real allocator underneath our own malloc/free overrides. Same technique as
// test/epub_pipeline/HeapTrack.cpp: on Windows go straight to the Win32 heap (there is no
// dlsym/RTLD_NEXT, which is why this suite used to be skipped entirely on MSYS/UCRT64 and
// showed up as a permanent EpubCssPerformanceTest_NOT_BUILT failure under its old name);
// elsewhere resolve the next malloc in the chain, with the glibc weak symbols as a fallback.
#if defined(_WIN32)
static void* rawAlloc(size_t bytes) { return HeapAlloc(GetProcessHeap(), 0, bytes); }
static void rawFree(void* p) {
  if (p) HeapFree(GetProcessHeap(), 0, p);
}
static void* rawRealloc(void* p, size_t bytes) {
  if (!p) return rawAlloc(bytes);
  return HeapReAlloc(GetProcessHeap(), 0, p, bytes);
}
#else
static void* rawAlloc(size_t bytes) {
  using malloc_fn_t = void* (*)(size_t);
  static malloc_fn_t realMalloc = nullptr;
  if (!realMalloc) {
    realMalloc = reinterpret_cast<malloc_fn_t>(dlsym(RTLD_NEXT, "malloc"));
    if (!realMalloc) {
      extern void* __libc_malloc(size_t) __attribute__((weak));
      realMalloc = __libc_malloc;
    }
  }
  return realMalloc ? realMalloc(bytes) : nullptr;
}

static void rawFree(void* p) {
  using free_fn_t = void (*)(void*);
  static free_fn_t realFree = nullptr;
  if (!realFree) {
    realFree = reinterpret_cast<free_fn_t>(dlsym(RTLD_NEXT, "free"));
    if (!realFree) {
      extern void __libc_free(void*) __attribute__((weak));
      realFree = __libc_free;
    }
  }
  if (realFree) realFree(p);
}

static void* rawRealloc(void* p, size_t bytes) {
  using realloc_fn_t = void* (*)(void*, size_t);
  static realloc_fn_t realRealloc = nullptr;
  if (!realRealloc) {
    realRealloc = reinterpret_cast<realloc_fn_t>(dlsym(RTLD_NEXT, "realloc"));
  }
  return realRealloc ? realRealloc(p, bytes) : nullptr;
}
#endif

struct AllocHeader {
  size_t size;
  uint32_t magic;
  uint32_t epoch;  // measurement window this block was allocated in; 0 = untracked
};

static constexpr uint32_t kHeaderMagic = 0xC55AFE17u;
static constexpr size_t kAlign = alignof(std::max_align_t);
static constexpr size_t kHeaderSize = (sizeof(AllocHeader) + kAlign - 1) & ~(kAlign - 1);

// Reading 16 bytes in front of a foreign pointer is technically out of bounds,
// but every allocator we can encounter here keeps its own metadata there, so
// the load is safe in practice; the magic check then rejects the pointer.
static AllocHeader* headerOf(void* ptr) {
  return reinterpret_cast<AllocHeader*>(static_cast<char*>(ptr) - kHeaderSize);
}

extern "C" {

void* malloc(size_t size) {
  if (g_inHook) return rawAlloc(size);  // header-less; free() detects it via the magic check
  g_inHook = true;
  void* raw = rawAlloc(kHeaderSize + size);
  g_inHook = false;
  if (!raw) return nullptr;
  auto* header = static_cast<AllocHeader*>(raw);
  header->size = size;
  header->magic = kHeaderMagic;
  header->epoch = g_tracking ? g_epoch.load(std::memory_order_relaxed) : 0;
  if (header->epoch != 0) trackAlloc(size);
  return static_cast<char*>(raw) + kHeaderSize;
}

void free(void* ptr) {
  if (!ptr) return;
  AllocHeader* header = headerOf(ptr);
  if (header->magic != kHeaderMagic) {
    rawFree(ptr);
    return;
  }
  // Only blocks allocated in the *current* window may shrink its counter.
  if (g_tracking && header->epoch == g_epoch.load(std::memory_order_relaxed)) {
    g_liveBytes.fetch_sub(header->size, std::memory_order_relaxed);
  }
  header->magic = 0;  // poison so a double free is routed to rawFree and crashes loudly there
  g_inHook = true;
  rawFree(header);
  g_inHook = false;
}

void* calloc(size_t nmemb, size_t size) {
  if (size != 0 && nmemb > SIZE_MAX / size) return nullptr;
  const size_t total = nmemb * size;
  void* p = malloc(total);
  if (p) memset(p, 0, total);
  return p;
}

void* realloc(void* ptr, size_t size) {
  if (!ptr) return malloc(size);
  AllocHeader* header = headerOf(ptr);
  if (header->magic != kHeaderMagic) {
    return rawRealloc(ptr, size);
  }
  const size_t oldSize = header->size;
  void* np = malloc(size);
  if (!np) return nullptr;
  memcpy(np, ptr, oldSize < size ? oldSize : size);
  free(ptr);
  return np;
}

}  // extern "C"

static void beginMeasurement() {
  g_liveBytes.store(0);
  g_epoch.fetch_add(1);
  g_tracking.store(true);
}

static void endMeasurement() { g_tracking.store(false); }

// Bytes still allocated when fn returns — the retained footprint of whatever fn built.
static size_t measureLiveBytes(const std::function<void()>& fn) {
  beginMeasurement();
  fn();
  endMeasurement();
  return g_liveBytes.load();
}
#endif  // CSS_TEST_HEAP_HOOKS

static std::vector<uint8_t> readZipEntry(const std::string& epubPath, const char* entryName) {
  ZipFile zip(epubPath);
  size_t size = 0;
  uint8_t* raw = zip.readFileToMemory(entryName, &size, false);
  if (!raw) {
    return {};
  }
  std::vector<uint8_t> buffer(raw, raw + size);
  free(raw);
  return buffer;
}

// Temp paths via std::filesystem rather than mkdtemp/mkstemps + hardcoded "/tmp": those are
// POSIX-only and were part of why this suite never built on Windows. A process-unique counter
// is enough here — these tests are single-process and clean up after themselves.
static std::filesystem::path uniqueTempPath(const char* suffix) {
  // Must be unique ACROSS PROCESSES: ctest -j runs each test as its own process, so a
  // per-process counter alone collides and the tests delete each other's files (seen as
  // parallel-only failures that pass when run serially). Process id + counter + clock.
  static std::atomic<unsigned> counter{0};
  const auto stamp = static_cast<unsigned long long>(std::chrono::steady_clock::now().time_since_epoch().count());
#if defined(_WIN32)
  const unsigned pid = static_cast<unsigned>(GetCurrentProcessId());
#else
  const unsigned pid = static_cast<unsigned>(getpid());
#endif
  char name[96];
  std::snprintf(name, sizeof(name), "csscache-%u-%u-%llx%s", pid, static_cast<unsigned>(counter.fetch_add(1)), stamp,
                suffix);
  return std::filesystem::temp_directory_path() / name;
}

static std::string makeTempDir() {
  const std::filesystem::path dir = uniqueTempPath("");
  std::error_code ec;
  if (!std::filesystem::create_directories(dir, ec) || ec) {
    return {};
  }
  return dir.string();
}

static bool writeTempCssFile(const std::vector<uint8_t>& data, std::string& outPath) {
  outPath = uniqueTempPath(".css").string();
  std::ofstream out(outPath, std::ios::binary);
  if (!out) return false;
  out.write(reinterpret_cast<const char*>(data.data()), data.size());
  out.close();
  return out.good();
}

// Windows refuses to delete a file another handle still has open, and several of these tests
// let the parser's FsFile close via RAII only at end of scope — after the cleanup call. On
// POSIX the unlink succeeds regardless. Temp-file cleanup is housekeeping, not an assertion,
// so a failure here must not fail the test: swallow the error (the OS reclaims the temp dir).
static bool removePath(const std::string& path) {
  std::error_code ec;
  std::filesystem::remove_all(path, ec);
  return !ec;
}

// Restores the stubbed ESP free-heap value even when an ASSERT_* returns early,
// so a low-heap simulation can't leak into tests that run later in this binary.
struct FreeHeapGuard {
  uint32_t saved = ESP.getFreeHeap();
  ~FreeHeapGuard() { ESP.setFreeHeap(saved); }
};

// Persists the stylesheet at cssPath as parser's rules cache the way the device does
// (Epub::parseCssFiles): beginCacheCompile / appendCompiledFromStream / endCacheCompile, which
// stages rules through a temp file. saveToCache() writes the same format from the in-RAM rule
// map instead, and firmware never calls it, so a cache written that way proves nothing about
// the one the reader actually loads.
static ::testing::AssertionResult compileCache(CssParser& parser, const std::string& cssPath) {
  if (!parser.beginCacheCompile()) {
    return ::testing::AssertionFailure() << "beginCacheCompile failed";
  }
  bool appended = false;
  {
    FsFile cssFile;
    if (!Storage.openFileForRead("CSS", cssPath.c_str(), cssFile)) {
      parser.abortCacheCompile();
      return ::testing::AssertionFailure() << "cannot open " << cssPath;
    }
    appended = parser.appendCompiledFromStream(cssFile);
  }
  if (!appended) {
    parser.abortCacheCompile();
    return ::testing::AssertionFailure() << "appendCompiledFromStream failed";
  }
  if (!parser.endCacheCompile()) {
    return ::testing::AssertionFailure() << "endCacheCompile failed";
  }
  return ::testing::AssertionSuccess();
}

// Must match the defaults in scripts/generate_large_css_epub.py, which produced
// test/fixtures/test_large_css.epub.
constexpr size_t kFixtureRuleCount = 1500;

// The invisibility properties are the one place `color` is consulted at all. Only the invisible
// value counts as a supported declaration: transparent / opacity 0 / visibility hidden keep a
// rule, while red / 0.5 / visible leave it as unsupported as it was before -- so a monochrome
// panel does not start retaining every book's colour rules. The `color: red` rule is what caught
// a first version that defined it and doubled the rule count.
TEST(CssParser, KeepsOnlyInvisibleValuesOfInvisibilityProperties) {
  const std::string css =
      ".ocr { color: transparent; }\n"
      ".fill { -webkit-text-fill-color: transparent; }\n"
      ".alpha { color: rgba(0, 0, 0, 0); }\n"
      ".gone { opacity: 0; }\n"
      ".hid { visibility: hidden; }\n"
      ".red { color: red; }\n"
      ".hex { color: #000000; }\n"
      ".dim { opacity: 0.5; }\n"
      ".vis { visibility: visible; }\n";
  const std::vector<uint8_t> cssData(css.begin(), css.end());
  std::string cssPath;
  ASSERT_TRUE(writeTempCssFile(cssData, cssPath));

  CssParser parser("");
  FsFile cssFile;
  ASSERT_TRUE(Storage.openFileForRead("CSS", cssPath.c_str(), cssFile));
  ASSERT_TRUE(parser.loadFromStream(cssFile));
  EXPECT_EQ(parser.ruleCount(), 5u);  // .ocr .fill .alpha .gone .hid

  std::error_code rmEc;
  std::filesystem::remove(cssPath, rmEc);  // best-effort; see removePath()
}

TEST(CssParserCache, CompileLoadAndLowHeapLookup) {
  const std::string epubPath = FIXTURE_EPUB;
  const char* cssEntry = "OEBPS/styles/large.css";
  const std::string cacheDir = makeTempDir();
  const std::string cacheFileRoot = cacheDir;

  const std::vector<uint8_t> cssData = readZipEntry(epubPath, cssEntry);
  ASSERT_FALSE(cssData.empty()) << "Failed to read CSS entry from EPUB";

  std::string cssPath;
  ASSERT_TRUE(writeTempCssFile(cssData, cssPath));

  ASSERT_FALSE(cacheDir.empty());
  {
    CssParser compiler(cacheFileRoot);
    ASSERT_TRUE(compileCache(compiler, cssPath));
    EXPECT_EQ(compiler.ruleCount(), kFixtureRuleCount);
  }
  const std::filesystem::path cacheFilePath = std::filesystem::path(cacheDir) / "css_rules.cache";
  EXPECT_TRUE(std::filesystem::exists(cacheFilePath));

  // Load into a fresh parser, as a later open of the book does. endCacheCompile() already
  // loaded the index into the compiling parser, so loading there again short-circuits,
  // allocates nothing, and the footprint bounds below would pass on 0 bytes.
  CssParser parser(cacheFileRoot);
#if CSS_TEST_HEAP_HOOKS
  const size_t loadedCacheLiveBytes = measureLiveBytes([&] { ASSERT_TRUE(parser.loadFromCache()); });
  EXPECT_EQ(parser.ruleCount(), kFixtureRuleCount);
  printf("CACHE_LOAD_LIVE_BYTES=%zu\n", loadedCacheLiveBytes);
  // The retained footprint after a cache load is the selector index: one
  // 8-byte (hash, offset) entry per rule. Assert the order of magnitude so a
  // regression back to in-RAM rule storage (~275 KB for this fixture) fails loudly,
  // and the floor so a load that measured nothing cannot pass.
  EXPECT_GE(loadedCacheLiveBytes, kFixtureRuleCount * 8);
  EXPECT_LE(loadedCacheLiveBytes, kFixtureRuleCount * 16);
#else
  ASSERT_TRUE(parser.loadFromCache());
  EXPECT_EQ(parser.ruleCount(), kFixtureRuleCount);
#endif

  {
    CssStyle style = parser.resolveStyle("p", "rule0_0");
    ASSERT_TRUE(style.hasTextDecoration());
    ASSERT_EQ(style.textDecoration, CssTextDecoration::Underline);
  }

  // Force low-heap mode: should bypass disk lookup and not crash.
  FreeHeapGuard heapGuard;
  ESP.setFreeHeap(10 * 1024);
  parser.clear();
  ASSERT_TRUE(parser.loadFromCache());

  const CssStyle lowHeapStyle = parser.resolveStyle("p", "rule0_0");
  EXPECT_FALSE(lowHeapStyle.hasTextDecoration());
  const auto lowHeapStats = parser.getResolveStats();
  printf("LOW_HEAP_STATS resolveCalls=%u mapHits=%u hotHits=%u diskHits=%u lowHeapDiskBypasses=%u misses=%u\n",
         lowHeapStats.resolveCalls, lowHeapStats.mapHits, lowHeapStats.hotHits, lowHeapStats.diskHits,
         lowHeapStats.lowHeapDiskBypasses, lowHeapStats.misses);

  // resolveStyle("p", "rule0_0") probes three selectors — "p", ".rule0_0", and
  // "p.rule0_0" — and each probe must skip its disk lookup in low-heap mode.
  EXPECT_EQ(lowHeapStats.lowHeapDiskBypasses, 3u);
  EXPECT_EQ(lowHeapStats.diskHits, 0u);

  removePath(cacheDir);
  std::error_code rmEc;
  std::filesystem::remove(cssPath, rmEc);  // best-effort; see removePath()
}

#if CSS_TEST_HEAP_HOOKS
// clear() and clearCaches()' over-10 KB eviction exist to hand the index's heap back. Both used
// vector::clear(), which keeps the capacity: the 8 B/rule index a first open loads stayed
// allocated for the whole reading session, even under builds that resolve from the borrowed
// arena and never touch the heap vector again.
TEST(CssParserCache, ClearAfterCompileReleasesTheIndex) {
  const std::string cacheDir = makeTempDir();
  const std::vector<uint8_t> cssData = readZipEntry(FIXTURE_EPUB, "OEBPS/styles/large.css");
  ASSERT_FALSE(cssData.empty());
  std::string cssPath;
  ASSERT_TRUE(writeTempCssFile(cssData, cssPath));

  // Epub::parseCssFiles' sequence: compile (which ends by loading the index), then clear().
  CssParser parser(cacheDir);
  const size_t retained = measureLiveBytes([&] {
    ASSERT_TRUE(compileCache(parser, cssPath));
    ASSERT_EQ(parser.ruleCount(), kFixtureRuleCount);
    parser.clear();
  });
  EXPECT_LT(retained, kFixtureRuleCount * 8 / 4) << "clear() kept the index allocated";

  removePath(cacheDir);
  std::error_code rmEc;
  std::filesystem::remove(cssPath, rmEc);
}

TEST(CssParserCache, OversizedIndexEvictionReleasesIt) {
  const std::string cacheDir = makeTempDir();
  const std::vector<uint8_t> cssData = readZipEntry(FIXTURE_EPUB, "OEBPS/styles/large.css");
  ASSERT_FALSE(cssData.empty());
  std::string cssPath;
  ASSERT_TRUE(writeTempCssFile(cssData, cssPath));
  {
    CssParser compiler(cacheDir);
    ASSERT_TRUE(compileCache(compiler, cssPath));
  }

  // 1500 rules x 8 B is over clearCaches()' 10 KB retain limit, so a section build's end evicts it.
  CssParser parser(cacheDir);
  const size_t retained = measureLiveBytes([&] {
    ASSERT_TRUE(parser.loadFromCache());
    parser.clearCaches();
  });
  EXPECT_LT(retained, kFixtureRuleCount * 8 / 4) << "the over-10 KB eviction kept the index allocated";
  EXPECT_TRUE(parser.loadFromCache()) << "an evicted index must reload from disk";
  EXPECT_EQ(parser.ruleCount(), kFixtureRuleCount);

  removePath(cacheDir);
  std::error_code rmEc;
  std::filesystem::remove(cssPath, rmEc);
}
#endif  // CSS_TEST_HEAP_HOOKS

// ---------------------------------------------------------------------------
// Arena CSS: a build running in the
// BORROWED secondary framebuffer resolves CSS out of a BuildArena — the whole
// {hash,CssStyle} ruleset resident when it fits (in-RAM, no disk, FreeInkBook-style),
// else an arena-backed offset index (disk payloads) — with the hot cache disabled.
// Both arena layouts must resolve IDENTICALLY to the heap path, and the resident
// layout must keep resolving under moderate heap pressure (it touches no SD).
// ---------------------------------------------------------------------------
namespace {
// Every bit of CssPropertyFlags, so a codec that drops a `defined` bit (an explicit value that has to
// travel up the cascade) cannot pass on the value fields alone.
bool definedEqual(const CssPropertyFlags& a, const CssPropertyFlags& b) {
  return a.textAlign == b.textAlign && a.fontStyle == b.fontStyle && a.fontWeight == b.fontWeight &&
         a.textDecoration == b.textDecoration && a.textIndent == b.textIndent && a.marginTop == b.marginTop &&
         a.marginBottom == b.marginBottom && a.marginLeft == b.marginLeft && a.marginRight == b.marginRight &&
         a.paddingTop == b.paddingTop && a.paddingBottom == b.paddingBottom && a.paddingLeft == b.paddingLeft &&
         a.paddingRight == b.paddingRight && a.imageHeight == b.imageHeight && a.imageWidth == b.imageWidth &&
         a.display == b.display && a.verticalAlign == b.verticalAlign && a.listStyle == b.listStyle &&
         a.pageBreakBefore == b.pageBreakBefore && a.pageBreakAfter == b.pageBreakAfter &&
         a.lineHeight == b.lineHeight && a.fontSizeMultiplier == b.fontSizeMultiplier && a.cssFloat == b.cssFloat &&
         a.smallCaps == b.smallCaps && a.colorTransparent == b.colorTransparent && a.opacityZero == b.opacityZero &&
         a.visibilityHidden == b.visibilityHidden && a.fontFamily == b.fontFamily && a.textEmphasis == b.textEmphasis;
}

bool stylesEqual(const CssStyle& a, const CssStyle& b) {
  auto len = [](const CssLength& l) { return std::make_pair(l.value, static_cast<int>(l.unit)); };
  return a.textAlign == b.textAlign && a.fontStyle == b.fontStyle && a.fontWeight == b.fontWeight &&
         a.textDecoration == b.textDecoration && a.display == b.display && a.verticalAlign == b.verticalAlign &&
         a.verticalAlignShift == b.verticalAlignShift && a.verticalAlignPercent == b.verticalAlignPercent &&
         a.listStyle == b.listStyle && a.pageBreakBefore == b.pageBreakBefore && a.pageBreakAfter == b.pageBreakAfter &&
         a.cssFloat == b.cssFloat && a.smallCaps == b.smallCaps && a.lineHeightEm == b.lineHeightEm &&
         a.fontSizeMultiplier == b.fontSizeMultiplier && a.fontSizeRootRelative == b.fontSizeRootRelative &&
         len(a.textIndent) == len(b.textIndent) && len(a.marginTop) == len(b.marginTop) &&
         len(a.marginBottom) == len(b.marginBottom) && len(a.marginLeft) == len(b.marginLeft) &&
         len(a.marginRight) == len(b.marginRight) && len(a.paddingTop) == len(b.paddingTop) &&
         len(a.paddingBottom) == len(b.paddingBottom) && len(a.paddingLeft) == len(b.paddingLeft) &&
         len(a.paddingRight) == len(b.paddingRight) && len(a.imageHeight) == len(b.imageHeight) &&
         len(a.imageWidth) == len(b.imageWidth) && a.fontFamily == b.fontFamily &&
         a.colorTransparent == b.colorTransparent && a.opacityZero == b.opacityZero &&
         a.visibilityHidden == b.visibilityHidden && a.writingMode == b.writingMode && a.textCombine == b.textCombine &&
         a.direction == b.direction && a.unicodeBidi == b.unicodeBidi && a.textEmphasis == b.textEmphasis &&
         a.whiteSpace == b.whiteSpace && a.initialLetter == b.initialLetter && a.textTransform == b.textTransform &&
         definedEqual(a.defined, b.defined) && std::memcmp(a.box.bytes(), b.box.bytes(), CssBox::kBytes) == 0;
}
}  // namespace

TEST(CssParserArena, ResidentAndIndexMatchHeapResolution) {
  const std::string epubPath = FIXTURE_EPUB;
  const char* cssEntry = "OEBPS/styles/large.css";
  const std::string cacheDir = makeTempDir();
  ASSERT_FALSE(cacheDir.empty());
  const std::vector<uint8_t> cssData = readZipEntry(epubPath, cssEntry);
  ASSERT_FALSE(cssData.empty());
  std::string cssPath;
  ASSERT_TRUE(writeTempCssFile(cssData, cssPath));

  CssParser parser(cacheDir);
  ASSERT_TRUE(compileCache(parser, cssPath));

  // Probe a spread of real rules plus a couple of guaranteed misses.
  std::vector<std::pair<std::string, std::string>> probes;
  for (int i = 0; i < 25; ++i) probes.emplace_back("p", "rule0_" + std::to_string(i));
  probes.emplace_back("p", "");
  probes.emplace_back("div", "no_such_rule_xyz");

  auto resolveAll = [&](CssParser& p) {
    std::vector<CssStyle> out;
    out.reserve(probes.size());
    for (const auto& pr : probes) out.push_back(p.resolveStyle(pr.first, pr.second));
    return out;
  };

  // 1) Heap baseline (no arena).
  parser.clear();
  ASSERT_TRUE(parser.loadFromCache());
  const std::vector<CssStyle> heapStyles = resolveAll(parser);

  // 2) RESIDENT with dedup: the fixture's 1500 rules cycle through only ~40 distinct styles,
  //    so the pooled resident (index + distinct-style pool) is an order of magnitude smaller
  //    than a flat {hash, CssStyle} array (~168 KB) — proving the Calibre-style dedup — while
  //    resolving byte-for-byte identically to the heap path.
  {
    BuildArena arena(kFixtureRuleCount * 128 + 8192);
    ASSERT_TRUE(arena.valid());
    parser.clear();
    parser.setIndexArena(&arena);
    parser.setLeanResolve(true);
    ASSERT_TRUE(parser.loadFromCache());
    // Pooled resident: 1500 * 8 B index + ~40 * ~108 B styles ≈ 16 KB, far below the ~168 KB a
    // flat array would need and below even the 8 B/rule offset index of 12 KB + a full pool.
    EXPECT_LT(arena.used(), kFixtureRuleCount * 32u) << "expected dedup to shrink the resident ruleset";
    const std::vector<CssStyle> residentStyles = resolveAll(parser);
    for (size_t i = 0; i < probes.size(); ++i) {
      EXPECT_TRUE(stylesEqual(heapStyles[i], residentStyles[i]))
          << "resident mismatch for " << probes[i].first << "." << probes[i].second;
    }
    // No hot cache and no disk reads under RESIDENT mode.
    EXPECT_EQ(parser.getResolveStats().lowHeapDiskBypasses, 0u);
    parser.clear();  // drop the arena view before the arena is destroyed
  }

  // 3) RESIDENT in low-heap mode: 16 KB is below even the 24 KB lean floor, so resolveStyle
  //    runs with disk lookups disallowed. The resident path touches no SD and must still
  //    resolve every probe. (This used 30 KB, which clears the lean floor, so low-heap mode
  //    never engaged; lowHeapSkips pins that it does now.)
  {
    FreeHeapGuard heapGuard;
    ESP.setFreeHeap(16 * 1024);
    BuildArena arena(kFixtureRuleCount * 128 + 8192);
    ASSERT_TRUE(arena.valid());
    parser.clear();
    parser.setIndexArena(&arena);
    parser.setLeanResolve(true);
    ASSERT_TRUE(parser.loadFromCache());
    ASSERT_TRUE(parser.isArenaResident());
    const std::vector<CssStyle> residentStyles = resolveAll(parser);
    for (size_t i = 0; i < probes.size(); ++i) {
      EXPECT_TRUE(stylesEqual(heapStyles[i], residentStyles[i])) << "resident-under-pressure mismatch at " << i;
    }
    const auto stats = parser.getResolveStats();
    EXPECT_EQ(stats.lowHeapSkips, probes.size()) << "low-heap mode did not engage for every resolve";
    EXPECT_GT(stats.lowHeapRescuedHits, 0u) << "resident lookups should still hit in low-heap mode";
    EXPECT_EQ(stats.lowHeapDiskBypasses, 0u);
    parser.clear();
  }

  removePath(cacheDir);
  std::error_code rmEc;
  std::filesystem::remove(cssPath, rmEc);  // best-effort; see removePath()
}

// INDEX-only fallback: when the ruleset is genuinely distinct (no dedup win) and too big for
// the arena, loadArenaResident bails and the parser reads payloads from disk via the offset
// index — still resolving identically to the heap path. Uses a stylesheet whose every rule is
// unique so the pooled resident can't shrink it (unlike the Calibre-style fixture above).
TEST(CssParserArena, IndexOnlyFallbackMatchesHeapResolution) {
  // 400 unique styles: resident is a 3.2 KB index plus a 6.8 KB pool (17 B/style, measured);
  // the offset index alone is 3.2 KB.
  constexpr int kDistinct = 400;
  std::string css;
  for (int i = 0; i < kDistinct; ++i) {
    css += ".u" + std::to_string(i) + " { margin-top: " + std::to_string(i + 1) +
           "px; text-indent: " + std::to_string(i + 1) + "px; }\n";
  }
  const std::string cacheDir = makeTempDir();
  ASSERT_FALSE(cacheDir.empty());
  std::string cssPath;
  ASSERT_TRUE(writeTempCssFile(std::vector<uint8_t>(css.begin(), css.end()), cssPath));

  CssParser parser(cacheDir);
  ASSERT_TRUE(compileCache(parser, cssPath));

  std::vector<std::pair<std::string, std::string>> probes;
  for (int i = 0; i < 30; ++i) probes.emplace_back("p", "u" + std::to_string(i * 13));
  probes.emplace_back("p", "no_such_rule");

  auto resolveAll = [&](CssParser& p) {
    std::vector<CssStyle> out;
    for (const auto& pr : probes) out.push_back(p.resolveStyle(pr.first, pr.second));
    return out;
  };

  parser.clear();
  ASSERT_TRUE(parser.loadFromCache());
  const std::vector<CssStyle> heapStyles = resolveAll(parser);

  // Arena fits the 8 B/rule offset index with 256 B to spare, so loadArenaResident falls back
  // to the disk-backed index. Sized from the index, not the measured pool: 400 distinct records
  // cost at least their 400 length bytes, so no improvement in style compression can make the
  // resident layout fit and quietly turn this into a second resident test.
  const size_t indexBytes = static_cast<size_t>(kDistinct) * 8u;
  BuildArena arena(indexBytes + 256);
  ASSERT_TRUE(arena.valid());
  parser.clear();
  parser.setIndexArena(&arena);
  parser.setLeanResolve(true);
  ASSERT_TRUE(parser.loadFromCache());
  EXPECT_FALSE(parser.isArenaResident()) << "expected the offset index, not the distinct-style pool";
  EXPECT_EQ(arena.used(), indexBytes) << "the offset index should be all that is left in the arena";
  const std::vector<CssStyle> indexStyles = resolveAll(parser);
  for (size_t i = 0; i < probes.size(); ++i) {
    EXPECT_TRUE(stylesEqual(heapStyles[i], indexStyles[i])) << "index-only mismatch at " << i;
  }
  parser.clear();

  removePath(cacheDir);
  std::error_code rmEc;
  std::filesystem::remove(cssPath, rmEc);  // best-effort; see removePath()
}

// Reproduction from a real book (download.epub) reported as a visual regression: rich rules with
// percentage margins, shorthands, pt units, and vertical-align:%. Resident resolution of each
// class must equal the heap path exactly (any divergence = the codec corrupting a real style).
TEST(CssParserArena, ResidentMatchesHeapForRealRichStylesheet) {
  const std::string css =
      ".apnf { font-size: 0.58333em; font-weight: bold; line-height: 1.2; text-decoration: none; "
      "vertical-align: 70%; margin: 0 0 0 0.2em; }\n"
      ".auteur { display: block; margin-bottom: 0%; margin-left: 30%; margin-top: 0%; "
      "page-break-after: avoid; text-align: right; text-indent: 0%; padding: 0%; }\n"
      ".bl { display: block; margin-bottom: 0%; margin-top: 0%; padding: 0%; }\n"
      ".border { color: gray; display: block; height: 2px; margin: 0.2em 0; }\n"
      ".calibre { display: block; font-size: 1.125em; height: 100%; line-height: 1.2; width: 100%; "
      "padding: 0% 0; margin: 0 5pt; }\n"
      ".titre { text-align: center; font-size: 1.5em; font-weight: bold; margin: 1em 0; "
      "page-break-before: always; text-transform: uppercase; }\n";
  const std::string cacheDir = makeTempDir();
  ASSERT_FALSE(cacheDir.empty());
  std::string cssPath;
  ASSERT_TRUE(writeTempCssFile(std::vector<uint8_t>(css.begin(), css.end()), cssPath));

  CssParser parser(cacheDir);
  ASSERT_TRUE(compileCache(parser, cssPath));

  const std::vector<std::string> classes = {"apnf", "auteur", "bl", "border", "calibre", "titre"};
  auto resolveAll = [&](CssParser& p) {
    std::vector<CssStyle> out;
    for (const auto& c : classes) out.push_back(p.resolveStyle("p", c));
    return out;
  };

  parser.clear();
  ASSERT_TRUE(parser.loadFromCache());
  const std::vector<CssStyle> heapStyles = resolveAll(parser);

  BuildArena arena(64 * 1024);
  ASSERT_TRUE(arena.valid());
  parser.clear();
  parser.setIndexArena(&arena);
  parser.setLeanResolve(true);
  ASSERT_TRUE(parser.loadFromCache());
  const std::vector<CssStyle> residentStyles = resolveAll(parser);

  for (size_t i = 0; i < classes.size(); ++i) {
    EXPECT_TRUE(stylesEqual(heapStyles[i], residentStyles[i])) << "resident != heap for ." << classes[i];
  }
  EXPECT_GT(parser.getResolveStats().diskHits, 0u) << "these classes should resolve (hit)";
  parser.clear();
  removePath(cacheDir);
  std::error_code rmEc;
  std::filesystem::remove(cssPath, rmEc);  // best-effort; see removePath()
}

// The sparse codec must round-trip EVERY style field, not just the margins/font-size the other
// fixtures exercise. Resolve a rule that sets a diverse spread of properties through the resident
// (compress-on-load, decompress-on-lookup) path and require it byte-identical to the heap path.
TEST(CssParserArena, ResidentPreservesAllStyleFields) {
  const std::string css =
      ".a { text-align: center; font-weight: bold; font-style: italic; text-decoration: underline; "
      "margin: 2em; padding-left: 5px; padding-right: 3px; text-indent: 1.5em; line-height: 1.6; "
      "font-size: 120%; vertical-align: super; float: left; font-variant: small-caps; "
      "list-style: none; page-break-before: always; page-break-after: always; font-family: 'EB Garamond'; "
      "-epub-text-emphasis-style: open sesame; }\n"
      ".b { margin-top: 3px; text-align: right; font-size: 1.25rem; font-family: serif; }\n"
      ".c { display: none; }\n"
      ".d { display: inline; }\n"
      ".e { color: transparent; opacity: 0; visibility: hidden; }\n"
      ".f { -webkit-writing-mode: vertical-lr; text-combine-upright: digits 3; "
      "direction: rtl; unicode-bidi: isolate-override; text-align: end; }\n"
      ".g { writing-mode: vertical-rl; }\n"  // a rule with nothing else is kept
      ".h { text-emphasis-style: none; }\n"
      ".i { writing-mode: vertical-rl; text-emphasis: filled triangle; }\n"  // the flow word and a mark in one record
      ".j { white-space: break-spaces; }\n"                                  // a rule with nothing else is kept
      ".k { white-space: pre-line; unicode-bidi: plaintext; direction: rtl; }\n"
      ".l { initial-letter: 3 2; }\n"  // a rule with nothing else is kept
      ".m { -webkit-initial-letter: 4; direction: rtl; text-emphasis: dot; }\n"
      ".n { border: 2px double; border-left: 3px solid #ccc; background-color: #eee; }\n"
      ".o { border: none; background: transparent; }\n"  // the <hr> facts and explicit nones
      ".p { vertical-align: text-bottom; }\n"            // vertical-align's third bit, in the flow word
      ".q { vertical-align: bottom; direction: rtl; }\n"
      ".r { vertical-align: middle; }\n"
      ".s { vertical-align: -0.35em; }\n"                          // a length: its byte after the flow word
      ".t { vertical-align: -20%; writing-mode: vertical-rl; }\n"  // a percentage beside a flow property
      ".u { text-transform: capitalize; }\n"                       // a rule with nothing else is kept
      ".v { text-transform: none; vertical-align: -0.35em; }\n";   // in one byte with the length's bits
  const std::string cacheDir = makeTempDir();
  ASSERT_FALSE(cacheDir.empty());
  std::string cssPath;
  ASSERT_TRUE(writeTempCssFile(std::vector<uint8_t>(css.begin(), css.end()), cssPath));

  CssParser parser(cacheDir);
  ASSERT_TRUE(compileCache(parser, cssPath));

  const std::vector<std::pair<std::string, std::string>> probes = {
      {"p", "a"},    {"p", "b"},    {"div", "c"},  {"span", "a"}, {"p", "none"}, {"span", "d"},
      {"span", "e"}, {"div", "f"},  {"html", "g"}, {"span", "h"}, {"span", "i"}, {"pre", "j"},
      {"p", "k"},    {"span", "l"}, {"span", "m"}, {"div", "n"},  {"hr", "o"},   {"img", "p"},
      {"img", "q"},  {"img", "r"},  {"img", "s"},  {"img", "t"},  {"p", "u"},    {"p", "v"}};
  auto resolveAll = [&](CssParser& p) {
    std::vector<CssStyle> out;
    for (const auto& pr : probes) out.push_back(p.resolveStyle(pr.first, pr.second));
    return out;
  };

  parser.clear();
  ASSERT_TRUE(parser.loadFromCache());
  const std::vector<CssStyle> heapStyles = resolveAll(parser);
  // Both paths agreeing proves nothing if the disk cache already lost the value.
  EXPECT_EQ(static_cast<int>(heapStyles[5].display), static_cast<int>(CssDisplay::Inline))
      << "display:inline did not survive the disk cache";
  EXPECT_TRUE(heapStyles[6].colorTransparent && heapStyles[6].opacityZero && heapStyles[6].visibilityHidden)
      << "the invisibility flags did not survive the disk cache";
  EXPECT_TRUE(heapStyles[6].defined.colorTransparent && heapStyles[6].defined.opacityZero &&
              heapStyles[6].defined.visibilityHidden);
  EXPECT_TRUE(heapStyles[0].hasLineHeight()) << "line-height did not survive the disk cache";
  EXPECT_EQ(TextScale::percent(160), heapStyles[0].lineHeightEm);
  const CssStyle& flow = heapStyles[7];
  EXPECT_EQ(CssWritingMode::VerticalLr, flow.writingMode) << "the flow word did not survive the disk cache";
  EXPECT_EQ(CssTextCombine::Digits3, flow.textCombine);
  EXPECT_EQ(CssDirection::Rtl, flow.direction);
  EXPECT_EQ(CssUnicodeBidi::IsolateOverride, flow.unicodeBidi);
  EXPECT_EQ(CssTextAlign::End, flow.textAlign) << "text-align: end did not survive the disk cache as itself";
  EXPECT_EQ(CssWritingMode::VerticalRl, heapStyles[8].writingMode) << "a rule with only writing-mode was dropped";
  EXPECT_EQ(heapStyles[0].textEmphasis, TextEmphasis::Sesame | TextEmphasis::kOpen)
      << "text-emphasis-style did not survive the disk cache";
  EXPECT_TRUE(heapStyles[9].hasTextEmphasis() && heapStyles[9].textEmphasis == 0)
      << "an explicit text-emphasis-style: none did not survive the disk cache";
  EXPECT_EQ(CssWritingMode::VerticalRl, heapStyles[10].writingMode);
  EXPECT_EQ(heapStyles[10].textEmphasis, TextEmphasis::Triangle) << "a mark beside the flow word did not survive";
  EXPECT_EQ(CssWhiteSpace::BreakSpaces, heapStyles[11].whiteSpace) << "a rule with only white-space was dropped";
  EXPECT_EQ(CssWhiteSpace::PreLine, heapStyles[12].whiteSpace) << "white-space did not survive beside the flow";
  EXPECT_EQ(CssUnicodeBidi::Plaintext, heapStyles[12].unicodeBidi);
  EXPECT_EQ(CssInitialLetter::pack(3, 2), heapStyles[13].initialLetter)
      << "a rule with only initial-letter was dropped";
  EXPECT_EQ(CssInitialLetter::pack(4, 0), heapStyles[14].initialLetter) << "initial-letter beside the flow word";
  EXPECT_EQ(CssDirection::Rtl, heapStyles[14].direction);
  EXPECT_EQ(CssDirection::Rtl, heapStyles[12].direction);
  const CssBox& box = heapStyles[15].box;
  EXPECT_EQ(2, box.drawnWidth(CssBox::Top)) << "the box did not survive the disk cache";
  EXPECT_EQ(CssBorderStyle::Double, box.style(CssBox::Bottom));
  EXPECT_EQ(3, box.drawnWidth(CssBox::Left));
  EXPECT_EQ(CssBorderStyle::Solid, box.style(CssBox::Left));
  EXPECT_TRUE(box.shaded());
  EXPECT_TRUE(heapStyles[16].hidesRule()) << "the <hr> facts did not survive the disk cache";
  EXPECT_TRUE(heapStyles[16].box.hasStyle(CssBox::Top) && !heapStyles[16].box.drawn());
  EXPECT_EQ(CssVerticalAlign::TextBottom, heapStyles[17].verticalAlign)
      << "vertical-align did not survive the disk cache";
  EXPECT_EQ(CssVerticalAlign::Bottom, heapStyles[18].verticalAlign);
  EXPECT_EQ(CssDirection::Rtl, heapStyles[18].direction);
  EXPECT_EQ(CssVerticalAlign::Middle, heapStyles[19].verticalAlign);
  EXPECT_EQ(-6, heapStyles[20].verticalAlignShift) << "a vertical-align length did not survive the disk cache";
  EXPECT_FALSE(heapStyles[20].verticalAlignPercent);
  EXPECT_EQ(-20, heapStyles[21].verticalAlignShift);
  EXPECT_TRUE(heapStyles[21].verticalAlignPercent);
  EXPECT_EQ(CssWritingMode::VerticalRl, heapStyles[21].writingMode);
  EXPECT_EQ(CssTextTransform::Capitalize, heapStyles[22].textTransform)
      << "a rule with only text-transform was dropped";
  EXPECT_EQ(CssTextTransform::None, heapStyles[23].textTransform);
  EXPECT_EQ(-6, heapStyles[23].verticalAlignShift);

  BuildArena arena(64 * 1024);
  ASSERT_TRUE(arena.valid());
  parser.clear();
  parser.setIndexArena(&arena);
  parser.setLeanResolve(true);
  ASSERT_TRUE(parser.loadFromCache());
  const std::vector<CssStyle> residentStyles = resolveAll(parser);
  for (size_t i = 0; i < probes.size(); ++i) {
    EXPECT_TRUE(stylesEqual(heapStyles[i], residentStyles[i]))
        << "field round-trip mismatch for " << probes[i].first << "." << probes[i].second;
  }
  parser.clear();
  removePath(cacheDir);
  std::error_code rmEc;
  std::filesystem::remove(cssPath, rmEc);  // best-effort; see removePath()
}

// Regression: font-size from stylesheets must survive the disk-cache round trip.
// Before cache v13, writeCssStylePayload dropped fontSizeMultiplier, so class-based
// font-size (e.g. Alice's mouse-tale .taleN spans) silently vanished on device —
// only inline style="" attributes (which bypass the cache) kept their sizes.
// Class and id names are case-sensitive in XHTML. Both sides used to be lowercased, so The
// Anarchy's paragraph rule `.Dial` (display:block, 0.75em, a hanging indent) also styled every
// `<span class="dial">` speaker name inside those paragraphs. Only the element name folds.
TEST(CssParserCache, ClassAndIdNamesMatchCaseSensitively) {
  const std::string cacheDir = makeTempDir();
  ASSERT_FALSE(cacheDir.empty());

  const std::string css =
      ".Dial { display: block; font-size: 0.75em; }\n"
      ".dial { padding-right: 0.75em; }\n"
      "#Note { text-align: right; }\n"
      "P.Big { font-weight: bold; }\n";
  std::string cssPath;
  ASSERT_TRUE(writeTempCssFile(std::vector<uint8_t>(css.begin(), css.end()), cssPath));

  CssParser parser(cacheDir);
  ASSERT_TRUE(compileCache(parser, cssPath));

  // The heap path, then the arena-resident one: they key the rules differently.
  BuildArena arena(64 * 1024);
  ASSERT_TRUE(arena.valid());
  for (const bool resident : {false, true}) {
    SCOPED_TRACE(resident ? "arena-resident" : "heap");
    parser.clear();
    if (resident) {
      parser.setIndexArena(&arena);
      parser.setLeanResolve(true);
    }
    ASSERT_TRUE(parser.loadFromCache());

    const CssStyle speaker = parser.resolveStyle("span", "dial");
    EXPECT_FALSE(speaker.hasDisplay()) << ".Dial reached class=\"dial\"";
    EXPECT_FALSE(speaker.hasFontSizeMultiplier()) << ".Dial reached class=\"dial\"";
    EXPECT_TRUE(speaker.hasPaddingRight());

    const CssStyle paragraph = parser.resolveStyle("p", "Dial");
    EXPECT_TRUE(paragraph.hasDisplay());
    EXPECT_FALSE(paragraph.hasPaddingRight()) << ".dial reached class=\"Dial\"";

    EXPECT_TRUE(parser.resolveStyle("div", "", "Note").hasTextAlign());
    EXPECT_FALSE(parser.resolveStyle("div", "", "note").hasTextAlign()) << "#Note reached id=\"note\"";

    // The element name still folds: `P.Big` is `p.Big`.
    EXPECT_TRUE(parser.resolveStyle("p", "Big").hasFontWeight());
    EXPECT_FALSE(parser.resolveStyle("p", "big").hasFontWeight());
  }
  parser.clear();
  removePath(cacheDir);
  std::error_code rmEc;
  std::filesystem::remove(cssPath, rmEc);  // best-effort; see removePath()
}

TEST(CssParserCache, FontSizeMultiplierSurvivesDiskCache) {
  const std::string cacheDir = makeTempDir();
  ASSERT_FALSE(cacheDir.empty());

  const std::string css =
      ".tale1 { font-size: 95% }\n"
      ".tale5 { font-size: 55% }\n"
      ".em120 { font-size: 1.2em }\n"
      ".plain { text-align: center }\n";
  std::string cssPath;
  ASSERT_TRUE(writeTempCssFile(std::vector<uint8_t>(css.begin(), css.end()), cssPath));

  CssParser parser(cacheDir);
  ASSERT_TRUE(compileCache(parser, cssPath));

  // Fresh state: resolve purely from the cache file, as the device does.
  parser.clear();
  ASSERT_TRUE(parser.loadFromCache());

  const CssStyle tale1 = parser.resolveStyle("span", "tale1");
  ASSERT_TRUE(tale1.hasFontSizeMultiplier());
  EXPECT_EQ(tale1.fontSizeMultiplier, TextScale::percent(95));

  const CssStyle tale5 = parser.resolveStyle("span", "tale5");
  ASSERT_TRUE(tale5.hasFontSizeMultiplier());
  EXPECT_EQ(tale5.fontSizeMultiplier, TextScale::percent(55));

  const CssStyle em120 = parser.resolveStyle("span", "em120");
  ASSERT_TRUE(em120.hasFontSizeMultiplier());
  EXPECT_EQ(em120.fontSizeMultiplier, TextScale::percent(120));

  // A rule without font-size must not gain one through the new payload bytes.
  const CssStyle plain = parser.resolveStyle("span", "plain");
  EXPECT_FALSE(plain.hasFontSizeMultiplier());

  removePath(cacheDir);
  std::error_code rmEc;
  std::filesystem::remove(cssPath, rmEc);  // best-effort; see removePath()
}

// Regression (cache v14): list-style-type:none and page-break-before/after from
// stylesheets must survive the disk-cache round trip. Same defect class as the
// v13 font-size fix — parsed correctly, then dropped by write/readCssStylePayload.
TEST(CssParserCache, ListStyleAndPageBreaksSurviveDiskCache) {
  const std::string cacheDir = makeTempDir();
  ASSERT_FALSE(cacheDir.empty());

  const std::string css =
      ".plainlist { list-style-type: none }\n"
      ".l1 { list-style-type: decimal }\n"
      ".l2 { list-style-type: lower-alpha }\n"
      ".l3 { list-style-type: upper-alpha }\n"
      ".l4 { list-style-type: lower-roman }\n"
      ".l5 { list-style: upper-roman inside; vertical-align: 2px }\n"
      ".l6 { list-style-type: disc }\n"
      ".chapter { page-break-before: always }\n"
      ".part { page-break-after: always }\n"
      ".plain { text-align: center }\n";
  std::string cssPath;
  ASSERT_TRUE(writeTempCssFile(std::vector<uint8_t>(css.begin(), css.end()), cssPath));

  CssParser parser(cacheDir);
  ASSERT_TRUE(compileCache(parser, cssPath));
  parser.clear();
  ASSERT_TRUE(parser.loadFromCache());

  const CssStyle plainlist = parser.resolveStyle("ul", "plainlist");
  EXPECT_TRUE(plainlist.hasListStyle());
  EXPECT_EQ(plainlist.listStyle, CssListStyle::None);
  EXPECT_EQ(parser.resolveStyle("ol", "l1").listStyle, CssListStyle::Decimal);
  EXPECT_EQ(parser.resolveStyle("ol", "l2").listStyle, CssListStyle::LowerAlpha);
  EXPECT_EQ(parser.resolveStyle("ol", "l3").listStyle, CssListStyle::UpperAlpha);
  EXPECT_EQ(parser.resolveStyle("ol", "l4").listStyle, CssListStyle::LowerRoman);
  EXPECT_EQ(parser.resolveStyle("ol", "l5").listStyle, CssListStyle::UpperRoman);
  EXPECT_TRUE(parser.resolveStyle("ol", "l6").hasListStyle());
  EXPECT_EQ(parser.resolveStyle("ol", "l6").listStyle, CssListStyle::Disc);

  const CssStyle chapter = parser.resolveStyle("div", "chapter");
  EXPECT_TRUE(chapter.hasPageBreakBefore());
  EXPECT_TRUE(chapter.pageBreakBefore);
  EXPECT_FALSE(chapter.pageBreakAfter);

  const CssStyle part = parser.resolveStyle("div", "part");
  EXPECT_TRUE(part.hasPageBreakAfter());
  EXPECT_TRUE(part.pageBreakAfter);
  EXPECT_FALSE(part.pageBreakBefore);

  const CssStyle plain = parser.resolveStyle("p", "plain");
  EXPECT_FALSE(plain.hasListStyle());
  EXPECT_FALSE(plain.hasPageBreakBefore());
  EXPECT_FALSE(plain.hasPageBreakAfter());

  removePath(cacheDir);
  std::error_code rmEc;
  std::filesystem::remove(cssPath, rmEc);  // best-effort; see removePath()
}

// The compile stages each rule in a temp file and synced it before every one: on the card a sync
// writes the file's data and its directory entry, a few ms each, so a stylesheet of a few hundred
// rules cost seconds of a first open (X3, 2026-10-20: King's Avatar's two stylesheets, 1.7 s). The
// sync is only needed when a rule redeclared next to its first declaration is read back through a
// second handle to merge them; the rules still compile the same.
TEST(CssParserCache, CompilingSyncsTheStagingFileOnlyToReadARuleBack) {
  const std::string cacheDir = makeTempDir();
  ASSERT_FALSE(cacheDir.empty());
  constexpr int kRules = 400;
  std::string css;
  for (int i = 0; i < kRules; ++i) {
    css += ".r" + std::to_string(i) + " { margin-left: " + std::to_string(i % 7) + "em; font-style: italic }\n";
  }
  // Three adjacent redeclarations, merged with the rule before them.
  css += ".r399 { font-weight: bold }\n.r399 { text-align: center }\n";
  css += ".extra { font-weight: bold }\n.extra { font-style: italic }\n";
  std::string cssPath;
  ASSERT_TRUE(writeTempCssFile(std::vector<uint8_t>(css.begin(), css.end()), cssPath));

  CssParser parser(cacheDir);
  FsFile::flushes = 0;
  ASSERT_TRUE(compileCache(parser, cssPath));
  const size_t flushes = FsFile::flushes;
  std::printf("[ css      ] %d rules compiled with %zu flushes of the staging file\n", kRules + 2, flushes);
  EXPECT_LE(flushes, 8u) << "a flush per rule was ~" << kRules;

  const CssStyle merged = parser.resolveStyle("p", "r399");
  EXPECT_EQ(merged.fontStyle, CssFontStyle::Italic);
  EXPECT_EQ(merged.fontWeight, CssFontWeight::Bold);
  EXPECT_EQ(merged.textAlign, CssTextAlign::Center);
  const CssStyle extra = parser.resolveStyle("p", "extra");
  EXPECT_EQ(extra.fontWeight, CssFontWeight::Bold);
  EXPECT_EQ(extra.fontStyle, CssFontStyle::Italic);

  removePath(cacheDir);
  std::error_code rmEc;
  std::filesystem::remove(cssPath, rmEc);
}

// The compile stages each rule to a file and ends by copying the live ones into the cache, and both
// went a field at a time: four writes a staged rule, then a seek and three reads of the staging
// file, four writes, and the rule's index entry written twice -- about fourteen card calls a rule,
// 5200 for these 400 (0.09 s on the X3, King's Avatar's 800 rules twice that). Now a staged rule is
// one write and the finish goes through windows; the rules come out the same, a rule redeclared
// further on included.
TEST(CssParserCache, FinishingTheCompileWritesTheRulesInAFewCalls) {
  const std::string cacheDir = makeTempDir();
  ASSERT_FALSE(cacheDir.empty());
  constexpr int kRules = 400;
  std::string css;
  for (int i = 0; i < kRules; ++i) {
    css += ".r" + std::to_string(i) + " { margin-left: " + std::to_string(i % 7) + "em; font-style: italic }\n";
  }
  css += ".r5 { font-weight: bold }\n";  // redeclared far from its first: kept as a second record
  std::string cssPath;
  ASSERT_TRUE(writeTempCssFile(std::vector<uint8_t>(css.begin(), css.end()), cssPath));

  CssParser parser(cacheDir);
  ASSERT_TRUE(parser.beginCacheCompile());
  const size_t stageBefore = FsFile::calls;
  {
    FsFile cssFile;
    ASSERT_TRUE(Storage.openFileForRead("CSS", cssPath.c_str(), cssFile));
    ASSERT_TRUE(parser.appendCompiledFromStream(cssFile));
  }
  const size_t stageCalls = FsFile::calls - stageBefore;
  const size_t callsBefore = FsFile::calls;
  ASSERT_TRUE(parser.endCacheCompile());
  const size_t calls = FsFile::calls - callsBefore;
  std::printf("[ css      ] %d rules: staged in %zu card calls, the compile's finish took %zu\n", kRules + 1,
              stageCalls, calls);
  EXPECT_LE(stageCalls, static_cast<size_t>(kRules + kRules / 4)) << "four writes a rule were ~1600";
  EXPECT_LE(calls, static_cast<size_t>(kRules / 4)) << "a field at a time was ~10 a rule";

  const CssStyle r5 = parser.resolveStyle("p", "r5");
  EXPECT_EQ(r5.fontWeight, CssFontWeight::Bold);
  EXPECT_EQ(r5.fontStyle, CssFontStyle::Italic);
  EXPECT_TRUE(r5.hasMarginLeft());
  EXPECT_EQ(r5.marginLeft.value, cssNumber(5));
  const CssStyle r398 = parser.resolveStyle("p", "r398");
  EXPECT_EQ(r398.marginLeft.value, cssNumber(398 % 7));
  parser.clear();
  ASSERT_TRUE(parser.loadFromCache());
  EXPECT_EQ(parser.ruleCount(), static_cast<size_t>(kRules + 1));
  EXPECT_TRUE(stylesEqual(r5, parser.resolveStyle("p", "r5")));

  // Lent a region, as a first open does, the windows come out of it and go back.
  const std::string lentDir = makeTempDir();
  ASSERT_FALSE(lentDir.empty());
  BuildArena arena(8192);
  ASSERT_TRUE(arena.valid());
  CssParser lent(lentDir);
  ASSERT_TRUE(lent.beginCacheCompile());
  {
    FsFile cssFile;
    ASSERT_TRUE(Storage.openFileForRead("CSS", cssPath.c_str(), cssFile));
    ASSERT_TRUE(lent.appendCompiledFromStream(cssFile));
  }
  ASSERT_TRUE(lent.endCacheCompile(&arena));
  EXPECT_GE(arena.highWater(), 4096u) << "the windows were taken from the region";
  EXPECT_EQ(arena.used(), 0u);
  EXPECT_TRUE(stylesEqual(r5, lent.resolveStyle("p", "r5")));
  removePath(lentDir);

  removePath(cacheDir);
  std::error_code rmEc;
  std::filesystem::remove(cssPath, rmEc);
}

// A selector declared in several places has one record per declaration, and a lookup from the card
// reads them all into one style. A record read only the fields its payload carries, so one without a
// font-size kept the previous record's, under its own, later order: it could override the size the
// stylesheet ends on. Which record is read last is the index sort's choice among equal hashes, so the
// stylesheets vary their size until the sort has shuffled the records. Found by syfq91 (witchling-reader
// f3e3e1b98), where libc++ sorted an h1 that lost its size.
TEST(CssParserCache, ARuleWithoutAFontSizeTakesNoneFromTheRuleReadBeforeIt) {
  for (const int filler : {40, 120, 300}) {  // four runs of filler stay under MAX_RULES (1500)
    SCOPED_TRACE("filler rules between declarations: " + std::to_string(filler));
    const std::string cacheDir = makeTempDir();
    ASSERT_FALSE(cacheDir.empty());
    std::string css;
    int n = 0;
    const auto fill = [&] {
      for (int i = 0; i < filler; ++i) css += ".f" + std::to_string(n++) + " { text-indent: 1em }\n";
    };
    css += "h1 { font-size: 3em }\n";
    fill();
    css += "h1 { margin-top: 1em }\n";
    fill();
    css += "h1 { font-size: 2em }\n";
    fill();
    css += "h1 { margin-bottom: 1em }\n";
    fill();
    css += "h1 { text-align: center }\n";
    std::string cssPath;
    ASSERT_TRUE(writeTempCssFile(std::vector<uint8_t>(css.begin(), css.end()), cssPath));

    CssParser parser(cacheDir);
    ASSERT_TRUE(compileCache(parser, cssPath));
    parser.clear();
    ASSERT_TRUE(parser.loadFromCache());  // no arena: every h1 record is read from the card

    const CssStyle h1 = parser.resolveStyle("h1", "");
    ASSERT_TRUE(h1.hasFontSizeMultiplier());
    EXPECT_EQ(h1.fontSizeMultiplier, TextScale::ratio(2, 1)) << "the last font-size declared is 2em";
    EXPECT_TRUE(h1.hasMarginTop());
    EXPECT_TRUE(h1.hasMarginBottom());
    EXPECT_EQ(h1.textAlign, CssTextAlign::Center);

    removePath(cacheDir);
    std::error_code rmEc;
    std::filesystem::remove(cssPath, rmEc);
  }
}

namespace {

// A compiled book one of whose rules the card does not give, with the index on the heap or in a region that has no
// room for the styles: either way a rule is read from the card when it is looked up.
struct RuleReadFailure : testing::Test {
  static constexpr int kFiller = 400;
  static constexpr size_t kRules = kFiller + 4;
  std::string dir = makeTempDir();
  std::string cssPath;
  std::string cache;
  BuildArena region{kRules * 8 + 256};
  bool lends = false;
  std::unique_ptr<CssParser> parser;

  void SetUp() override {
    std::string css = ".note { margin-top: 1em }\n.kxfrw { margin-top: 1em }\nh1 { margin-top: 1em }\n";
    for (int i = 0; i < kFiller; ++i) {
      css += ".f" + std::to_string(i) + " { margin-left: " + std::to_string(i + 1) + "px }\n";
    }
    css += "h1 { text-align: center }\n";
    ASSERT_TRUE(writeTempCssFile(std::vector<uint8_t>(css.begin(), css.end()), cssPath));
  }
  void TearDown() override {
    accept();
    parser.reset();  // before the region its index is in
    removePath(dir);
    std::error_code ec;
    std::filesystem::remove(cssPath, ec);
  }

  void compileAndLoad(const bool lent) {
    parser = std::make_unique<CssParser>(dir);
    ASSERT_TRUE(compileCache(*parser, cssPath));
    std::ifstream in(dir + "/css_rules.cache", std::ios::binary);
    cache.assign(std::istreambuf_iterator<char>(in), {});
    parser->clear();
    parser->setLeanResolve(true);  // as every build does
    lends = lent;
    nextBuild();
    ASSERT_EQ(kRules, parser->ruleCount());
    ASSERT_FALSE(parser->isArenaResident());
  }
  // As one chapter's build ends and the next one's starts.
  void nextBuild() {
    parser->clearCaches();
    region.reset();
    parser->setIndexArena(lends ? &region : nullptr);
    ASSERT_TRUE(parser->loadFromCache());
    parser->resetResolveStats();
  }
  // The last record of `selector`: the length of its text (2 bytes), the text, its order (2 bytes), its style.
  long recordOf(const std::string& selector) const {
    const size_t at = cache.rfind(std::string{static_cast<char>(selector.size()), '\0'} + selector);
    EXPECT_NE(std::string::npos, at);
    return static_cast<long>(at);
  }
  static void refuse(const long offset, const int times) {
    HalFile::failReadAt = offset;
    HalFile::failReadAtTimes = times;
  }
  static void accept() {
    refuse(-1, -1);
    HalStorage::failReadOpens = false;
  }
  bool noteHasItsMargin() const { return parser->resolveStyle("p", "note").hasMarginTop(); }
  uint32_t missed() const { return parser->getResolveStats().lowHeapSkips; }
};

}  // namespace

TEST_F(RuleReadFailure, ARuleTheCardRefusesOnceIsReadAgain) {
  for (const bool lent : {false, true}) {
    compileAndLoad(lent);
    for (const long part : {0, 2, 7, 9}) {
      SCOPED_TRACE((lent ? "region, " : "heap, ") + std::to_string(part));
      nextBuild();
      refuse(recordOf(".note") + part, 1);
      EXPECT_TRUE(noteHasItsMargin());
      EXPECT_EQ(-1, HalFile::failReadAt) << "the read never came";
      EXPECT_FALSE(parser->missedRules());
    }
  }
}

// Taken for a rule the book does not have, it was left out of the chapter, and the chapter was kept as whole.
TEST_F(RuleReadFailure, ARuleTheCardRefusesIsMissedAndAskedForByTheNextBuild) {
  for (const bool lent : {false, true}) {
    compileAndLoad(lent);
    for (const long part : {0, 2, 7, 9}) {
      SCOPED_TRACE((lent ? "region, " : "heap, ") + std::to_string(part));
      nextBuild();
      refuse(recordOf(".note") + part, 3);
      EXPECT_FALSE(noteHasItsMargin());
      EXPECT_TRUE(parser->missedRules());
      // Not asked for at every element of the class: such a read takes its time, and a chapter has thousands of them.
      const uint32_t before = missed();
      EXPECT_FALSE(noteHasItsMargin());
      EXPECT_EQ(1, HalFile::failReadAtTimes);
      EXPECT_EQ(before, missed());
      accept();
      nextBuild();
      EXPECT_TRUE(noteHasItsMargin());
      EXPECT_FALSE(parser->missedRules());
    }
    nextBuild();
    HalStorage::failReadOpens = true;
    EXPECT_FALSE(noteHasItsMargin());
    EXPECT_TRUE(parser->missedRules());
    accept();
    nextBuild();
    EXPECT_TRUE(noteHasItsMargin());
  }
}

// The index a chapter leaves on the heap serves whoever resolves next, also without a loadFromCache(): the measurements
// of the body size and of the book's font start a count of their own, and theirs did not tell of the rule.
TEST_F(RuleReadFailure, AnIndexThatLacksARuleIsNotLeftBehind) {
  compileAndLoad(false);
  refuse(recordOf(".note"), 2);
  EXPECT_FALSE(noteHasItsMargin());
  parser->clearCaches();
  parser->resetResolveStats();
  EXPECT_TRUE(noteHasItsMargin());
  EXPECT_FALSE(parser->missedRules());
}

// h1 is declared twice, a record each. The one that reads is used, and is not taken for all there is.
TEST_F(RuleReadFailure, TheOtherRulesOfTheSelectorStand) {
  for (const bool lean : {false, true}) {  // without it a selector's only rule is held in memory (cacheHotRule)
    SCOPED_TRACE(lean);
    compileAndLoad(false);
    parser->setLeanResolve(lean);
    refuse(recordOf("h1"), 2);
    for (int element = 0; element < 3; ++element) {
      const CssStyle h1 = parser->resolveStyle("h1", "");
      EXPECT_TRUE(h1.hasMarginTop());
      EXPECT_FALSE(h1.hasTextAlign());
    }
    EXPECT_TRUE(parser->missedRules());
    EXPECT_EQ(-1, HalFile::failReadAt) << "read again, and no more";
    nextBuild();
    const CssStyle h1 = parser->resolveStyle("h1", "");
    EXPECT_TRUE(h1.hasMarginTop());
    EXPECT_EQ(h1.textAlign, CssTextAlign::Center);
    EXPECT_FALSE(parser->missedRules());
  }
}

// The two names have one hash. The record found by it is read whole and is another selector's: nothing is missed.
TEST_F(RuleReadFailure, AnotherSelectorsRuleIsNoneMissed) {
  compileAndLoad(false);
  EXPECT_TRUE(parser->resolveStyle("p", "kxfrw").hasMarginTop());
  const size_t opens = FsFile::opens;
  EXPECT_FALSE(parser->resolveStyle("p", "qkexa").hasMarginTop());
  EXPECT_EQ(opens + 1, FsFile::opens) << "fixture: the hashes differ";
  EXPECT_FALSE(parser->missedRules());
}

// Every section build loads the ruleset into its arena (RESIDENT), and the load read each rule's
// 77-byte style a field at a time: ~33 SdFat calls a rule, every build -- 3384 calls for the 84
// rules of the first page of a King's Avatar-shaped book, ~0.06 s on the X3 per 100 rules. One
// read for the payload makes it four a rule; what resolves is the same.
TEST(CssParserArena, LoadingTheRulesetIntoTheArenaReadsEachRuleInAFewCalls) {
  const std::string cacheDir = makeTempDir();
  ASSERT_FALSE(cacheDir.empty());
  constexpr int kRules = 400;
  std::string css;
  for (int i = 0; i < kRules; ++i) {
    css += ".r" + std::to_string(i) + " { margin-left: " + std::to_string(i % 7) +
           "em; text-indent: " + std::to_string(i % 3) + "em; font-style: italic }\n";
  }
  std::string cssPath;
  ASSERT_TRUE(writeTempCssFile(std::vector<uint8_t>(css.begin(), css.end()), cssPath));
  CssParser parser(cacheDir);
  ASSERT_TRUE(compileCache(parser, cssPath));
  parser.clear();
  ASSERT_TRUE(parser.loadFromCache());
  const CssStyle heap = parser.resolveStyle("p", "r123");

  BuildArena arena(kRules * 128 + 8192);
  ASSERT_TRUE(arena.valid());
  parser.clear();
  parser.setIndexArena(&arena);
  parser.setLeanResolve(true);
  const size_t callsBefore = FsFile::calls;
  ASSERT_TRUE(parser.loadFromCache());
  const size_t calls = FsFile::calls - callsBefore;
  std::printf("[ css      ] %d rules loaded into the arena in %zu card calls\n", kRules, calls);
  EXPECT_LE(calls, static_cast<size_t>(6 * kRules)) << "a field at a time was ~33 a rule";
  EXPECT_TRUE(stylesEqual(heap, parser.resolveStyle("p", "r123")));
  parser.clear();  // drop the arena view before the arena is destroyed

  removePath(cacheDir);
  std::error_code rmEc;
  std::filesystem::remove(cssPath, rmEc);
}

// A compile that hits MAX_RULES mid-stream persists a cache that holds the first MAX_RULES rules
// and is STAMPED truncated (flags byte bit 1), so the book is parsed once and every later open
// says what is missing (rulesTruncated()). It used to write no cache at all, which re-parsed the
// book -- and hit the same cap -- on every open: the styles past the cap were lost either way,
// only slower and silently (memory audit 2026-09, R4).
TEST(CssParserCache, RuleCapExceededPersistsACacheMarkedTruncated) {
  const std::string cacheDir = makeTempDir();
  ASSERT_FALSE(cacheDir.empty());

  // One more unique selector than MAX_RULES (1500) so the compile pipeline hits the cap
  // mid-stream, matching an Amazon-style per-chapter EPUB with more unique classes than fit.
  std::string css;
  css.reserve(64 * 1024);
  for (size_t i = 0; i < 1600; ++i) {
    css += ".rule" + std::to_string(i) + " { font-weight: bold }\n";
  }
  std::string cssPath;
  ASSERT_TRUE(writeTempCssFile(std::vector<uint8_t>(css.begin(), css.end()), cssPath));

  {
    CssParser parser(cacheDir);
    ASSERT_TRUE(parser.beginCacheCompile());
    {
      FsFile cssFile;
      ASSERT_TRUE(Storage.openFileForRead("CSS", cssPath.c_str(), cssFile));
      parser.appendCompiledFromStream(cssFile);
    }
    EXPECT_TRUE(parser.endCacheCompile());
    EXPECT_TRUE(parser.hasCache());
    EXPECT_TRUE(parser.rulesTruncated());
  }

  // A fresh parser loading that cache knows it is truncated, serves the rules that fit, and
  // resolves nothing for the ones past the cap.
  CssParser loaded(cacheDir);
  ASSERT_TRUE(loaded.hasCache());
  ASSERT_TRUE(loaded.loadFromCache());
  EXPECT_TRUE(loaded.rulesTruncated());
  EXPECT_EQ(loaded.ruleCount(), 1500u);
  EXPECT_TRUE(loaded.resolveStyle("p", "rule0").defined.anySet());
  EXPECT_TRUE(loaded.resolveStyle("p", "rule1499").defined.anySet());
  EXPECT_FALSE(loaded.resolveStyle("p", "rule1599").defined.anySet());

  removePath(cacheDir);
  std::error_code rmEc;
  std::filesystem::remove(cssPath, rmEc);  // best-effort; see removePath()
}

// The record is an address and is decoded whole (BookFonts): a percent sign of the sheet's own folder is escaped in it.
TEST(CssParserFonts, AFontKeepsThePercentSignOfItsSheetsFolder) {
  const std::string css = "@font-face { font-family: F; src: url(f%201.ttf); }\n";
  std::string cssPath;
  ASSERT_TRUE(writeTempCssFile(std::vector<uint8_t>(css.begin(), css.end()), cssPath));
  const std::string cacheDir = makeTempDir();
  CssParser parser(cacheDir);
  ASSERT_TRUE(parser.beginCacheCompile());
  parser.setStylesheetPath("50%41 a/main.css");
  FsFile cssFile;
  ASSERT_TRUE(Storage.openFileForRead("CSS", cssPath.c_str(), cssFile));
  ASSERT_TRUE(parser.appendCompiledFromStream(cssFile));
  cssFile.close();
  ASSERT_TRUE(parser.endCacheCompile());
  std::string records;
  ASSERT_TRUE(CssParser::loadFontFaces(cacheDir, records));
  std::string_view rest(records);
  CssParser::FontFace face;
  ASSERT_TRUE(CssParser::nextFontFace(rest, face));
  EXPECT_EQ("50%41 a/f 1.ttf", FsHelpers::bookPathOf({}, face.href));
  parser.clear();
  removePath(cacheDir);
  std::error_code rmEc;
  std::filesystem::remove(cssPath, rmEc);
}

// Background pictures (CssParser::backgroundImageFor). They live outside the style records, in a
// side file written at the end of the compile, so the test that matters is the one that compiles,
// drops everything and asks again -- the reader asks long after the compile, from a fresh parser.
TEST(CssParserBackground, ParsesTheUrlAndTheRepeatOfADeclarationList) {
  const auto bg = CssParser::parseBackground(
      "width: 600px; BACKGROUND-IMAGE: url( \"img/hole.png\" ); background-repeat: no-repeat");
  EXPECT_TRUE(bg.declared);
  EXPECT_EQ("img/hole.png", bg.url);
  EXPECT_TRUE(bg.noRepeat);

  const auto shorthand = CssParser::parseBackground("background: #fff url('a.png') no-repeat center top");
  EXPECT_EQ("a.png", shorthand.url);
  EXPECT_TRUE(shorthand.noRepeat);

  const auto tiled = CssParser::parseBackground("background-image: url(tile.png)");
  EXPECT_EQ("tile.png", tiled.url);
  EXPECT_FALSE(tiled.noRepeat);

  // A colour or `none` replaces the picture; data: and remote URLs are not in the book.
  EXPECT_TRUE(CssParser::parseBackground("background-image: url(a.png); background: white").declared);
  EXPECT_TRUE(CssParser::parseBackground("background-image: url(a.png); background: white").url.empty());
  EXPECT_TRUE(CssParser::parseBackground("background-image: url(data:image/png;base64,AAAA)").url.empty());
  EXPECT_TRUE(CssParser::parseBackground("background-image: url(http://example.com/a.png)").url.empty());
  EXPECT_FALSE(CssParser::parseBackground("margin: 0; color: red").declared);
}

TEST(CssParserBackground, CompiledPicturesSurviveAFreshParser) {
  const std::string css =
      "table.rabbithole { width: 600px; text-align: center;\n"
      "  background-image: url(23934376999044308_p0003-rabbithole.png); background-repeat: no-repeat }\n"
      ".only-picture { background: url(\"../Images/only.png\") no-repeat }\n"  // no style declaration at all
      ".tiled { background-image: url(paper.png) }\n"                          // repeats: a texture
      ".cancelled { background-image: url(x.png); background-repeat: no-repeat }\n"
      ".cancelled { background: none }\n"
      "div#hero { background: url(hero.png) no-repeat }\n";
  const std::vector<uint8_t> cssData(css.begin(), css.end());
  std::string cssPath;
  ASSERT_TRUE(writeTempCssFile(cssData, cssPath));
  const std::string cacheDir = makeTempDir();

  {
    CssParser parser(cacheDir);
    ASSERT_TRUE(parser.beginCacheCompile());
    parser.setStylesheetPath("OEBPS/Styles/main.css");
    FsFile cssFile;
    ASSERT_TRUE(Storage.openFileForRead("CSS", cssPath.c_str(), cssFile));
    ASSERT_TRUE(parser.appendCompiledFromStream(cssFile));
    cssFile.close();
    ASSERT_TRUE(parser.endCacheCompile());
  }

  CssParser parser(cacheDir);
  ASSERT_TRUE(parser.loadFromCache());
  const std::string* hole = parser.backgroundImageFor("table", "rabbithole");
  ASSERT_NE(nullptr, hole);
  EXPECT_EQ("OEBPS/Styles/23934376999044308_p0003-rabbithole.png", *hole);  // the sheet's directory
  const std::string* only = parser.backgroundImageFor("div", "other only-picture");
  ASSERT_NE(nullptr, only);
  EXPECT_EQ("OEBPS/Styles/../Images/only.png", *only);  // the parser normalises it
  EXPECT_EQ(nullptr, parser.backgroundImageFor("div", "tiled"));
  EXPECT_EQ(nullptr, parser.backgroundImageFor("p", "cancelled"));
  EXPECT_EQ(nullptr, parser.backgroundImageFor("table", ""));  // the rule was table.rabbithole
  const std::string* hero = parser.backgroundImageFor("div", "", "hero");
  ASSERT_NE(nullptr, hero);
  EXPECT_EQ("OEBPS/Styles/hero.png", *hero);
  EXPECT_EQ(nullptr, parser.backgroundImageFor("div", "", "HERO"));  // id names keep their case

  // clear() ends a build; the next one reads the side file again.
  parser.clear();
  EXPECT_NE(nullptr, parser.backgroundImageFor("table", "rabbithole"));

  removePath(cacheDir);
  std::error_code rmEc;
  std::filesystem::remove(cssPath, rmEc);
}

TEST(CssParserBackground, ABookWithoutPicturesLeavesNoSideFile) {
  const std::string css = "p { margin: 0 }\n.tiled { background-image: url(paper.png) }\n";
  const std::vector<uint8_t> cssData(css.begin(), css.end());
  std::string cssPath;
  ASSERT_TRUE(writeTempCssFile(cssData, cssPath));
  const std::string cacheDir = makeTempDir();
  CssParser parser(cacheDir);
  ASSERT_TRUE(compileCache(parser, cssPath));
  EXPECT_FALSE(std::filesystem::exists(std::filesystem::path(cacheDir) / "css_bg.bin"));
  EXPECT_EQ(nullptr, parser.backgroundImageFor("div", "tiled"));
  removePath(cacheDir);
  std::error_code rmEc;
  std::filesystem::remove(cssPath, rmEc);
}

// @font-face rules and font-family: what a book's embedded fonts are and which elements ask for
// them. Ported from crosspoint-reader PR #3934 (Justin Mitchell): CollectsFontFacesAndFontFamilies,
// reworked for this parser's compile path and side file.
TEST(CssParserFonts, FontFamilyIsTheFirstFamilyHashedAndSurvivesTheCache) {
  const std::string css =
      ".end { font-family: \"KubisHandscript\", serif; text-align: center }\n"
      ".plain { font-family: serif }\n"  // generic: the reader's font, or the built-in serif
      ".spaced { font-family:  'EB   Garamond' , Georgia }\n"
      ".only { font-family: Garamond }\n"  // a rule with nothing else is kept
      ".sans { font-family: 'Gill Sans', Helvetica, sans-serif, serif }\n"
      ".mono { font-family: Courier, monospace, serif }\n"  // the list's first generic has its say
      ".keyword { font-family: inherit }\n";
  std::string cssPath;
  ASSERT_TRUE(writeTempCssFile(std::vector<uint8_t>(css.begin(), css.end()), cssPath));
  const std::string cacheDir = makeTempDir();
  CssParser parser(cacheDir);
  ASSERT_TRUE(compileCache(parser, cssPath));
  ASSERT_TRUE(parser.loadFromCache());

  const CssStyle end = parser.resolveStyle("p", "end");
  ASSERT_TRUE(end.defined.fontFamily);
  EXPECT_EQ(CssParser::fontFamilyHash("kubishandscript") | CssFontFamily::kSerif, end.fontFamily);
  EXPECT_EQ(CssTextAlign::Center, end.textAlign);
  const CssStyle plain = parser.resolveStyle("p", "plain");
  ASSERT_TRUE(plain.defined.fontFamily);
  EXPECT_EQ(CssFontFamily::kSerif, plain.fontFamily);
  EXPECT_EQ(0u, CssFontFamily::identity(plain.fontFamily));
  EXPECT_EQ(CssParser::fontFamilyHash("eb garamond"), parser.resolveStyle("p", "spaced").fontFamily);
  EXPECT_EQ(CssParser::fontFamilyHash("Garamond"), parser.resolveStyle("p", "only").fontFamily);
  EXPECT_EQ(CssParser::fontFamilyHash("gill sans") | CssFontFamily::kSansSerif,
            parser.resolveStyle("p", "sans").fontFamily);
  EXPECT_EQ(CssParser::fontFamilyHash("courier"), parser.resolveStyle("p", "mono").fontFamily);
  EXPECT_EQ(0u, parser.resolveStyle("p", "keyword").fontFamily);
  EXPECT_FALSE(parser.resolveStyle("p", "").defined.fontFamily);
  EXPECT_NE(0u, CssParser::fontFamilyHash(""));  // never 0, which means the reader's font
  EXPECT_EQ(0u, CssParser::fontFamilyHash("Garamond") & CssFontFamily::kGenericMask);  // the generic's bits

  // Inline styles take the same path.
  EXPECT_EQ(CssParser::fontFamilyHash("Garamond"), CssParser::parseInlineStyle("font-family: GARAMOND").fontFamily);

  parser.clear();
  removePath(cacheDir);
  std::error_code rmEc;
  std::filesystem::remove(cssPath, rmEc);
}

TEST(CssParserFonts, FontFacesAreRecordedInASideFile) {
  const std::string css =
      "@font-face { font-family: \"KubisHandscript\"; src: url(../Fonts/kubis.ttf); }\n"
      "@font-face { font-family: 'Garamond'; font-weight: bold; font-style: italic;\n"
      "  src: url('g.woff2') format('woff2'), url(\"g-bi.woff\") format(\"woff\"),\n"
      "       url(\"../Fonts/g-bi.ttf\") format(\"truetype\"); }\n"
      "@font-face { font-family: Web; src: url(w.woff2) format(\"woff2\"); }\n"  // nothing usable
      "@font-face { font-family: Data; src: url(data:font/ttf;base64,AAAA); }\n"
      "@font-face { font-family: Semi; font-weight: 600; src: local('Semi'), url(semi.otf?#x) }\n"
      "@media screen { .x { font-weight: bold } }\n"
      "p { margin: 0 }\n";
  std::string cssPath;
  ASSERT_TRUE(writeTempCssFile(std::vector<uint8_t>(css.begin(), css.end()), cssPath));
  const std::string cacheDir = makeTempDir();
  {
    CssParser parser(cacheDir);
    ASSERT_TRUE(parser.beginCacheCompile());
    parser.setStylesheetPath("OEBPS/Styles/main.css");
    FsFile cssFile;
    ASSERT_TRUE(Storage.openFileForRead("CSS", cssPath.c_str(), cssFile));
    ASSERT_TRUE(parser.appendCompiledFromStream(cssFile));
    cssFile.close();
    ASSERT_TRUE(parser.endCacheCompile());
    // @font-face and @media bodies are not style rules.
    EXPECT_EQ(1u, parser.ruleCount());
    EXPECT_FALSE(parser.resolveStyle("p", "x").hasFontWeight());
  }

  std::string records;
  ASSERT_TRUE(CssParser::loadFontFaces(cacheDir, records));
  std::vector<CssParser::FontFace> faces;
  std::string_view rest(records);
  for (CssParser::FontFace face; CssParser::nextFontFace(rest, face);) faces.push_back(face);
  EXPECT_TRUE(rest.empty());
  ASSERT_EQ(3u, faces.size());
  EXPECT_EQ(CssParser::fontFamilyHash("kubishandscript"), faces[0].family);
  EXPECT_EQ("KubisHandscript", faces[0].name);
  EXPECT_EQ(400, faces[0].weight);
  EXPECT_FALSE(faces[0].italic);
  EXPECT_EQ("OEBPS/Styles/../Fonts/kubis.ttf", faces[0].href);
  EXPECT_EQ("Garamond", faces[1].name);
  EXPECT_EQ(700, faces[1].weight);
  EXPECT_TRUE(faces[1].italic);
  EXPECT_EQ("OEBPS/Styles/../Fonts/g-bi.ttf", faces[1].href);  // TrueType before WOFF, never WOFF2
  EXPECT_EQ(600, faces[2].weight);
  EXPECT_EQ("OEBPS/Styles/semi.otf", faces[2].href);

  // A recompile without faces removes the side file.
  const std::string plain = "p { margin: 0 }\n";
  std::string plainPath;
  ASSERT_TRUE(writeTempCssFile(std::vector<uint8_t>(plain.begin(), plain.end()), plainPath));
  CssParser parser(cacheDir);
  ASSERT_TRUE(compileCache(parser, plainPath));
  EXPECT_FALSE(CssParser::loadFontFaces(cacheDir, records));
  EXPECT_TRUE(records.empty());

  parser.clear();
  removePath(cacheDir);
  std::error_code rmEc;
  std::filesystem::remove(cssPath, rmEc);
  std::filesystem::remove(plainPath, rmEc);
}

// Which src entry a face records: refused kinds (WOFF2, SVG, EOT) by extension or format() first,
// then TrueType over OpenType over anything else, the first of a rank winning; and the at-rule is
// found by its prelude whatever its case or spacing. A damaged record ends the list.
TEST(CssParserFonts, TheSrcEntryIsRankedByWhatTheReaderDraws) {
  const std::string css =
      "@font-face{font-family:A;src:url(a.ttf) format('woff2'), url(a.woff)}\n"
      "@FONT-FACE /* c */ { font-family: B; src: url(b1.otf), url(b2.otf) format('truetype'), url(b3.ttf) }\n"
      "@font-face { font-family: C; src: url(c.eot?#iefix) format('embedded-opentype'), url(c.svg#x),"
      " url(c.woff2), url(c.otf) }\n"
      "@font-face { font-family: D; src: url(d.ttf) format('embedded-opentype'), url(noext) }\n"
      "@import url(other.css);\n"
      "@font-face { font-family: E !important; font-weight: 300; src: url(e.ttf) !important }\n";
  std::string cssPath;
  ASSERT_TRUE(writeTempCssFile(std::vector<uint8_t>(css.begin(), css.end()), cssPath));
  const std::string cacheDir = makeTempDir();
  {
    CssParser parser(cacheDir);
    ASSERT_TRUE(compileCache(parser, cssPath));
    parser.clear();
  }
  std::string records;
  ASSERT_TRUE(CssParser::loadFontFaces(cacheDir, records));
  std::vector<CssParser::FontFace> faces;
  std::string_view rest(records);
  for (CssParser::FontFace face; CssParser::nextFontFace(rest, face);) faces.push_back(face);
  ASSERT_EQ(4u, faces.size());
  EXPECT_EQ("A", faces[0].name);
  EXPECT_EQ("a.woff", faces[0].href);
  EXPECT_EQ("b2.otf", faces[1].href);  // TrueType by its format(), and before b3.ttf
  EXPECT_EQ("c.otf", faces[2].href);
  EXPECT_EQ("E", faces[3].name);
  EXPECT_EQ(300, faces[3].weight);
  EXPECT_EQ("e.ttf", faces[3].href);

  std::string_view damaged(records.data(), records.size() - 1);
  size_t whole = 0;
  for (CssParser::FontFace face; CssParser::nextFontFace(damaged, face);) ++whole;
  EXPECT_EQ(3u, whole);

  removePath(cacheDir);
  std::error_code rmEc;
  std::filesystem::remove(cssPath, rmEc);
}

namespace {
// The stylesheet at `css`, compiled and loaded as the device does; `resident` loads it into an arena.
struct CompiledSheet {
  std::string cacheDir = makeTempDir();
  std::string cssPath;
  BuildArena arena{64 * 1024};
  CssParser parser{cacheDir};
  ::testing::AssertionResult load(const std::string& css, const bool resident) {
    if (!writeTempCssFile(std::vector<uint8_t>(css.begin(), css.end()), cssPath)) {
      return ::testing::AssertionFailure() << "cannot write the sheet";
    }
    if (const auto compiled = compileCache(parser, cssPath); !compiled) return compiled;
    parser.clear();
    if (resident) {
      parser.setIndexArena(&arena);
      parser.setLeanResolve(true);
    }
    if (!parser.loadFromCache()) return ::testing::AssertionFailure() << "loadFromCache failed";
    return ::testing::AssertionSuccess();
  }
  ~CompiledSheet() {
    parser.clear();
    removePath(cacheDir);
    std::error_code ec;
    std::filesystem::remove(cssPath, ec);
  }
};
}  // namespace

// ::first-letter rules are kept apart from the element's own, for its drop cap, through the compile and both loads.
TEST(CssParserFirstLetter, RulesAreKeptForTheFirstLetterOnly) {
  const std::string css =
      "p.first::first-letter { initial-letter: 3; font-weight: bold; }\n"
      ".chapter:first-letter { initial-letter: 2; }\n"
      ".first::first-letter { initial-letter: 4; }\n"  // less specific than p.first's: loses
      "#opening::FIRST-LETTER { initial-letter: 5; }\n"
      "p.first { font-style: italic; }\n"
      // Not read: a pseudo-class before the pseudo-element. Read without it, it would give letters it does not match a
      // drop cap. (Compounds and descendant chains are: CssCascadeTest.)
      "p:first-of-type::first-letter { initial-letter: 6; }\n";
  for (const bool resident : {false, true}) {
    SCOPED_TRACE(resident ? "arena-resident" : "heap");
    CompiledSheet sheet;
    ASSERT_FALSE(sheet.cacheDir.empty());
    ASSERT_TRUE(sheet.load(css, resident));
    const CssParser& parser = sheet.parser;
    EXPECT_TRUE(parser.hasFirstLetterRules());
    const CssStyle letter = parser.resolveFirstLetterStyle("p", "first");
    EXPECT_EQ(3, letter.initialLetterLines());
    EXPECT_EQ(CssFontWeight::Bold, letter.fontWeight);
    EXPECT_FALSE(letter.hasFontStyle());  // the element's own rule is not the letter's
    EXPECT_EQ(2, parser.resolveFirstLetterStyle("div", "chapter").initialLetterLines());
    EXPECT_EQ(5, parser.resolveFirstLetterStyle("p", "", "opening").initialLetterLines());
    EXPECT_EQ(0, parser.resolveFirstLetterStyle("p", "").initialLetterLines());
    // And the element itself takes none of it.
    const CssStyle element = parser.resolveStyle("p", "first");
    EXPECT_FALSE(element.hasInitialLetter());
    EXPECT_EQ(CssFontStyle::Italic, element.fontStyle);
  }
}

TEST(CssParserFirstLetter, ASheetWithoutThemSaysSo) {
  CompiledSheet sheet;
  ASSERT_TRUE(sheet.load("p { initial-letter: 3; }\n", false));
  EXPECT_FALSE(sheet.parser.hasFirstLetterRules());
  EXPECT_FALSE(sheet.parser.resolveFirstLetterStyle("p", "").hasInitialLetter());
  EXPECT_EQ(3, sheet.parser.resolveStyle("p", "").initialLetterLines());
}

// Books guard their initial-letter rules with @supports, which every @supports block was skipped for: such a block is
// read now, and only such a block, so a fallback for anything else stays as it was.
TEST(CssParserSupports, AnInitialLetterBlockIsRead) {
  const std::string css =
      ".dropcap { float: left; font-size: 3em; }\n"
      "@supports (initial-letter: 3) or (-webkit-initial-letter: 3) {\n"
      "  .dropcap { float: none; font-size: 1em; initial-letter: 3; }\n"
      "  p.lead::first-letter { -webkit-initial-letter: 2; }\n"
      "  @media screen { .nested { font-weight: bold; } }\n"
      "  .inner { text-align: right; }\n"
      "}\n"
      "@supports not (initial-letter: 3) { .fallback { font-weight: bold; } }\n"
      "@supports (display: grid) { .grid { font-style: italic; } }\n"
      "@media print { .print { font-style: italic; } }\n"
      ".after { text-align: center; }\n";
  CompiledSheet sheet;
  ASSERT_TRUE(sheet.load(css, false));
  const CssParser& parser = sheet.parser;
  const CssStyle cap = parser.resolveStyle("span", "dropcap");
  EXPECT_EQ(3, cap.initialLetterLines());
  EXPECT_EQ(CssFloat::None, cap.cssFloat);
  EXPECT_TRUE(cap.fontSizeMultiplier.isOne());
  EXPECT_EQ(2, parser.resolveFirstLetterStyle("p", "lead").initialLetterLines());
  EXPECT_EQ(CssTextAlign::Right, parser.resolveStyle("div", "inner").textAlign);
  EXPECT_FALSE(parser.resolveStyle("span", "nested").anyDefined());  // @media inside: skipped as ever
  EXPECT_FALSE(parser.resolveStyle("span", "fallback").anyDefined());
  EXPECT_FALSE(parser.resolveStyle("span", "grid").anyDefined());
  EXPECT_FALSE(parser.resolveStyle("span", "print").anyDefined());
  EXPECT_EQ(CssTextAlign::Center, parser.resolveStyle("p", "after").textAlign);  // the sheet goes on past the blocks
}

// --- The sheet table (v36): each stylesheet's range of rule orders, and the sheets its @import rules name ---

namespace {

struct NamedSheet {
  std::string path;  // in the EPUB, as Epub::parseCssFiles names it
  std::string css;
  bool readLast = false;  // as Epub::parseCssFiles reads a long one: after the others, in the place it stands
};

// Compiles the sheets as Epub::parseCssFiles does: each named (setStylesheetPath) before it is read.
::testing::AssertionResult compileNamedSheets(CssParser& parser, const std::vector<NamedSheet>& sheets) {
  if (!parser.beginCacheCompile()) return ::testing::AssertionFailure() << "beginCacheCompile failed";
  const auto compile = [&parser](const NamedSheet& sheet, const CssParser::SheetPlace* const place) {
    std::string cssPath;
    if (!writeTempCssFile(std::vector<uint8_t>(sheet.css.begin(), sheet.css.end()), cssPath)) return false;
    bool appended = false;
    {
      FsFile file;
      if (Storage.openFileForRead("CSS", cssPath.c_str(), file)) {
        parser.setStylesheetPath(sheet.path, place);
        appended = parser.appendCompiledFromStream(file);
      }
    }
    std::error_code ec;
    std::filesystem::remove(cssPath, ec);
    return appended;
  };
  std::vector<std::pair<const NamedSheet*, CssParser::SheetPlace>> last;
  for (const NamedSheet& sheet : sheets) {
    if (sheet.readLast) {
      last.emplace_back(&sheet, parser.keepPlaceForStylesheet(sheet.path));
    } else if (!compile(sheet, nullptr)) {
      parser.abortCacheCompile();
      return ::testing::AssertionFailure() << "cannot compile " << sheet.path;
    }
  }
  for (const auto& [sheet, place] : last) {
    if (!compile(*sheet, &place)) {
      parser.abortCacheCompile();
      return ::testing::AssertionFailure() << "cannot compile " << sheet->path;
    }
  }
  if (!parser.endCacheCompile()) return ::testing::AssertionFailure() << "endCacheCompile failed";
  return ::testing::AssertionSuccess();
}

uint32_t pathHash(const std::string& path) { return CssParser::sheetPathHash(path); }

::testing::AssertionResult isRange(const CssParser::SheetRange& range, const uint32_t hash, const size_t first,
                                   const size_t end) {
  if (range.pathHash == hash && range.firstOrder == first && range.endOrder == end) {
    return ::testing::AssertionSuccess();
  }
  return ::testing::AssertionFailure() << "{" << range.pathHash << ", " << range.firstOrder << ", " << range.endOrder
                                       << "}, expected {" << hash << ", " << first << ", " << end << "}";
}

// Every rule record of the cache as {selector, order}, read where the format puts them (docs/file-formats.md), sorted.
std::vector<std::pair<std::string, uint16_t>> ruleOrders(const std::string& cacheDir) {
  std::ifstream in(std::filesystem::path(cacheDir) / "css_rules.cache", std::ios::binary);
  const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  std::vector<std::pair<std::string, uint16_t>> rules;
  const auto u16 = [&](const size_t at) {
    uint16_t v = 0;
    if (at + 2 <= bytes.size()) std::memcpy(&v, bytes.data() + at, 2);
    return v;
  };
  if (bytes.size() < CssParser::CSS_CACHE_HEADER_BYTES) return rules;
  const size_t index = CssParser::CSS_CACHE_HEADER_BYTES + u16(12);
  for (uint16_t i = 0; i < u16(1); ++i) {
    uint32_t offset = 0;
    if (index + 8 * i + 8 > bytes.size()) break;
    std::memcpy(&offset, bytes.data() + index + 8 * i + 4, 4);
    const uint16_t length = u16(offset);
    if (offset + 2 + length + 2 > bytes.size()) break;
    rules.emplace_back(bytes.substr(offset + 2, length), u16(offset + 2 + length));
  }
  std::sort(rules.begin(), rules.end());
  return rules;
}

std::vector<std::pair<uint8_t, uint32_t>> importsOf(const CssParser& parser) {
  std::vector<std::pair<uint8_t, uint32_t>> imports;
  for (const CssParser::SheetImport& edge : parser.sheetImports())
    imports.emplace_back(edge.importer, edge.importedHash);
  return imports;
}

}  // namespace

// Each sheet owns the orders of its rules, one range after the other, in the order the sheets are compiled: what a
// chapter that links only some of them will filter its rules by. A sheet without rules has an empty range.
TEST(CssSheetTable, EachSheetOwnsTheRangeOfItsRules) {
  const std::string cacheDir = makeTempDir();
  ASSERT_FALSE(cacheDir.empty());
  {
    CssParser compiler(cacheDir);
    ASSERT_TRUE(compileNamedSheets(
        compiler, {{"OEBPS/Styles/a.css", ".a { font-weight: bold }\np { text-indent: 1em }\n"},
                   {"OEBPS/Styles/empty.css", "/* nothing */\n@media print { p { font-style: italic } }\n"},
                   {"OEBPS/Styles/c.css", "h1, h2 { text-align: center }\ndiv > p { margin-left: 1em }\n"}}));
  }
  CssParser parser(cacheDir);           // a later open
  ASSERT_TRUE(parser.loadFromCache());  // the table comes with the index
  const auto ranges = parser.sheetRanges();
  ASSERT_EQ(ranges.size(), 3u);
  EXPECT_TRUE(isRange(ranges[0], pathHash("OEBPS/Styles/a.css"), 0, 2));
  EXPECT_TRUE(isRange(ranges[1], pathHash("OEBPS/Styles/empty.css"), 2, 2));
  EXPECT_TRUE(isRange(ranges[2], pathHash("OEBPS/Styles/c.css"), 2, 4));  // div > p, 3, is a complex rule
  EXPECT_TRUE(parser.sheetImports().empty());
  const std::vector<std::pair<std::string, uint16_t>> expected = {{".a", 0}, {"h1", 2}, {"h2", 2}, {"p", 1}};
  EXPECT_EQ(ruleOrders(cacheDir), expected);
  removePath(cacheDir);
}

// A selector that ended one sheet and started the next was merged into one record under the second sheet's order,
// the first sheet's declarations in it: scoped to either sheet, a chapter would resolve it wrong. It is a rule in each
// sheet now, and the two resolve as the merged one did, from every store.
TEST(CssSheetTable, ASelectorInTwoSheetsIsARuleInEach) {
  const std::vector<NamedSheet> sheets = {{"OEBPS/Styles/a.css", ".x { text-align: center }\n"},
                                          {"OEBPS/Styles/b.css", ".x { font-style: italic }\n"}};
  const auto expectBoth = [](const CssStyle& style, const char* store) {
    EXPECT_EQ(style.textAlign, CssTextAlign::Center) << store;
    EXPECT_EQ(style.fontStyle, CssFontStyle::Italic) << store;
  };

  CssParser parsed("");
  for (const NamedSheet& sheet : sheets) {
    std::string cssPath;
    ASSERT_TRUE(writeTempCssFile(std::vector<uint8_t>(sheet.css.begin(), sheet.css.end()), cssPath));
    {
      FsFile file;
      ASSERT_TRUE(Storage.openFileForRead("CSS", cssPath.c_str(), file));
      parsed.setStylesheetPath(sheet.path);
      ASSERT_TRUE(parsed.loadFromStream(file));
    }
    std::error_code ec;
    std::filesystem::remove(cssPath, ec);
  }
  EXPECT_EQ(parsed.ruleCount(), 2u);
  expectBoth(parsed.resolveStyle("p", "x"), "parsed");

  const std::string cacheDir = makeTempDir();
  ASSERT_FALSE(cacheDir.empty());
  CssParser parser(cacheDir);
  ASSERT_TRUE(compileNamedSheets(parser, sheets));
  EXPECT_EQ(parser.ruleCount(), 2u) << "a record for each sheet";
  const std::vector<std::pair<std::string, uint16_t>> expected = {{".x", 0}, {".x", 1}};
  EXPECT_EQ(ruleOrders(cacheDir), expected);
  ASSERT_TRUE(parser.loadFromCache());  // the table comes with the index
  ASSERT_EQ(parser.sheetRanges().size(), 2u);
  EXPECT_TRUE(isRange(parser.sheetRanges()[0], pathHash("OEBPS/Styles/a.css"), 0, 1));
  EXPECT_TRUE(isRange(parser.sheetRanges()[1], pathHash("OEBPS/Styles/b.css"), 1, 2));

  parser.clear();
  ASSERT_TRUE(parser.loadFromCache());
  expectBoth(parser.resolveStyle("p", "x"), "heap index");
  {
    BuildArena arena(64 * 1024);
    parser.clear();
    parser.setIndexArena(&arena);
    parser.setLeanResolve(true);
    ASSERT_TRUE(parser.loadFromCache());
    ASSERT_TRUE(parser.isArenaResident());
    expectBoth(parser.resolveStyle("p", "x"), "arena resident");
    parser.clear();
  }
  removePath(cacheDir);
}

// A sheet read after the others keeps the place it has among them: its rules lose to those of a sheet that stands
// behind it, win over those of one before it, and its range, its imports and its pictures are its own.
TEST(CssSheetTable, ASheetReadLastKeepsItsPlace) {
  const std::string cacheDir = makeTempDir();
  ASSERT_FALSE(cacheDir.empty());
  {
    CssParser compiler(cacheDir);
    ASSERT_TRUE(compileNamedSheets(
        compiler,
        {{"a.css", ".x { text-align: left; font-weight: bold }\n.p { background: url(a.png) no-repeat }\n"},
         {"long.css",
          "@import \"base.css\";\n.x { text-align: center; font-style: italic }\ndiv > p { margin-left: 1em }\n"
          ".p { background: url(long.png) no-repeat }\n.q { background: url(long-q.png) no-repeat }\n",
          /*readLast=*/true},
         {"b.css", ".x { text-align: right }\n.q { background: url(b.png) no-repeat }\n"},
         {"base.css", ".y { font-style: italic }\n"}}));
  }
  CssParser parser(cacheDir);
  ASSERT_TRUE(parser.loadFromCache());
  const CssStyle x = parser.resolveStyle("p", "x");
  EXPECT_EQ(x.textAlign, CssTextAlign::Right) << "b.css stands behind long.css";
  EXPECT_EQ(x.fontStyle, CssFontStyle::Italic) << "long.css is read";
  EXPECT_EQ(x.fontWeight, CssFontWeight::Bold) << "a.css";

  const auto ranges = parser.sheetRanges();
  ASSERT_EQ(ranges.size(), 4u);
  constexpr size_t kBehind = 2 + CssParser::KEPT_ORDERS;
  EXPECT_TRUE(isRange(ranges[0], pathHash("a.css"), 0, 2));
  EXPECT_TRUE(isRange(ranges[1], pathHash("long.css"), 2, kBehind));
  EXPECT_TRUE(isRange(ranges[2], pathHash("b.css"), kBehind, kBehind + 2));
  EXPECT_TRUE(isRange(ranges[3], pathHash("base.css"), kBehind + 2, kBehind + 3));
  const std::vector<std::pair<uint8_t, uint32_t>> imports = {{1, pathHash("base.css")}};
  EXPECT_EQ(importsOf(parser), imports) << "long.css imports it, not the sheet read before it";

  const std::string* picture = parser.backgroundImageFor("p", "p");
  ASSERT_NE(picture, nullptr);
  EXPECT_EQ(*picture, "long.png");
  picture = parser.backgroundImageFor("p", "q");
  ASSERT_NE(picture, nullptr);
  EXPECT_EQ(*picture, "b.png");
  // Of two selectors as specific as each other the one that stands later wins, whichever was read first.
  picture = parser.backgroundImageFor("p", "p q");
  ASSERT_NE(picture, nullptr);
  EXPECT_EQ(*picture, "b.png");
  removePath(cacheDir);
}

// A `none` is nothing to keep when no rule before it has a picture. Of a sheet that is read last such a rule can still
// come: the `none` behind it wins all the same, and one before it does not.
TEST(CssSheetTable, ANoneBehindASheetReadLastTakesItsPicture) {
  const std::string cacheDir = makeTempDir();
  ASSERT_FALSE(cacheDir.empty());
  {
    CssParser compiler(cacheDir);
    std::string nones;  // more than there is room for pictures, which they take from none
    for (int i = 0; i < 100; ++i) nones += ".n" + std::to_string(i) + " { background: none }\n";
    ASSERT_TRUE(compileNamedSheets(
        compiler,
        {{"a.css", ".before { background: none }\n"},
         {"long.css", ".before { background: url(before.png) no-repeat }\n.q { background: url(q.png) no-repeat }\n",
          /*readLast=*/true},
         {"b.css", ".q { background: none }\n" + nones + ".late { background: url(late.png) no-repeat }\n"}}));
  }
  const CssParser parser(cacheDir);
  EXPECT_EQ(parser.backgroundImageFor("p", "q"), nullptr) << "b.css stands behind long.css";
  const std::string* picture = parser.backgroundImageFor("p", "before");
  ASSERT_NE(picture, nullptr) << "a.css stands before long.css";
  EXPECT_EQ(*picture, "before.png");
  picture = parser.backgroundImageFor("p", "late");
  ASSERT_NE(picture, nullptr);
  EXPECT_EQ(*picture, "late.png");
  removePath(cacheDir);
}

// The selector that ended the sheet read before it and starts the sheet read last is a rule in each.
TEST(CssSheetTable, ASheetReadLastTakesNoRuleOfAnother) {
  const std::string cacheDir = makeTempDir();
  ASSERT_FALSE(cacheDir.empty());
  CssParser parser(cacheDir);
  ASSERT_TRUE(compileNamedSheets(parser, {{"long.css", ".x { text-align: center }\n", /*readLast=*/true},
                                          {"b.css", ".x { text-align: right; font-style: italic }\n"}}));
  EXPECT_EQ(parser.ruleCount(), 2u) << "a record for each sheet";
  EXPECT_EQ(parser.resolveStyle("p", "x").textAlign, CssTextAlign::Right);
  removePath(cacheDir);
}

// Why a long sheet is read last: what it has more than there is room for costs the other sheets nothing.
TEST(CssSheetTable, ASheetReadLastTakesTheRoomTheOthersLeave) {
  const std::string cacheDir = makeTempDir();
  ASSERT_FALSE(cacheDir.empty());
  std::string many;
  for (int i = 0; i < 2000; ++i) many += ".m" + std::to_string(i) + " { font-weight: bold }\n";
  CssParser parser(cacheDir);
  ASSERT_TRUE(compileNamedSheets(parser, {{"long.css", many, /*readLast=*/true},
                                          {"b.css", ".x { text-align: right }\n.y { font-style: italic }\n"}}));
  EXPECT_EQ(parser.ruleCount(), 1500u);
  EXPECT_TRUE(parser.rulesTruncated());
  EXPECT_EQ(parser.resolveStyle("p", "x").textAlign, CssTextAlign::Right);
  EXPECT_EQ(parser.resolveStyle("p", "y").fontStyle, CssFontStyle::Italic);
  EXPECT_EQ(parser.resolveStyle("p", "m0").fontWeight, CssFontWeight::Bold);
  EXPECT_EQ(parser.resolveStyle("p", "m1497").fontWeight, CssFontWeight::Bold) << "the last there is room for";
  EXPECT_FALSE(parser.resolveStyle("p", "m1498").anyDefined());
  removePath(cacheDir);
}

// The @import rules at the top of a sheet are recorded as the paths they name, resolved against the sheet's folder as
// the manifest's hrefs are against the package's. One after a rule is not (CSS ignores it), nor one that names no file
// in the book; the same path imported twice is one edge. The rules compile as they did.
TEST(CssSheetTable, TheImportsAtTheTopOfASheetAreRecorded) {
  const std::string main =
      "@charset \"utf-8\";\n"
      "@import url(\"base/common.css\");\n"
      "@import 'extra.css' screen;\n"
      "@import url(../Fonts/faces.css);\n"
      "@import \"my%20sheet.css?v=2#top\";\n"
      "@IMPORT \"upper.css\";\n"
      "@import url(\"base/common.css\");\n"
      "@import url(\"data:,\");\n"
      "@import url(https://example.com/remote.css);\n"
      "@importer \"not-an-import.css\";\n"
      ".a { font-weight: bold }\n"
      "@import \"late.css\";\n"
      ".b { font-style: italic }\n";
  const std::string chapter = "@import \"/OEBPS/Styles/root.css\"";  // from the root, and the file ends without ';'
  const std::string cacheDir = makeTempDir();
  ASSERT_FALSE(cacheDir.empty());
  {
    CssParser compiler(cacheDir);
    ASSERT_TRUE(compileNamedSheets(compiler, {{"OEBPS/Styles/main.css", main}, {"OEBPS/Text/chapter.css", chapter}}));
    EXPECT_EQ(compiler.ruleCount(), 2u);
    EXPECT_EQ(compiler.resolveStyle("p", "b").fontStyle, CssFontStyle::Italic) << "the rules go on past a late @import";
  }
  CssParser parser(cacheDir);
  ASSERT_TRUE(parser.loadFromCache());  // the table comes with the index
  ASSERT_EQ(parser.sheetRanges().size(), 2u);
  EXPECT_TRUE(isRange(parser.sheetRanges()[0], pathHash("OEBPS/Styles/main.css"), 0, 2));
  EXPECT_TRUE(isRange(parser.sheetRanges()[1], pathHash("OEBPS/Text/chapter.css"), 2, 2));
  const std::vector<std::pair<uint8_t, uint32_t>> expected = {
      {0, pathHash("OEBPS/Styles/base/common.css")}, {0, pathHash("OEBPS/Styles/extra.css")},
      {0, pathHash("OEBPS/Fonts/faces.css")},        {0, pathHash("OEBPS/Styles/my sheet.css")},
      {0, pathHash("OEBPS/Styles/upper.css")},       {1, pathHash("OEBPS/Styles/root.css")}};
  EXPECT_EQ(importsOf(parser), expected);
  removePath(cacheDir);
}

// A book with more stylesheets than the table holds keeps the first 63 apart; the last range takes in the 64th and
// every one after it, and is a range for every chapter (kFoldedSheets). What those sheets import still counts.
TEST(CssSheetTable, SheetsPastTheCapFoldIntoOneRangeForEveryChapter) {
  constexpr size_t kSheets = CssParser::MAX_SHEETS + 2;
  std::vector<NamedSheet> sheets;
  for (size_t i = 0; i < kSheets; ++i) {
    std::string css = ".s" + std::to_string(i) + " { font-weight: bold }\n";
    if (i == CssParser::MAX_SHEETS - 1) css = "@import \"base.css\";\n" + css;
    if (i == kSheets - 1) css = "@import \"late-base.css\";\n" + css;
    sheets.push_back({"OEBPS/Styles/s" + std::to_string(i) + ".css", css});
  }
  const std::string cacheDir = makeTempDir();
  ASSERT_FALSE(cacheDir.empty());
  {
    CssParser compiler(cacheDir);
    ASSERT_TRUE(compileNamedSheets(compiler, sheets));
  }
  CssParser parser(cacheDir);
  ASSERT_TRUE(parser.loadFromCache());  // the table comes with the index
  const auto ranges = parser.sheetRanges();
  ASSERT_EQ(ranges.size(), CssParser::MAX_SHEETS);
  for (size_t i = 0; i + 1 < CssParser::MAX_SHEETS; ++i) {
    EXPECT_TRUE(isRange(ranges[i], pathHash(sheets[i].path), i, i + 1)) << sheets[i].path;
  }
  EXPECT_TRUE(isRange(ranges.back(), CssParser::kFoldedSheets, CssParser::MAX_SHEETS - 1, kSheets));
  const std::vector<std::pair<uint8_t, uint32_t>> expected = {
      {static_cast<uint8_t>(CssParser::MAX_SHEETS - 1), pathHash("OEBPS/Styles/base.css")},
      {static_cast<uint8_t>(CssParser::MAX_SHEETS - 1), pathHash("OEBPS/Styles/late-base.css")}};
  EXPECT_EQ(importsOf(parser), expected);
  removePath(cacheDir);
}

// Past MAX_SHEET_IMPORTS imports the compile keeps no table, and a compile that names no sheet has none to keep:
// either way the table is empty, and every sheet applies to every chapter as before. The rules compile as ever. A
// table that does not add up is damage: the cache is deleted.
TEST(CssSheetTable, AnEmptyTableWhenThereIsNoneToKeep) {
  std::string css;
  for (size_t i = 0; i <= CssParser::MAX_SHEET_IMPORTS; ++i) css += "@import \"i" + std::to_string(i) + ".css\";\n";
  css += ".a { font-weight: bold }\n";
  const std::string cacheDir = makeTempDir();
  ASSERT_FALSE(cacheDir.empty());
  {
    CssParser compiler(cacheDir);
    ASSERT_TRUE(compileNamedSheets(compiler, {{"OEBPS/Styles/many.css", css}}));
    EXPECT_EQ(compiler.ruleCount(), 1u);
  }
  CssParser parser(cacheDir);
  ASSERT_TRUE(parser.loadFromCache());  // the table comes with the index
  EXPECT_TRUE(parser.sheetRanges().empty());
  EXPECT_TRUE(parser.sheetImports().empty());

  // The table's byte count, the file's last two bytes, made to claim one range more than the table holds: the file is
  // damaged (a v36 cache always ends in a table), so it goes, and the next open compiles the stylesheets again rather
  // than resolve every chapter against every sheet.
  const std::filesystem::path cacheFile = std::filesystem::path(cacheDir) / "css_rules.cache";
  {
    std::fstream file(cacheFile, std::ios::binary | std::ios::in | std::ios::out);
    file.seekp(-2, std::ios::end);
    const uint16_t claimed = 2 + 8;
    file.write(reinterpret_cast<const char*>(&claimed), 2);
  }
  CssParser damaged(cacheDir);
  EXPECT_FALSE(damaged.loadFromCache());
  EXPECT_TRUE(damaged.sheetRanges().empty());
  EXPECT_FALSE(std::filesystem::exists(cacheFile)) << "a cache that ends in no valid table is compiled again";
  removePath(cacheDir);

  CompiledSheet unnamed;
  ASSERT_TRUE(unnamed.load(".a { font-weight: bold }\n", false));
  EXPECT_TRUE(unnamed.parser.sheetRanges().empty());
}

// CSS Cascade 5: the @import rules come first, after @charset and the @layer statements; any other at-rule ends them,
// @namespace included, as a rule or a block does.
TEST(CssSheetTable, AnImportAfterANamespaceIsNotRecorded) {
  const std::string css =
      "@layer base, special;\n"
      "@import \"after-layer.css\";\n"
      "@namespace epub \"http://www.idpf.org/2007/ops\";\n"
      "@import \"after-namespace.css\";\n"
      ".a { font-weight: bold }\n";
  const std::string cacheDir = makeTempDir();
  ASSERT_FALSE(cacheDir.empty());
  {
    CssParser compiler(cacheDir);
    ASSERT_TRUE(compileNamedSheets(compiler, {{"OEBPS/Styles/main.css", css}}));
  }
  CssParser parser(cacheDir);
  ASSERT_TRUE(parser.loadFromCache());
  const std::vector<std::pair<uint8_t, uint32_t>> expected = {{0, pathHash("OEBPS/Styles/after-layer.css")}};
  EXPECT_EQ(importsOf(parser), expected);
  removePath(cacheDir);
}

// --- A chapter's scope: the sheets its head links, and what those import ---
// (How the head is read, HeadingCarry::Scanner's link hook, is tested with the pipeline: CssSheetRangesTest.)

namespace {

// a.css imports base.css; c.css is another part's sheet, whose rules conflict with a.css's or add to them; d.css
// imports a sheet the book does not have.
const std::vector<NamedSheet> kScopeSheets = {
    {"OEBPS/Styles/a.css", "@import \"base.css\";\n.a { font-weight: bold }\np { text-indent: 1em }\n"},
    {"OEBPS/Styles/base.css", ".b { font-style: italic }\n"},
    {"OEBPS/Styles/c.css", "p { text-align: center }\n.a { font-weight: normal }\np.a.b { margin-left: 2em }\n"},
    {"OEBPS/Styles/d.css", "@import \"nowhere.css\";\n.d { text-decoration: underline }\n"}};

struct Link {
  std::string href;
  std::string rel = "stylesheet";
  bool whole = true;
};

// Scopes `parser` to the links of a chapter in OEBPS/Text/, as its head's scan reports them; what scopeToSheets
// returns.
int scopeTo(CssParser& parser, const std::vector<Link>& head) {
  CssParser::SheetLinks links{&parser, "OEBPS/Text/"};
  for (const Link& link : head) CssParser::addLink(&links, link.rel, link.href, link.whole);
  return parser.scopeToSheets(links);
}

struct ScopedBook {
  std::string cacheDir = makeTempDir();
  BuildArena arena{64 * 1024};
  CssParser parser{cacheDir};
  ::testing::AssertionResult load(const std::vector<NamedSheet>& sheets, const bool resident,
                                  const CssParser::LateRules late = CssParser::LateRules::All) {
    if (const auto compiled = compileNamedSheets(parser, sheets); !compiled) return compiled;
    parser.clear();
    if (resident) {
      parser.setIndexArena(&arena);
      parser.setLeanResolve(true);
    }
    if (!parser.loadFromCache(late)) return ::testing::AssertionFailure() << "loadFromCache failed";
    if (parser.sheetRanges().size() != std::min(sheets.size(), CssParser::MAX_SHEETS)) {
      return ::testing::AssertionFailure() << parser.sheetRanges().size() << " ranges loaded with the index";
    }
    return ::testing::AssertionSuccess();
  }
  ~ScopedBook() {
    parser.clear();
    removePath(cacheDir);
  }
};

}  // namespace

// A chapter that links a.css resolves against a.css and the base.css it imports, and not against c.css or d.css: its
// paragraph keeps a.css's bold (c.css's later `normal` is the other part's), is not centred, and c.css's compound rule
// does not reach it. One that links c.css alone has none of a.css's. Through the heap index and the arena alike; the
// table is on the heap either way.
TEST(CssSheetScope, AChapterResolvesAgainstTheSheetsItLinksAndTheirImports) {
  for (const bool resident : {false, true}) {
    SCOPED_TRACE(resident ? "arena-resident" : "heap");
    ScopedBook book;
    ASSERT_TRUE(book.load(kScopeSheets, resident));
    CssParser& parser = book.parser;
    const size_t arenaBefore = book.arena.used();
    const auto base = reinterpret_cast<uintptr_t>(book.arena.tail(book.arena.capacity()));
    const auto table = reinterpret_cast<uintptr_t>(parser.sheetRanges().data());
    EXPECT_TRUE(table < base || table >= base + book.arena.capacity()) << "the table is on the heap";
    const CssStyle everySheet = parser.resolveStyle("p", "a b");
    EXPECT_EQ(everySheet.textAlign, CssTextAlign::Center);
    EXPECT_EQ(everySheet.fontWeight, CssFontWeight::Normal);
    EXPECT_TRUE(everySheet.hasMarginLeft());

    EXPECT_EQ(scopeTo(parser, {{"../Styles/a.css"}}), 2);
    const CssStyle scoped = parser.resolveStyle("p", "a b");
    EXPECT_FALSE(scoped.hasTextAlign());
    EXPECT_EQ(scoped.fontWeight, CssFontWeight::Bold);
    EXPECT_EQ(scoped.fontStyle, CssFontStyle::Italic) << "base.css, through a.css's @import";
    EXPECT_TRUE(scoped.hasTextIndent());
    EXPECT_FALSE(scoped.hasMarginLeft()) << "c.css's compound rule";

    EXPECT_EQ(scopeTo(parser, {{"../Styles/c.css"}}), 1);
    const CssStyle other = parser.resolveStyle("p", "a b");
    EXPECT_EQ(other.textAlign, CssTextAlign::Center);
    EXPECT_EQ(other.fontWeight, CssFontWeight::Normal);
    EXPECT_FALSE(other.hasFontStyle());
    EXPECT_FALSE(other.hasTextIndent());
    EXPECT_TRUE(other.hasMarginLeft());

    parser.clearSheetScope();
    EXPECT_TRUE(stylesEqual(everySheet, parser.resolveStyle("p", "a b")));
    EXPECT_EQ(book.arena.used(), arenaBefore) << "scoping takes nothing from the arena";
  }
}

// The rules of a sheet that was read last are loaded for the chapters that link it, beside the others and in their
// place among them. In the heap index, resident in a region, and with a region that has room for their index alone.
TEST(CssSheetScope, TheRulesOfASheetReadLastAreLoadedForTheChaptersThatLinkIt) {
  constexpr int kLate = 200;
  std::string late = ".late { font-style: italic }\n.both { text-align: right }\n";
  for (int i = 0; i < kLate; ++i) late += ".l" + std::to_string(i) + " { margin-left: " + std::to_string(i) + "px }\n";
  const std::vector<NamedSheet> sheets = {
      {"OEBPS/Styles/a.css", ".own { font-weight: bold }\n.both { text-align: center }\n"},
      {"OEBPS/Styles/long.css", late, /*readLast=*/true},
      {"OEBPS/Styles/c.css", ".own { text-align: right }\n"}};
  enum class Store { Heap, Resident, IndexOnly };
  for (const Store store : {Store::Heap, Store::Resident, Store::IndexOnly}) {
    SCOPED_TRACE(static_cast<int>(store));
    ScopedBook book;
    ASSERT_TRUE(book.load(sheets, store != Store::Heap, CssParser::LateRules::WhenNeeded));
    CssParser& parser = book.parser;
    EXPECT_EQ(parser.ruleCount(), 3u);
    EXPECT_TRUE(parser.lateRulesNeeded()) << "every sheet applies";
    EXPECT_EQ(scopeTo(parser, {{"../Styles/a.css"}}), 1);
    EXPECT_FALSE(parser.lateRulesNeeded());
    EXPECT_EQ(parser.resolveStyle("p", "both").textAlign, CssTextAlign::Center);
    EXPECT_FALSE(parser.resolveStyle("p", "late").hasFontStyle());

    EXPECT_EQ(scopeTo(parser, {{"../Styles/a.css"}, {"../Styles/long.css"}}), 2);
    ASSERT_TRUE(parser.lateRulesNeeded());
    if (store == Store::IndexOnly) {
      const size_t room = (kLate + 2) * CssParser::CSS_INDEX_BYTES_PER_RULE + 64;
      ASSERT_NE(book.arena.alloc(book.arena.capacity() - book.arena.used() - room, 1), nullptr);
    }
    const size_t before = book.arena.used();
    ASSERT_TRUE(parser.loadLateRules());
    EXPECT_FALSE(parser.lateRulesMissing());
    EXPECT_EQ(parser.ruleCount(), kLate + 5u);
    EXPECT_EQ(parser.ownRuleCount(), 3u);
    EXPECT_EQ(parser.isArenaResident(), store == Store::Resident);
    if (store == Store::Heap) EXPECT_EQ(book.arena.used(), before);
    EXPECT_EQ(parser.resolveStyle("p", "own").fontWeight, CssFontWeight::Bold);
    EXPECT_FALSE(parser.resolveStyle("p", "own").hasTextAlign()) << "c.css is not linked";
    EXPECT_EQ(parser.resolveStyle("p", "both").textAlign, CssTextAlign::Right) << "long.css stands behind a.css";
    EXPECT_EQ(parser.resolveStyle("p", "late").fontStyle, CssFontStyle::Italic) << "a miss is not remembered";
    for (int i = 0; i < kLate; ++i) {
      EXPECT_TRUE(parser.resolveStyle("p", "l" + std::to_string(i)).hasMarginLeft()) << i;
    }
    EXPECT_FALSE(parser.resolveStyle("p", "none").hasMarginLeft());

    if (store != Store::Heap) continue;
    // The scope ends with the build, and what is kept of the index with it.
    ASSERT_TRUE(parser.loadFromCache(CssParser::LateRules::WhenNeeded));
    EXPECT_EQ(parser.ruleCount(), kLate + 5u) << "the index that is kept is not read again";
    parser.clearCaches(/*evictEverything=*/true);
    ASSERT_TRUE(parser.loadFromCache(CssParser::LateRules::WhenNeeded));
    EXPECT_EQ(parser.ruleCount(), 3u);
    // The next chapter that links none of them finds the others still loaded, without a read of the card.
    EXPECT_EQ(scopeTo(parser, {{"../Styles/a.css"}}), 1);
    parser.clearSheetScope();
    const std::string rules = book.cacheDir + "/css_rules.cache";
    const std::string aside = rules + ".aside";
    ASSERT_EQ(std::rename(rules.c_str(), aside.c_str()), 0);
    EXPECT_TRUE(parser.loadFromCache(CssParser::LateRules::WhenNeeded));
    EXPECT_EQ(parser.ruleCount(), 3u);
    ASSERT_EQ(std::rename(aside.c_str(), rules.c_str()), 0);
    // What reads the whole book asks for all of them.
    ASSERT_TRUE(parser.loadFromCache());
    EXPECT_EQ(parser.ruleCount(), kLate + 5u);
    EXPECT_EQ(parser.resolveStyle("p", "late").fontStyle, CssFontStyle::Italic);
  }
}

// Without the memory for them the chapter keeps the styles of its other sheets, and the build is told.
TEST(CssSheetScope, TheRulesOfASheetReadLastGiveWayToTheOthers) {
  std::string late;
  for (int i = 0; i < 500; ++i) late += ".l" + std::to_string(i) + " { margin-left: " + std::to_string(i) + "px }\n";
  const std::vector<NamedSheet> sheets = {{"OEBPS/Styles/a.css", ".own { font-weight: bold }\n"},
                                          {"OEBPS/Styles/long.css", late, /*readLast=*/true}};
  for (const bool resident : {false, true}) {
    for (const auto wanted : {CssParser::LateRules::WhenNeeded, CssParser::LateRules::All}) {
      SCOPED_TRACE(std::string(resident ? "region" : "heap") + (wanted == CssParser::LateRules::All ? ", all" : ""));
      ScopedBook book;
      const HostLargestFreeBlock largest(resident ? g_hostLargestFreeBlock : 2048);
      ASSERT_NE(book.arena.alloc(book.arena.capacity() - 2048, 1), nullptr);
      ASSERT_TRUE(book.load(sheets, resident, wanted));
      CssParser& parser = book.parser;
      ASSERT_TRUE(parser.lateRulesNeeded());
      EXPECT_EQ(parser.missedRules(), wanted == CssParser::LateRules::All);
      const size_t before = book.arena.used();
      EXPECT_FALSE(parser.loadLateRules());
      EXPECT_FALSE(parser.rulesRefused()) << "what the open asks of the whole load";
      EXPECT_EQ(book.arena.used(), before);
      EXPECT_EQ(parser.ruleCount(), 1u);
      EXPECT_EQ(parser.isArenaResident(), resident);
      EXPECT_EQ(parser.resolveStyle("p", "own l3").fontWeight, CssFontWeight::Bold);
      EXPECT_FALSE(parser.resolveStyle("p", "own l3").hasMarginLeft());
      // Who asked for them is told, also where the others are resident in the region.
      EXPECT_TRUE(parser.lateRulesMissing());
      EXPECT_TRUE(parser.missedRules());
      EXPECT_EQ(scopeTo(parser, {{"../Styles/a.css"}}), 1);
      EXPECT_FALSE(parser.lateRulesMissing()) << "not of this chapter";
    }
  }
}

// An index that goes in the middle of a build is read again at the next lookup. Without the memory for the rules of a
// sheet that was read last the chapter that links it misses them, also when a later read of the index has them again.
TEST(CssSheetScope, TheRulesOfASheetReadLastAreMissedInTheMiddleOfABuild) {
  std::string late;
  for (int i = 0; i < 500; ++i) late += ".l" + std::to_string(i) + " { margin-left: " + std::to_string(i) + "px }\n";
  const std::vector<NamedSheet> sheets = {{"OEBPS/Styles/a.css", ".own { font-weight: bold }\n"},
                                          {"OEBPS/Styles/long.css", late, /*readLast=*/true}};
  for (const bool linked : {true, false}) {
    SCOPED_TRACE(linked ? "linked" : "not linked");
    ScopedBook book;
    ASSERT_TRUE(book.load(sheets, false, CssParser::LateRules::WhenNeeded));
    CssParser& parser = book.parser;
    parser.setLeanResolve(true);  // as a build resolves: no hot rules in front of the index
    ASSERT_EQ(scopeTo(parser, {{linked ? "../Styles/long.css" : "../Styles/a.css"}}), 1);
    ASSERT_EQ(parser.lateRulesNeeded(), linked);
    if (linked) ASSERT_TRUE(parser.loadLateRules());
    parser.resetResolveStats();
    EXPECT_EQ(parser.resolveStyle("p", "l3").hasMarginLeft(), linked);
    EXPECT_FALSE(parser.missedRules());
    parser.clearCaches(/*evictEverything=*/true);
    {
      const HostLargestFreeBlock largest(2048);
      EXPECT_FALSE(parser.resolveStyle("p", "l3").hasMarginLeft());
      EXPECT_EQ(parser.lateRulesMissing(), linked);
      EXPECT_EQ(parser.missedRules(), linked);
    }
    parser.clearCaches(/*evictEverything=*/true);
    EXPECT_EQ(parser.resolveStyle("p", "l3").hasMarginLeft(), linked);
    EXPECT_FALSE(parser.lateRulesMissing());
    EXPECT_EQ(parser.missedRules(), linked) << "the lookups before this one";
  }
}

// The chapter before linked the long sheet too, and its index was kept with all rules: nothing is left to load for this
// one. Its build loses the index as well, and reads all of them again.
TEST(CssSheetScope, TheRulesOfASheetReadLastThatWereKeptAreTheChaptersToo) {
  std::string late;
  for (int i = 0; i < 500; ++i) late += ".l" + std::to_string(i) + " { margin-left: " + std::to_string(i) + "px }\n";
  const std::vector<NamedSheet> sheets = {{"OEBPS/Styles/a.css", ".own { font-weight: bold }\n"},
                                          {"OEBPS/Styles/long.css", late, /*readLast=*/true}};
  ScopedBook book;
  ASSERT_TRUE(book.load(sheets, false, CssParser::LateRules::WhenNeeded));
  CssParser& parser = book.parser;
  parser.setLeanResolve(true);
  for (const bool second : {false, true}) {
    SCOPED_TRACE(second ? "the second chapter" : "the first chapter");
    ASSERT_TRUE(parser.loadFromCache(CssParser::LateRules::WhenNeeded));
    EXPECT_EQ(parser.ruleCount(), second ? 501u : 1u);
    parser.resetResolveStats();
    ASSERT_EQ(scopeTo(parser, {{"../Styles/long.css"}}), 1);
    ASSERT_TRUE(parser.lateRulesNeeded());
    ASSERT_TRUE(parser.loadLateRules());
    EXPECT_EQ(parser.ruleCount(), 501u);
    EXPECT_TRUE(parser.resolveStyle("p", "l3").hasMarginLeft());
    if (second) {
      parser.clearCaches(/*evictEverything=*/true);
      EXPECT_TRUE(parser.resolveStyle("p", "l3").hasMarginLeft());
      parser.clearCaches(/*evictEverything=*/true);
      const HostLargestFreeBlock largest(2048);
      EXPECT_FALSE(parser.resolveStyle("p", "l3").hasMarginLeft());
      EXPECT_TRUE(parser.missedRules());
    }
    parser.clearCaches();  // the end of the build
    parser.clearSheetScope();
  }
}

// A link names a sheet as the book's own paths do: a rel that holds `stylesheet` in any case (an alternate one too:
// every sheet applied before, and it is the book's), an href with an escape or a "./", one from the root. A link that
// is no stylesheet, has no href, or names a data: or a remote sheet is passed over.
TEST(CssSheetScope, ALinkNamesASheetAsTheBooksPathsDo) {
  ScopedBook book;
  ASSERT_TRUE(book.load(kScopeSheets, false));
  const struct {
    const char* what;
    std::vector<Link> head;
    int inScope;
  } cases[] = {
      {"upper case", {{"../Styles/c.css", "StyleSheet"}}, 1},
      {"an alternate stylesheet", {{"../Styles/c.css", "alternate stylesheet"}}, 1},
      {"an escape and ./", {{"./../Styles/%61.css"}}, 2},
      {"from the root", {{"/OEBPS/Styles/c.css"}}, 1},
      {"not a stylesheet", {{"../Styles/a.css"}, {"../Styles/c.css", "icon"}}, 2},
      {"no href", {{"../Styles/a.css"}, {""}}, 2},
      {"data: and remote sheets", {{"../Styles/a.css"}, {"data:text/css,p{}"}, {"https://example.com/c.css"}}, 2},
  };
  for (const auto& test : cases) {
    EXPECT_EQ(scopeTo(book.parser, test.head), test.inScope) << test.what;
  }
}

// What cannot be scoped resolves against every sheet, as before: a chapter that links no sheet, one that links or
// imports a sheet the table does not know (a path the book spells another way, a sheet the compile skipped), a link
// the scan could not read whole.
TEST(CssSheetScope, WhatCannotBeScopedResolvesAgainstEverySheet) {
  ScopedBook book;
  ASSERT_TRUE(book.load(kScopeSheets, false));
  CssParser& parser = book.parser;
  const CssStyle everySheet = parser.resolveStyle("p", "a b d");
  const struct {
    const char* what;
    std::vector<Link> head;
  } cases[] = {
      {"no link", {}},
      {"an unknown sheet", {{"../Styles/a.css"}, {"../Styles/missing.css"}}},
      {"an unknown sheet in another case", {{"../styles/A.css"}}},
      {"an unknown import", {{"../Styles/d.css"}}},
      {"a link not read whole", {{"../Styles/a.css"}, {"../Styles/c.css", "stylesheet", false}}},
  };
  for (const auto& test : cases) {
    EXPECT_EQ(scopeTo(parser, test.head), 0) << test.what;
    EXPECT_TRUE(stylesEqual(everySheet, parser.resolveStyle("p", "a b d"))) << test.what;
  }
}

// A scope is the build's: loadFromCache, which starts every build, and clear() leave every sheet applying again.
TEST(CssSheetScope, AScopeEndsWithItsBuild) {
  ScopedBook book;
  ASSERT_TRUE(book.load(kScopeSheets, false));
  CssParser& parser = book.parser;
  const CssStyle everySheet = parser.resolveStyle("p", "a b");
  ASSERT_EQ(scopeTo(parser, {{"../Styles/a.css"}}), 2);
  ASSERT_TRUE(parser.loadFromCache());
  EXPECT_TRUE(stylesEqual(everySheet, parser.resolveStyle("p", "a b"))) << "loadFromCache";
  ASSERT_EQ(scopeTo(parser, {{"../Styles/a.css"}}), 2);
  parser.clear();
  ASSERT_TRUE(parser.loadFromCache());
  EXPECT_TRUE(stylesEqual(everySheet, parser.resolveStyle("p", "a b"))) << "clear";
}

// A chapter that links every sheet resolves as an unscoped one does, so it is not scoped. Past MAX_SHEETS the fold,
// every sheet from the 64th on, is in every scope: its sheets cannot be told apart, so a link to one of them is a link
// the table does not know.
TEST(CssSheetScope, EverySheetAndTheFold) {
  {
    ScopedBook book;
    ASSERT_TRUE(book.load(
        {{"OEBPS/Styles/x.css", ".x { font-weight: bold }\n"}, {"OEBPS/Styles/y.css", ".x { font-style: italic }\n"}},
        false));
    EXPECT_EQ(scopeTo(book.parser, {{"../Styles/x.css"}, {"../Styles/y.css"}}), 0);
    EXPECT_EQ(scopeTo(book.parser, {{"../Styles/y.css"}}), 1);
    EXPECT_FALSE(book.parser.resolveStyle("p", "x").hasFontWeight());
  }
  constexpr size_t kSheets = CssParser::MAX_SHEETS + 2;
  std::vector<NamedSheet> sheets;
  for (size_t i = 0; i < kSheets; ++i) {
    sheets.push_back(
        {"OEBPS/Styles/s" + std::to_string(i) + ".css", ".s" + std::to_string(i) + " { font-weight: bold }\n"});
  }
  ScopedBook book;
  ASSERT_TRUE(book.load(sheets, true));
  CssParser& parser = book.parser;
  EXPECT_EQ(scopeTo(parser, {{"../Styles/s0.css"}}), 2);
  EXPECT_EQ(parser.resolveStyle("p", "s0").fontWeight, CssFontWeight::Bold);
  EXPECT_FALSE(parser.resolveStyle("p", "s1").hasFontWeight());
  EXPECT_EQ(parser.resolveStyle("p", "s63").fontWeight, CssFontWeight::Bold) << "the fold";
  EXPECT_EQ(parser.resolveStyle("p", "s65").fontWeight, CssFontWeight::Bold) << "the fold";
  EXPECT_EQ(scopeTo(parser, {{"../Styles/s64.css"}}), 0);
}

// A value the cache's codecs drop is lost for every stylesheet, while the in-RAM parse and a style attribute keep it:
// font-size (v13), list markers and page breaks (v14) and `float: none` (v42) went that way. So each value a
// declaration can set, the initial ones included, comes back from the compiled cache and from the arena's records as it
// was parsed.
TEST(CssParserCache, EveryDeclaredValueSurvivesTheCodecs) {
  const std::vector<std::pair<std::string, std::vector<std::string>>> values = {
      {"text-align", {"justify", "left", "center", "right", "start", "end", "inherit"}},
      {"font-style", {"normal", "italic", "inherit"}},
      {"font-weight", {"normal", "bold", "inherit"}},
      {"text-decoration", {"none", "underline", "line-through", "underline line-through"}},
      {"text-indent", {"0", "2em"}},
      {"margin", {"0", "7px 5% 1em 2rem"}},
      {"padding", {"0", "7px 5% 1em 2rem"}},
      {"height", {"auto", "0", "50vh"}},
      {"width", {"auto", "0", "50%"}},
      {"display", {"block", "none", "inline"}},
      {"vertical-align",
       {"baseline", "super", "sub", "middle", "text-top", "text-bottom", "top", "bottom", "0.5em", "-20%"}},
      {"list-style-type", {"disc", "none", "decimal", "lower-alpha", "upper-alpha", "lower-roman", "upper-roman"}},
      {"page-break-before", {"always", "auto"}},
      {"page-break-after", {"always", "auto"}},
      {"line-height", {"normal", "1.5"}},
      {"font-size", {"1em", "120%", "1.25rem"}},
      {"float", {"none", "left", "right"}},
      {"font-variant", {"normal", "small-caps"}},
      {"color", {"transparent"}},
      {"opacity", {"0"}},
      {"visibility", {"hidden"}},
      {"font-family", {"serif", "sans-serif", "'EB Garamond', serif"}},
      {"text-emphasis-style", {"none", "dot", "circle", "double-circle", "triangle", "open sesame"}},
      {"writing-mode", {"horizontal-tb", "vertical-rl", "vertical-lr"}},
      {"text-combine-upright", {"none", "all", "digits 2", "digits 3", "digits 4"}},
      {"direction", {"ltr", "rtl"}},
      {"unicode-bidi", {"normal", "embed", "isolate", "bidi-override", "isolate-override", "plaintext"}},
      {"white-space", {"normal", "nowrap", "pre", "pre-wrap", "pre-line", "break-spaces"}},
      {"text-transform", {"none", "uppercase", "lowercase", "capitalize"}},
      {"initial-letter", {"normal", "3", "3 2"}},
      {"border-style", {"none", "solid double dotted dashed"}},
      {"border-width", {"0", "0 1px 2px 3px"}},
      {"background-color", {"transparent", "#ccc"}},
  };
  std::vector<std::string> declarations;
  std::string css;
  for (const auto& [property, propertyValues] : values) {
    for (const std::string& value : propertyValues) {
      css += ".c" + std::to_string(declarations.size()) + " { " + property + ": " + value + "; }\n";
      declarations.push_back(property + ": " + value);
    }
  }
  for (const bool resident : {false, true}) {
    CompiledSheet sheet;
    ASSERT_TRUE(sheet.load(css, resident));
    ASSERT_EQ(resident, sheet.parser.isArenaResident());
    for (size_t i = 0; i < declarations.size(); ++i) {
      const CssStyle parsed = CssParser::parseInlineStyle(declarations[i]);
      EXPECT_TRUE(parsed.anyDefined()) << declarations[i];
      EXPECT_TRUE(stylesEqual(parsed, sheet.parser.resolveStyle("p", "c" + std::to_string(i))))
          << declarations[i] << (resident ? " (arena records)" : " (compiled cache)");
    }
  }
}
