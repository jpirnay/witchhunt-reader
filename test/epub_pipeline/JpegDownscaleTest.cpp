// JPEG downscaling keeps thin strokes.
//
// After TJpgDec's 1/2^n DCT step the converter still has a residual scale of 0.5-1.0 to cover.
// It used to take one source pixel per output pixel, so every source column the sample grid
// skipped simply vanished: the 1-px lines in diagrams (the "Strange Pictures" riddles) broke
// up. Output pixels now average the source pixels their footprint covers, including the parts
// that arrived in an earlier decode block.
//
// Fixtures: 600x32 white with a 1-px black line every 7 px, and the same transposed, decoded to
// 420 (0.7 at 1/1 DCT). A line split evenly across two output pixels still darkens each by ~35%,
// which the undithered 4-level quantizer maps below white. Point sampling misses ~30% of the
// lines. The pitch of 7 puts lines in every column of the 8-px MCU, so the lines that end an MCU
// -- the ones only the block-edge carry keeps -- are covered in both directions.
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "Epub/converters/JpegToFramebufferConverter.h"
#include "GfxRenderer.h"
#include "HalStorage.h"
#include "ProgressiveJpeg.h"
#include "esp_heap_caps.h"  // HostFreeHeap
#include "test/shims/HostTempDir.h"

namespace fs = std::filesystem;

namespace {

constexpr int kSrcLength = 600;  // along the axis the lines are spaced on
constexpr int kSrcBreadth = 32;
constexpr int kLinePitch = 7;
constexpr int kFirstLine = 3;
constexpr int kDstLength = 420;
constexpr int kDstBreadth = 22;  // 32 * 0.7, rounded down

struct Levels {
  int width = 0;
  int height = 0;
  std::vector<uint8_t> px;  // 2-bit levels, 0 black .. 3 white
  uint8_t at(const int x, const int y) const { return px[static_cast<size_t>(y) * width + x]; }
};

struct JpegDownscaleFixture : testing::Test {
  fs::path work;
  GfxRenderer renderer;

  void SetUp() override {
    work =
        hostTempDir() / (std::string("jpg_downscale_") + testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
  }
  void TearDown() override { fs::remove_all(work); }

  // Decodes a fixture into a .pxc and unpacks it.
  Levels decode(const char* name, const int width, const int height, const bool monochrome = false) {
    return decodePath(std::string(JPEG_FIXTURE_DIR "/") + name, width, height, monochrome);
  }
  // `monochrome`: the reader's B/W rendition (RenderConfig::monochromeOutput, dithered), not plain quantization.
  Levels decodePath(const std::string& jpg, const int width, const int height, const bool monochrome = false) {
    RenderConfig config;
    config.x = 0;
    config.y = 0;
    config.maxWidth = width;
    config.maxHeight = height;
    config.useExactDimensions = true;
    config.useDithering = monochrome;  // else plain 4-level quantization: a darkened pixel is visible as < 3
    config.monochromeOutput = monochrome;
    config.cachePath = (work / "lines.pxc").string();
    fs::remove(config.cachePath);  // what is read below is this decode's, or nothing
    JpegToFramebufferConverter converter;
    EXPECT_TRUE(converter.decodeToFramebuffer(jpg, renderer, config));

    std::ifstream in(config.cachePath, std::ios::binary);
    const std::vector<uint8_t> file{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    const int bytesPerRow = (width + 3) / 4;
    constexpr size_t kHeader = 6;  // magic, width, height
    Levels out;
    if (file.size() != kHeader + static_cast<size_t>(bytesPerRow) * height) {
      ADD_FAILURE() << "unexpected .pxc size " << file.size();
      return out;
    }
    out.width = width;
    out.height = height;
    out.px.resize(static_cast<size_t>(width) * height);
    for (int y = 0; y < height; ++y) {
      const uint8_t* row = file.data() + kHeader + static_cast<size_t>(bytesPerRow) * y;
      for (int x = 0; x < width; ++x)
        out.px[static_cast<size_t>(y) * width + x] = (row[x / 4] >> (6 - 2 * (x % 4))) & 3;
    }
    return out;
  }

  // Lines (source positions kFirstLine + k * kLinePitch) with no darkened output pixel on the
  // sampled line across them. `at(i)` reads output position i along the spaced axis.
  template <typename At>
  static std::vector<int> lostLines(const At& at) {
    std::vector<int> lost;
    for (int src = kFirstLine; src < kSrcLength; src += kLinePitch) {
      const int first = src * kDstLength / kSrcLength;
      const int last = std::min(kDstLength - 1, (src + 1) * kDstLength / kSrcLength);
      bool seen = false;
      for (int i = first; i <= last; ++i) seen |= at(i) < 3;
      if (!seen) lost.push_back(src);
    }
    return lost;
  }
};

// Levels other than black (0) and white (3) in a B/W rendition, and its share of black.
struct BwCount {
  int grey = 0;
  double black = 0;
};
BwCount countBw(const Levels& l) {
  BwCount c;
  int black = 0;
  for (const uint8_t v : l.px) {
    if (v == 0) ++black;
    if (v != 0 && v != 3) ++c.grey;
  }
  c.black = l.px.empty() ? 0 : static_cast<double>(black) / l.px.size();
  return c;
}

std::string join(const std::vector<int>& v) {
  std::string s;
  for (const int x : v) s += std::to_string(x) + " ";
  return s;
}

// The reader's B/W decode of a 4:2:0 picture at 1:1 (decoder review, 2026-11-30): its MCU row is an 18-row dither
// band, 8,640 bytes at 480 px, over the flat 8 KB the converter allowed. It was refused, and the picture fell back to
// the 4-level Bayer, whose levels 1 and 2 the B/W plane draws black: three quarters of a ramp went black. The band
// is now taken when the heap has room; without room the fallback is a 1-bit ordered dither. Either way the cache
// holds black and white only, about as much black as the ramp is dark.
TEST_F(JpegDownscaleFixture, ABwDecodeAtOneToOneGetsItsDitherBand) {
  const Levels levels = decode("ramp_420_480.jpg", 480, 32, true);
  ASSERT_EQ(levels.width, 480);
  const BwCount c = countBw(levels);
  EXPECT_EQ(c.grey, 0) << "a 4-level rendition where the B/W one was asked for";
  EXPECT_NEAR(c.black, 0.5, 0.06);
}

TEST_F(JpegDownscaleFixture, ABwDecodeWithoutRoomForItsBandStaysTwoLevel) {
  const HostFreeHeap tight(20 * 1024);  // the 8,640-byte band, but not the headroom the decode needs after it
  const Levels levels = decode("ramp_420_480.jpg", 480, 32, true);
  ASSERT_EQ(levels.width, 480);
  const BwCount c = countBw(levels);
  EXPECT_EQ(c.grey, 0) << "the ordered fallback must still be two levels";
  EXPECT_NEAR(c.black, 0.5, 0.06);
}

// A file without its EOI (decoder review, 2026-11-30): TJpgDec's 16-bit look-ahead ran off the end and the last MCUs
// failed (JDR_INP), a framed gap; it now decodes as the whole file does. A file cut inside its data still draws the
// frame (FailedDecodeFixture).
TEST_F(JpegDownscaleFixture, AFileWithoutItsEoiDecodesWhole) {
  const Levels whole = decode("thin_lines_gray.jpg", 600, 32);
  const Levels noEoi = decode("thin_lines_gray_noeoi.jpg", 600, 32);
  ASSERT_EQ(whole.px.size(), 600u * 32);
  EXPECT_TRUE(noEoi.px == whole.px);
}

TEST_F(JpegDownscaleFixture, VerticalLinesSurviveTheResidualDownscale) {
  const Levels img = decode("thin_lines_gray.jpg", kDstLength, kDstBreadth);
  ASSERT_EQ(img.px.size(), static_cast<size_t>(kDstLength) * kDstBreadth);
  for (const int y : {0, kDstBreadth / 2, kDstBreadth - 1}) {
    const auto lost = lostLines([&](const int i) { return img.at(i, y); });
    EXPECT_TRUE(lost.empty()) << "row " << y << ": source columns " << join(lost) << "vanished";
  }
}

// The same across MCU rows: a line in the last source row of an MCU row is only kept if the
// output row straddling that boundary collects the upper MCU row's share.
TEST_F(JpegDownscaleFixture, HorizontalLinesSurviveTheResidualDownscale) {
  const Levels img = decode("thin_hlines_gray.jpg", kDstBreadth, kDstLength);
  ASSERT_EQ(img.px.size(), static_cast<size_t>(kDstLength) * kDstBreadth);
  for (const int x : {0, kDstBreadth / 2, kDstBreadth - 1}) {
    const auto lost = lostLines([&](const int i) { return img.at(x, i); });
    EXPECT_TRUE(lost.empty()) << "column " << x << ": source rows " << join(lost) << "vanished";
  }
}

// The other half of the contract: averaging must not put ink where the source has none. Every
// output pixel whose footprint (plus a pixel of margin for JPEG ringing) holds no line must stay
// exactly white -- in both orientations, since the carried partials at block and MCU-row edges
// are where a rounding slip shows up first (it once wrapped near-white to ~100: a dotted grid).
TEST_F(JpegDownscaleFixture, WhiteBetweenLinesStaysWhite) {
  const Levels v = decode("thin_lines_gray.jpg", kDstLength, kDstBreadth);
  const Levels h = decode("thin_hlines_gray.jpg", kDstBreadth, kDstLength);
  ASSERT_FALSE(v.px.empty());
  ASSERT_FALSE(h.px.empty());
  int checked = 0;
  for (int i = 0; i < kDstLength; ++i) {
    const int from = i * kSrcLength / kDstLength - 1;
    const int to = ((i + 1) * kSrcLength + kDstLength - 1) / kDstLength + 1;  // exclusive
    bool clear = true;
    for (int src = std::max(from, 0); src < to; ++src) clear &= (src - kFirstLine) % kLinePitch != 0;
    if (!clear) continue;
    ++checked;
    for (int j = 0; j < kDstBreadth; ++j) {
      ASSERT_EQ(v.at(i, j), 3) << "vertical-line image, column " << i << " row " << j;
      ASSERT_EQ(h.at(j, i), 3) << "horizontal-line image, row " << i << " column " << j;
    }
  }
  EXPECT_GT(checked, kDstLength / 4);
}

// Progressive JPEGs used to render from their first (DC) scan only: 1/8 resolution, upscaled,
// which wipes out every one of these lines. Through the full decoder they come out like the
// baseline file above.
TEST_F(JpegDownscaleFixture, ProgressiveLinesSurviveTheFullDecoder) {
  const Levels img = decode("thin_lines_prog.jpg", kDstLength, kDstBreadth);
  ASSERT_EQ(img.px.size(), static_cast<size_t>(kDstLength) * kDstBreadth);
  const auto lost = lostLines([&](const int i) { return img.at(i, kDstBreadth / 2); });
  EXPECT_TRUE(lost.empty()) << "source columns " << join(lost) << "vanished";
}

// With no arena and too little heap for any finer workspace beside its floor, the decode falls back
// to the 1/8 one (a few KB, which asks for no floor) rather than fail: a blurred picture beats a
// placeholder. A 1/8 level averages each 8x8 block, so a 1-px line never gets darker than ~3/4
// white there -- no pixel reaches the two darkest levels, which the full decode draws every line
// with. That is how the test knows which decode ran.
TEST_F(JpegDownscaleFixture, ProgressiveFallsBackToTheEighthWhenNoFinerWorkspaceFits) {
  FsFile file;
  ASSERT_TRUE(file.openForRead(JPEG_FIXTURE_DIR "/thin_lines_prog.jpg"));
  ProgressiveJpeg::ImageInfo info;
  ASSERT_EQ(ProgressiveJpeg::probe(file, info), ProgressiveJpeg::Result::Ok);
  file.close();
  auto darkPixels = [](const Levels& img) {
    return std::count_if(img.px.begin(), img.px.end(), [](uint8_t v) { return v <= 1; });
  };

  const Levels full = decode("thin_lines_prog.jpg", kDstLength, kDstBreadth);
  ASSERT_GT(darkPixels(full), 0) << "the full decode draws the lines dark";

  const uint32_t savedHeap = ESP.getFreeHeap();
  // One byte short of the smallest workspace plus its 20 KB floor; still enough for the cache.
  ESP.setFreeHeap(static_cast<uint32_t>(ProgressiveJpeg::workspaceBytes(info, 3) + 20 * 1024 - 1));
  const Levels preview = decode("thin_lines_prog.jpg", kDstLength, kDstBreadth);
  ESP.setFreeHeap(savedHeap);

  ASSERT_EQ(preview.px.size(), static_cast<size_t>(kDstLength) * kDstBreadth) << "the 1/8 decode must still render";
  EXPECT_EQ(darkPixels(preview), 0) << "expected the 1/8 decode, got a finer one";
}

// The 1/8 workspace is taken from whatever the 16 KB entry gate left while it is at most 4 KB;
// one that grows past that with the picture's width must leave the 12 KB the gate leaves beside
// a 4 KB one, or the rest of the decode runs out. With no arena, so the heap serves it.
TEST_F(JpegDownscaleFixture, AnEighthWorkspaceOverAFewKbLeavesTheHeapItsFloor) {
  const auto eighthOf = [](const char* name) {
    FsFile file;
    EXPECT_TRUE(file.openForRead(std::string(JPEG_FIXTURE_DIR "/") + name));
    ProgressiveJpeg::ImageInfo info;
    EXPECT_EQ(ProgressiveJpeg::probe(file, info), ProgressiveJpeg::Result::Ok);
    file.close();
    return static_cast<uint32_t>(ProgressiveJpeg::workspaceBytes(info, 3));
  };
  const auto decodeAt = [&](const char* name, const int width, const int height, const uint32_t freeHeap) {
    RenderConfig config;
    config.x = 0;
    config.y = 0;
    config.maxWidth = width;
    config.maxHeight = height;
    config.useExactDimensions = true;
    config.useDithering = false;
    config.cachePath = (work / "eighth.pxc").string();
    const uint32_t savedHeap = ESP.getFreeHeap();
    ESP.setFreeHeap(freeHeap);
    JpegToFramebufferConverter converter;
    const bool drawn = converter.decodeToFramebuffer(std::string(JPEG_FIXTURE_DIR "/") + name, renderer, config);
    ESP.setFreeHeap(savedHeap);
    return drawn;
  };
  constexpr uint32_t kGate = 16 * 1024;
  constexpr uint32_t kFloor = 12 * 1024;
  const uint32_t narrow = eighthOf("prog_full_420.jpg");
  ASSERT_LE(narrow, 4u * 1024);
  EXPECT_TRUE(decodeAt("prog_full_420.jpg", 150, 104, kGate)) << "a few KB: the gate is enough";

  const uint32_t wide = eighthOf("progressive_wide_8000.jpg");  // 8000x16 into 1000x2: 1/8 wanted
  ASSERT_GT(wide, 4u * 1024);
  ASSERT_GT(wide + kFloor - 1, kGate) << "past the gate, so only the floor can refuse it";
  EXPECT_FALSE(decodeAt("progressive_wide_8000.jpg", 1000, 2, wide + kFloor - 1)) << "a byte short of the floor";
  EXPECT_TRUE(decodeAt("progressive_wide_8000.jpg", 1000, 2, wide + kFloor));
}

// A 1/8 decode enlarged to the box goes through the bilinear resize of the whole picture
// (ProgressiveJpeg::decodeResized): the per-band resampler sees one row of blocks at a time and
// leaves a step at every band edge. It is the same picture whether the heap held the 1/8 workspace
// beside the usual 20 KB, or only the bare 1/8 workspace.
TEST_F(JpegDownscaleFixture, AnEnlargedEighthIsTheResizeHoweverItCameToBe) {
  FsFile file;
  ASSERT_TRUE(file.openForRead(JPEG_FIXTURE_DIR "/prog_full_420.jpg"));
  ProgressiveJpeg::ImageInfo info;
  ASSERT_EQ(ProgressiveJpeg::probe(file, info), ProgressiveJpeg::Result::Ok);
  file.close();
  const uint32_t savedHeap = ESP.getFreeHeap();
  // 203x141 into 150x104 wants 1/1; a byte short of 1/4's workspace and its floor leaves 1/8.
  ESP.setFreeHeap(static_cast<uint32_t>(ProgressiveJpeg::workspaceBytes(info, 2) + 20 * 1024 - 1));
  const Levels besideTheFloor = decode("prog_full_420.jpg", 150, 104);
  ESP.setFreeHeap(static_cast<uint32_t>(ProgressiveJpeg::workspaceBytes(info, 3) + 20 * 1024 - 1));
  const Levels bare = decode("prog_full_420.jpg", 150, 104);
  ESP.setFreeHeap(savedHeap);
  ASSERT_FALSE(besideTheFloor.px.empty());
  EXPECT_EQ(besideTheFloor.px, bare.px);
}

// prog_full_420.jpg with the Huffman table of its first AC scan over-subscribed (two more codes of
// length 1, two fewer of a longer length: the segment keeps its size). Only AC scans use it.
std::vector<uint8_t> withABrokenAcTable() {
  std::ifstream in(JPEG_FIXTURE_DIR "/prog_full_420.jpg", std::ios::binary);
  std::vector<uint8_t> d{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
  size_t lastDht = 0;
  for (size_t i = 2; i + 4 < d.size();) {
    if (d[i] != 0xFF) return {};
    const uint8_t marker = d[i + 1];
    const size_t length = (static_cast<size_t>(d[i + 2]) << 8) | d[i + 3];
    if (marker == 0xC4) lastDht = i;
    if (marker == 0xDA && d[i + 5 + 2 * d[i + 4]] > 0) break;  // Ss > 0: the first AC scan
    i += 2 + length;
    if (marker == 0xDA) {  // skip its entropy data to the next marker
      while (i + 1 < d.size() && !(d[i] == 0xFF && d[i + 1] != 0x00 && (d[i + 1] < 0xD0 || d[i + 1] > 0xD7))) ++i;
    }
  }
  if (lastDht == 0 || (d[lastDht + 4] >> 4) != 1) return {};  // an AC table first in the segment
  uint8_t* counts = &d[lastDht + 5];
  for (int k = 1; k < 16; ++k) {
    if (counts[k] >= 2) {
      counts[0] = static_cast<uint8_t>(counts[0] + 2);
      counts[k] = static_cast<uint8_t>(counts[k] - 2);
      return d;
    }
  }
  return {};
}

// The full decoder refuses that file before its first row (the table cannot be built); a 1/8
// session never builds an AC table, so the picture comes from the DC scans, resized. It is the
// clean file's 1/8 picture: only an AC table differs.
TEST_F(JpegDownscaleFixture, AFileTheFullDecoderRefusesIsDrawnFromItsDcScans) {
  const std::vector<uint8_t> broken = withABrokenAcTable();
  ASSERT_FALSE(broken.empty());
  const std::string path = (work / "broken_ac_table.jpg").string();
  std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(broken.data()), broken.size());
  {
    FsFile file;
    ASSERT_TRUE(file.openForRead(path));
    ProgressiveJpeg::DecodeOptions options;
    EXPECT_EQ(
        ProgressiveJpeg::decode(
            file, options, [](void*, uint16_t, const uint8_t*, uint16_t, uint16_t, uint16_t) { return true; }, nullptr),
        ProgressiveJpeg::Result::InvalidData)
        << "the full decoder refuses it";
    file.close();
  }
  FsFile file;
  ASSERT_TRUE(file.openForRead(JPEG_FIXTURE_DIR "/prog_full_420.jpg"));
  ProgressiveJpeg::ImageInfo info;
  ASSERT_EQ(ProgressiveJpeg::probe(file, info), ProgressiveJpeg::Result::Ok);
  file.close();
  const uint32_t savedHeap = ESP.getFreeHeap();
  ESP.setFreeHeap(static_cast<uint32_t>(ProgressiveJpeg::workspaceBytes(info, 2) + 20 * 1024 - 1));
  const Levels eighth = decode("prog_full_420.jpg", 150, 104);  // the clean file, room for 1/8 only
  ESP.setFreeHeap(savedHeap);
  ASSERT_FALSE(eighth.px.empty());
  const Levels refused = decodePath(path, 150, 104);
  EXPECT_EQ(refused.px, eighth.px);
}

// ...but not a decode the card failed: the error is not the file's, and the 1/8 picture would be
// cached as the box's for good. The placeholder is drawn, nothing is cached, and the next pass
// decodes again. Reads fail from the middle of prog_420_dc_first.jpg on: the full decode's index
// reads the whole file and meets them; a 1/8 decode needs only the first scan and would not.
TEST_F(JpegDownscaleFixture, ACardErrorIsNotRetriedAtAnEighth) {
  const std::string jpg = JPEG_FIXTURE_DIR "/prog_420_dc_first.jpg";
  ASSERT_FALSE(decode("prog_420_dc_first.jpg", 150, 104).px.empty()) << "control: it decodes and caches";
  struct ReadsFailFrom {
    explicit ReadsFailFrom(const long offset) { FsFile::failReadsFrom = offset; }
    ~ReadsFailFrom() { FsFile::failReadsFrom = -1; }
    ReadsFailFrom(const ReadsFailFrom&) = delete;
    ReadsFailFrom& operator=(const ReadsFailFrom&) = delete;
  } cut(static_cast<long>(fs::file_size(jpg) / 2));
  {
    FsFile file;
    ASSERT_TRUE(file.openForRead(jpg));
    ProgressiveJpeg::DecodeOptions options;
    const auto eighth = ProgressiveJpeg::decodeResized(
        file, options, 150, 104, [](void*, uint16_t, const uint8_t*, uint16_t) { return true; }, nullptr);
    file.close();
    ASSERT_EQ(eighth, ProgressiveJpeg::Result::Ok) << "the 1/8 decode alone gets past the failing reads";
  }
  RenderConfig config;
  config.x = 0;
  config.y = 0;
  config.maxWidth = 150;
  config.maxHeight = 104;
  config.useExactDimensions = true;
  config.useDithering = false;
  config.cachePath = (work / "card_error.pxc").string();
  JpegToFramebufferConverter converter;
  EXPECT_TRUE(converter.decodeToFramebuffer(jpg, renderer, config)) << "the placeholder is drawn";
  EXPECT_FALSE(fs::exists(config.cachePath)) << "a decode the card failed is not cached";
}

// A 1/8 resize reads the first DC scan only (DecodeOptions::firstDcScanOnly), not on to the scan that makes
// DC final: with libjpeg's default script (prog_full_420.jpg) that is the DC refinement, two thirds into the
// file. The picture is that of the full DC, less the one bit the refinement adds: at most one quantised DC
// step, q_dc / 8 grey levels at 1/8 scale. A file whose first DC scan has Al = 2 (prog_420_dc_al2.jpg) loses
// two bits that way, so it keeps reading to Al = 0.
struct EighthRun {
  std::vector<uint8_t> px;  // ceil(w / 8) x ceil(h / 8) gray pixels
  uint32_t bytesRead = 0;
};

std::vector<uint8_t> fileBytes(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// The first luma quantiser entry, DC's, of a baseline-precision table.
int lumaDcQuantiser(const std::vector<uint8_t>& jpg) {
  for (size_t i = 2; i + 5 < jpg.size(); ++i)
    if (jpg[i] == 0xFF && jpg[i + 1] == 0xDB) return jpg[i + 5];  // length, then Pq/Tq, then entry 0
  return -1;
}

// One past the last byte of the first scan's entropy data.
size_t firstScanEnd(const std::vector<uint8_t>& jpg) {
  size_t i = 2;
  while (i + 3 < jpg.size()) {
    const size_t end = i + 2 + ((jpg[i + 2] << 8) | jpg[i + 3]);
    if (jpg[i + 1] == 0xDA) {
      i = end;
      while (i + 1 < jpg.size() && !(jpg[i] == 0xFF && jpg[i + 1] != 0x00 && (jpg[i + 1] < 0xD0 || jpg[i + 1] > 0xD7)))
        ++i;
      return i;
    }
    i = end;
  }
  return 0;
}

struct Bands {
  std::vector<uint8_t>* px;
};

// decodeResized() to the 1/8 size itself (one output pixel per block), through the rows' callback.
EighthRun resizedEighth(const std::string& path) {
  EighthRun run;
  FsFile file;
  EXPECT_TRUE(file.openForRead(path.c_str()));
  ProgressiveJpeg::ImageInfo info;
  EXPECT_EQ(ProgressiveJpeg::probe(file, info), ProgressiveJpeg::Result::Ok);
  const uint16_t w = static_cast<uint16_t>((info.width + 7) / 8);
  const uint16_t h = static_cast<uint16_t>((info.height + 7) / 8);
  ProgressiveJpeg::DecodeStats stats;
  ProgressiveJpeg::DecodeOptions options;
  options.stats = &stats;
  EXPECT_EQ(ProgressiveJpeg::decodeResized(
                file, options, w, h,
                [](void* user, uint16_t, const uint8_t* gray, uint16_t width) {
                  auto* px = static_cast<std::vector<uint8_t>*>(user);
                  px->insert(px->end(), gray, gray + width);
                  return true;
                },
                &run.px),
            ProgressiveJpeg::Result::Ok);
  file.close();
  run.bytesRead = stats.bytesRead;
  return run;
}

// The same 1/8 session without the flag: decode() with whole blocks, the index running to Al = 0.
EighthRun fullDcEighth(const std::string& path) {
  EighthRun run;
  FsFile file;
  EXPECT_TRUE(file.openForRead(path.c_str()));
  ProgressiveJpeg::DecodeStats stats;
  ProgressiveJpeg::DecodeOptions options;
  options.scaleShift = 3;
  options.wholeBlocks = true;
  options.stats = &stats;
  EXPECT_EQ(ProgressiveJpeg::decode(
                file, options,
                [](void* user, uint16_t, const uint8_t* gray, uint16_t width, uint16_t rows, uint16_t stride) {
                  auto* px = static_cast<std::vector<uint8_t>*>(user);
                  for (uint16_t r = 0; r < rows; ++r)
                    px->insert(px->end(), gray + r * stride, gray + r * stride + width);
                  return true;
                },
                &run.px),
            ProgressiveJpeg::Result::Ok);
  file.close();
  run.bytesRead = stats.bytesRead;
  return run;
}

TEST_F(JpegDownscaleFixture, AnEighthResizeReadsTheFirstDcScanOfLibjpegsScript) {
  const std::string path = JPEG_FIXTURE_DIR "/prog_full_420.jpg";
  const std::vector<uint8_t> jpg = fileBytes(path);
  const EighthRun full = fullDcEighth(path);
  const EighthRun first = resizedEighth(path);
  ASSERT_EQ(first.px.size(), full.px.size());
  EXPECT_GT(full.bytesRead, jpg.size() / 2) << "control: Al = 0 comes with the DC refinement, far into the file";
  EXPECT_LE(first.bytesRead, 2 * (firstScanEnd(jpg) + 512))
      << "the first DC scan's extent, the index pass and the band pass each read it, a 512-byte read past it at most";
  const int qdc = lumaDcQuantiser(jpg);
  ASSERT_GT(qdc, 0);
  int worst = 0;
  for (size_t i = 0; i < full.px.size(); ++i) worst = std::max(worst, std::abs(first.px[i] - full.px[i]));
  EXPECT_LE(worst, (qdc + 7) / 8) << "one missing DC bit is one quantised DC step, q_dc / 8 levels at 1/8";
}

TEST_F(JpegDownscaleFixture, AFirstDcScanAtAl2KeepsReadingToTheFinalDc) {
  const std::string path = JPEG_FIXTURE_DIR "/prog_420_dc_al2.jpg";
  const EighthRun full = fullDcEighth(path);
  const EighthRun resized = resizedEighth(path);
  ASSERT_FALSE(resized.px.empty());
  EXPECT_EQ(resized.bytesRead, full.bytesRead) << "the old path: on to the refinement to Al = 0";
  EXPECT_EQ(resized.px, full.px) << "two missing bits are not taken";
}

// One decode, both caches (RenderConfig::companionCachePath). The reader's BW-primary decode used
// to be followed by a second full decode for the grey cache -- 2.35 s each for a progressive
// diagram on the X3. The merge is only sound as a pure optimisation: the two files must be byte
// for byte what two separate decodes write.
class JpegCompanionCache : public JpegDownscaleFixture, public testing::WithParamInterface<const char*> {
 protected:
  std::vector<uint8_t> decodeTo(const char* primary, const bool monochrome, const char* companion = nullptr) {
    RenderConfig config;
    config.x = 0;
    config.y = 0;
    // 600 -> 570 is a residual scale of 0.95, as on the X3 diagram that exposed it: charging a
    // progressive band TJpgDec's 16 source rows (17 output rows) overran the 8 KB dither-band
    // budget (14 rows at this width), dropping the band -- and with it the companion.
    config.maxWidth = 570;
    config.maxHeight = 30;
    config.useExactDimensions = true;
    config.monochromeOutput = monochrome;
    config.cachePath = (work / primary).string();
    if (companion) config.companionCachePath = (work / companion).string();
    JpegToFramebufferConverter converter;
    EXPECT_TRUE(converter.decodeToFramebuffer(std::string(JPEG_FIXTURE_DIR "/") + GetParam(), renderer, config));
    return read(primary);
  }
  std::vector<uint8_t> read(const char* name) const {
    std::ifstream in((work / name).string(), std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
  }
};

TEST_P(JpegCompanionCache, MergedDecodeMatchesTwoSeparateOnes) {
  const auto bw = decodeTo("sep_bw.pxc", true);
  const auto grey = decodeTo("sep_grey.pxc", false);
  ASSERT_FALSE(bw.empty());
  ASSERT_FALSE(grey.empty());
  ASSERT_NE(bw, grey) << "the two variants must differ, or this test proves nothing";

  EXPECT_EQ(decodeTo("merged_bw.pxc", true, "merged_grey.pxc"), bw) << "the drawn variant must not change";
  EXPECT_EQ(read("merged_grey.pxc"), grey) << "the companion must equal its own separate decode";
}

INSTANTIATE_TEST_SUITE_P(ProgressiveAndBaseline, JpegCompanionCache,
                         testing::Values("thin_lines_prog.jpg", "thin_lines_gray.jpg"));

}  // namespace
