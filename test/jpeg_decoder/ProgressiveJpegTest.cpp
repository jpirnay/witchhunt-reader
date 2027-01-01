// Full progressive JPEG decoding (lib/ProgressiveJpeg).
//
// The DC-only fallback shows a progressive JPEG at 1/8 resolution, upscaled: text in a diagram
// becomes mush. ProgressiveJpeg decodes every scan, band by band, and must reproduce libjpeg's
// own luma -- at 1/1 exactly (up to IDCT rounding), and at 1/2..1/8 as the reduced-size IDCT of
// the same blocks.
//
// Fixtures (fixtures/generate_fixtures.py) use libjpeg's successive-approximation scan script:
// interleaved DC first + refinement, spectral-selection AC first scans with Al > 0, and AC
// refinement scans -- every decode path. One of them adds restart markers every 3 units, and
// prog_420_dc_first.jpg completes DC in its first scan, as real covers do.
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include "HalStorage.h"  // FsFile (stdio-backed shim)
#include "ProgressiveJpeg.h"
#include "test/shims/HostTempDir.h"

#ifndef FIXTURE_DIR
#define FIXTURE_DIR "."
#endif

namespace {

std::string fixture(const std::string& name) { return std::string(FIXTURE_DIR) + "/" + name; }

struct Gray {
  int w = 0;
  int h = 0;
  std::vector<uint8_t> px;
  int at(const int x, const int y) const { return px[static_cast<size_t>(y) * w + x]; }
};

Gray loadPgm(const std::string& path) {
  Gray out;
  FILE* fp = fopen(path.c_str(), "rb");
  EXPECT_NE(fp, nullptr) << path;
  if (!fp) return out;
  char magic[3] = {};
  int maxval = 0;
  if (fscanf(fp, "%2s %d %d %d", magic, &out.w, &out.h, &maxval) == 4 && std::string(magic) == "P5" && maxval == 255) {
    fgetc(fp);
    out.px.resize(static_cast<size_t>(out.w) * out.h);
    EXPECT_EQ(fread(out.px.data(), 1, out.px.size(), fp), out.px.size());
  }
  fclose(fp);
  return out;
}

// What a 1/2^s decode should equal, derived from libjpeg's full-resolution luma: each 8x8 block
// forward-transformed, its top-left n x n coefficients inverted with the n-point IDCT (n = 8 >> s),
// over the floor(w >> s) x floor(h >> s) output. Edge blocks are padded by replicating the last
// row/column, which is what the encoder did.
// `wholeBlocks`: every block, the partial ones at the right and bottom edges too.
Gray reducedReference(const Gray& full, const int shift, const bool wholeBlocks = false) {
  const int n = 8 >> shift;
  const double pi = 3.14159265358979323846;
  auto c = [](const int k) { return k == 0 ? 0.70710678118654752 : 1.0; };
  Gray out;
  out.w = wholeBlocks ? (full.w + 7) / 8 * n : full.w >> shift;
  out.h = wholeBlocks ? (full.h + 7) / 8 * n : full.h >> shift;
  out.px.resize(static_cast<size_t>(out.w) * out.h);
  for (int by = 0; by * 8 < full.h; ++by) {
    for (int bx = 0; bx * 8 < full.w; ++bx) {
      double f[8][8];
      for (int v = 0; v < n; ++v) {
        for (int u = 0; u < n; ++u) {
          double sum = 0;
          for (int y = 0; y < 8; ++y) {
            for (int x = 0; x < 8; ++x) {
              const int p = full.at(std::min(bx * 8 + x, full.w - 1), std::min(by * 8 + y, full.h - 1)) - 128;
              sum += p * std::cos((2 * x + 1) * u * pi / 16) * std::cos((2 * y + 1) * v * pi / 16);
            }
          }
          f[v][u] = c(u) * c(v) / 4 * sum;
        }
      }
      for (int Y = 0; Y < n; ++Y) {
        for (int X = 0; X < n; ++X) {
          const int ox = bx * n + X;
          const int oy = by * n + Y;
          if (ox >= out.w || oy >= out.h) continue;
          double value = 128;
          for (int v = 0; v < n; ++v) {
            for (int u = 0; u < n; ++u) {
              value += c(u) / 2 * c(v) / 2 * f[v][u] * std::cos((2 * X + 1) * u * pi / (2 * n)) *
                       std::cos((2 * Y + 1) * v * pi / (2 * n));
            }
          }
          out.px[static_cast<size_t>(oy) * out.w + ox] =
              static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(value)), 0, 255));
        }
      }
    }
  }
  return out;
}

struct Capture {
  Gray image;
  int bands = 0;
  bool orderOk = true;
  static bool accept(void* user, uint16_t y, const uint8_t* gray, uint16_t width, uint16_t rows, uint16_t stride) {
    auto& c = *static_cast<Capture*>(user);
    if (y != c.image.h || (c.image.w != 0 && c.image.w != width) || stride < width) c.orderOk = false;
    c.image.w = width;
    for (uint16_t r = 0; r < rows; ++r) {
      c.image.px.insert(c.image.px.end(), gray + static_cast<size_t>(r) * stride,
                        gray + static_cast<size_t>(r) * stride + width);
    }
    c.image.h += rows;
    ++c.bands;
    return true;
  }
};

ProgressiveJpeg::Result decode(const std::string& name, const int shift, Capture& capture, uint8_t* workspace = nullptr,
                               const size_t workspaceSize = 0) {
  FsFile file;
  EXPECT_TRUE(file.openForRead(fixture(name)));
  ProgressiveJpeg::DecodeOptions options;
  options.scaleShift = static_cast<uint8_t>(shift);
  options.workspace = workspace;
  options.workspaceSize = workspaceSize;
  const auto result = ProgressiveJpeg::decode(file, options, Capture::accept, &capture);
  file.close();
  return result;
}

struct Diff {
  double mean = 0;
  int max = 0;
};

Diff compare(const Gray& a, const Gray& b) {
  Diff d;
  long sum = 0;
  for (size_t i = 0; i < a.px.size(); ++i) {
    const int e = std::abs(static_cast<int>(a.px[i]) - static_cast<int>(b.px[i]));
    sum += e;
    d.max = std::max(d.max, e);
  }
  d.mean = a.px.empty() ? 0 : static_cast<double>(sum) / a.px.size();
  return d;
}

struct Case {
  const char* jpg;
  const char* reference;
};

class ProgressiveJpegMatchesLibjpeg : public testing::TestWithParam<std::tuple<Case, int>> {};

TEST_P(ProgressiveJpegMatchesLibjpeg, AtEveryScale) {
  const auto& [c, shift] = GetParam();
  const Gray full = loadPgm(fixture(c.reference));
  ASSERT_FALSE(full.px.empty());
  const Gray expected = reducedReference(full, shift);

  Capture capture;
  const auto result = decode(c.jpg, shift, capture);
  ASSERT_EQ(result, ProgressiveJpeg::Result::Ok) << ProgressiveJpeg::resultName(result);
  if (expected.h == 0) {  // floor(h >> s) is 0: a picture shorter than 2^s pixels has no row
    EXPECT_EQ(capture.bands, 0);
    return;
  }
  EXPECT_TRUE(capture.orderOk) << "bands must arrive in order, full width";
  ASSERT_EQ(capture.image.w, expected.w);
  ASSERT_EQ(capture.image.h, expected.h);

  const Diff d = compare(capture.image, expected);
  // Our integer IDCT differs from libjpeg's islow by a level or two. The scaled references start
  // from libjpeg's CLAMPED pixels, so next to saturated edges they are a little off by
  // construction. A decoding error (a lost refinement bit, a scan out of step) shows up as a
  // whole block tens of levels off.
  // Measured: 1/1 mean 0.04 max 1; scaled mean <= 0.37 max <= 4.
  EXPECT_LT(d.mean, shift == 0 ? 0.2 : 0.6) << c.jpg << " at 1/" << (1 << shift);
  EXPECT_LE(d.max, shift == 0 ? 2 : 12) << c.jpg << " at 1/" << (1 << shift);
}

INSTANTIATE_TEST_SUITE_P(Fixtures, ProgressiveJpegMatchesLibjpeg,
                         testing::Combine(testing::Values(Case{"prog_full_420.jpg", "prog_full_420.y.pgm"},
                                                          Case{"prog_full_gray.jpg", "prog_full_gray.y.pgm"},
                                                          Case{"prog_full_444_rst.jpg", "prog_full_444_rst.y.pgm"}),
                                          testing::Values(0, 1, 2, 3)));

// The Free-Ink SDK decoder's test matrix (see generate_fixtures.py): 4:2:2 with restarts inside MCU
// rows, a restart at every MCU row, grayscale with restarts, and an image smaller than one MCU.
INSTANTIATE_TEST_SUITE_P(FreeInkMatrix, ProgressiveJpegMatchesLibjpeg,
                         testing::Combine(testing::Values(Case{"prog_422_rst.jpg", "prog_422_rst.y.pgm"},
                                                          Case{"prog_420_rst_row.jpg", "prog_420_rst_row.y.pgm"},
                                                          Case{"prog_gray_rst.jpg", "prog_gray_rst.y.pgm"},
                                                          Case{"prog_tiny_9x5.jpg", "prog_tiny_9x5.y.pgm"}),
                                          testing::Values(0, 1, 2, 3)));

// DC complete in the first scan (an interleaved DC scan at Al = 0, no DC refinement), the layout of
// the real covers measured. Its coefficients are prog_full_420.jpg's, and so is its reference.
INSTANTIATE_TEST_SUITE_P(DcInTheFirstScan, ProgressiveJpegMatchesLibjpeg,
                         testing::Combine(testing::Values(Case{"prog_420_dc_first.jpg", "prog_full_420.y.pgm"}),
                                          testing::Values(0, 1, 2, 3)));

// Chroma DC alone in the first scan, then luma DC in a scan of its own (a jpegtran scan script can order
// them so). prog_full_420.jpg's coefficients again, and its reference.
INSTANTIATE_TEST_SUITE_P(ChromaInTheFirstScan, ProgressiveJpegMatchesLibjpeg,
                         testing::Combine(testing::Values(Case{"prog_420_chroma_first.jpg", "prog_full_420.y.pgm"}),
                                          testing::Values(0, 1, 2, 3)));

// The same coefficients in another scan layout decode to the same rows, byte for byte.
TEST(ProgressiveJpeg, AnotherScanLayoutOfTheSameCoefficientsDecodesAlike) {
  for (const int shift : {0, 1, 2, 3}) {
    Capture libjpegScript;
    Capture dcFirst;
    ASSERT_EQ(decode("prog_full_420.jpg", shift, libjpegScript), ProgressiveJpeg::Result::Ok);
    ASSERT_EQ(decode("prog_420_dc_first.jpg", shift, dcFirst), ProgressiveJpeg::Result::Ok);
    ASSERT_FALSE(dcFirst.image.px.empty());
    EXPECT_TRUE(dcFirst.image.px == libjpegScript.image.px) << "at 1/" << (1 << shift);
  }
}

// decodeResized() at the size of the 1/8 picture over every block: nothing to interpolate, so it is
// the reduced reference of every block -- the partial ones at the right and bottom edges too, which
// a 1/8 decode leaves out (floor(width / 8)). Leaving them out stretched the rest over the box and
// put every sample up to a block away from where it belongs.
class ProgressiveJpegResizedIdentity : public testing::TestWithParam<Case> {};

TEST_P(ProgressiveJpegResizedIdentity, IsTheEighthOfEveryBlock) {
  const Case& c = GetParam();
  const Gray full = loadPgm(fixture(c.reference));
  ASSERT_FALSE(full.px.empty());
  const Gray expected = reducedReference(full, 3, /*wholeBlocks=*/true);
  ASSERT_TRUE(full.w % 8 != 0 || full.h % 8 != 0) << "the fixture must have a partial block";

  struct Rows {
    Gray image;
    static bool take(void* user, uint16_t y, const uint8_t* gray, uint16_t width) {
      auto& r = *static_cast<Rows*>(user);
      if (y != r.image.h) return false;
      r.image.w = width;
      r.image.px.insert(r.image.px.end(), gray, gray + width);
      ++r.image.h;
      return true;
    }
  } rows;
  FsFile file;
  ASSERT_TRUE(file.openForRead(fixture(c.jpg)));
  ProgressiveJpeg::DecodeOptions options;
  const auto result = ProgressiveJpeg::decodeResized(file, options, static_cast<uint16_t>(expected.w),
                                                     static_cast<uint16_t>(expected.h), Rows::take, &rows);
  file.close();
  ASSERT_EQ(result, ProgressiveJpeg::Result::Ok) << ProgressiveJpeg::resultName(result);
  ASSERT_EQ(rows.image.w, expected.w);
  ASSERT_EQ(rows.image.h, expected.h);
  const Diff d = compare(rows.image, expected);
  EXPECT_LT(d.mean, 0.6) << c.jpg;
  EXPECT_LE(d.max, 12) << c.jpg;
}

INSTANTIATE_TEST_SUITE_P(Fixtures, ProgressiveJpegResizedIdentity,
                         testing::Values(Case{"prog_full_420.jpg", "prog_full_420.y.pgm"},
                                         Case{"prog_full_gray.jpg", "prog_full_gray.y.pgm"},
                                         Case{"prog_full_444_rst.jpg", "prog_full_444_rst.y.pgm"}));

TEST(ProgressiveJpeg, ProbeReportsGeometry) {
  FsFile file;
  ASSERT_TRUE(file.openForRead(fixture("prog_full_420.jpg")));
  ProgressiveJpeg::ImageInfo info;
  ASSERT_EQ(ProgressiveJpeg::probe(file, info), ProgressiveJpeg::Result::Ok);
  EXPECT_EQ(file.position(), 0u) << "probe must rewind";
  file.close();
  EXPECT_EQ(info.width, 203);
  EXPECT_EQ(info.height, 141);
  EXPECT_EQ(info.componentCount, 3);
  EXPECT_EQ(info.maxHorizontal, 2);
  EXPECT_EQ(info.maxVertical, 2);
}

TEST(ProgressiveJpeg, RejectsBaselineWithoutEmittingRows) {
  Capture capture;
  EXPECT_EQ(decode("contrast_420.jpg", 0, capture), ProgressiveJpeg::Result::Unsupported);
  EXPECT_EQ(capture.bands, 0);
}

// The workspace is the decoder's whole working set; a caller-supplied block (the reader's scratch
// arena) must be enough on its own, even misaligned, and one byte short must be refused up front.
TEST(ProgressiveJpeg, RunsInACallerWorkspaceAndRefusesAShortOne) {
  FsFile file;
  ASSERT_TRUE(file.openForRead(fixture("prog_full_420.jpg")));
  ProgressiveJpeg::ImageInfo info;
  ASSERT_EQ(ProgressiveJpeg::probe(file, info), ProgressiveJpeg::Result::Ok);
  file.close();
  const size_t need = ProgressiveJpeg::workspaceBytes(info, 1);
  ASSERT_GT(need, 0u);

  std::vector<uint8_t> block(need + 1);
  Capture ok;
  EXPECT_EQ(decode("prog_full_420.jpg", 1, ok, block.data() + 1, need), ProgressiveJpeg::Result::Ok)
      << "an odd address must still work: the decoder aligns inside its own slack";
  EXPECT_EQ(ok.image.h, 141 >> 1);

  Capture refused;
  EXPECT_EQ(decode("prog_full_420.jpg", 1, refused, block.data(), need - 9), ProgressiveJpeg::Result::OutOfMemory);
  EXPECT_EQ(refused.bands, 0);
}

// Hostile headers (fixtures/generate_fixtures.py): a one-component frame's scan naming its component twice, and a
// second SOF2 changing the sampling after the geometry was laid out. Each sent the interleaved DC loop past its band
// and wrote past the workspace. They must be refused, with the guard after the caller's workspace untouched.
TEST(ProgressiveJpeg, RefusesHeadersThatWouldOverrunTheBand) {
  constexpr size_t GUARD_BYTES = 64 * 1024;
  constexpr uint8_t GUARD = 0xA5;
  for (const char* name : {"prog_gray_dupscan.jpg", "prog_444_double_sof.jpg"}) {
    for (int shift = 0; shift <= 3; ++shift) {
      SCOPED_TRACE(std::string(name) + " at 1/" + std::to_string(1 << shift));
      FsFile file;
      ASSERT_TRUE(file.openForRead(fixture(name)));
      ProgressiveJpeg::ImageInfo info;
      ASSERT_EQ(ProgressiveJpeg::probe(file, info), ProgressiveJpeg::Result::Ok);
      file.close();
      const size_t need = ProgressiveJpeg::workspaceBytes(info, static_cast<uint8_t>(shift));
      std::vector<uint8_t> block(need + GUARD_BYTES, GUARD);
      Capture capture;
      EXPECT_EQ(decode(name, shift, capture, block.data(), need), ProgressiveJpeg::Result::InvalidData);
      EXPECT_EQ(capture.bands, 0);
      const auto spill = std::find_if(block.begin() + static_cast<std::ptrdiff_t>(need), block.end(),
                                      [](const uint8_t b) { return b != GUARD; });
      EXPECT_TRUE(spill == block.end()) << "a write at +" << (spill - block.begin() - static_cast<std::ptrdiff_t>(need))
                                        << " past the workspace";
    }
  }
}

// Home's cover pass drives the decoder a slice at a time and reads other files in between. However
// the work is cut, the rows must be the one-shot decode's, byte for byte.
struct SteppedRun {
  Capture capture;
  int indexSteps = 0;
  int bandSteps = 0;
  ProgressiveJpeg::Result result = ProgressiveJpeg::Result::Ok;
};

SteppedRun decodeStepped(const std::string& name, const int shift, const uint16_t units) {
  SteppedRun run;
  FsFile file;
  EXPECT_TRUE(file.openForRead(fixture(name)));
  ProgressiveJpeg::DecodeOptions options;
  options.scaleShift = static_cast<uint8_t>(shift);
  ProgressiveJpeg::Decoder decoder;
  run.result = decoder.begin(file, options, Capture::accept, &run.capture);
  if (run.result != ProgressiveJpeg::Result::Ok) return run;
  EXPECT_TRUE(decoder.active());
  for (int guard = 0; guard < 100000; ++guard) {
    const int bandsBefore = run.capture.bands;
    run.result = decoder.step(units);
    (run.capture.bands == bandsBefore ? run.indexSteps : run.bandSteps)++;
    // Someone else moves the file position between slices.
    file.seek(3);
    uint8_t junk[7];
    file.read(junk, sizeof(junk));
    if (run.result != ProgressiveJpeg::Result::Pending) break;
  }
  decoder.end();
  EXPECT_FALSE(decoder.active());
  EXPECT_EQ(file.position(), 0u) << "end() rewinds to the JPEG's start";
  file.close();
  return run;
}

// The scale picks only the IDCT size, not how the decode is sliced, so one shift is enough here:
// ProgressiveJpegCheckpoint steps one unit at a time at shifts 0 and 1.
class ProgressiveJpegStepped : public testing::TestWithParam<std::tuple<const char*, int>> {};

TEST_P(ProgressiveJpegStepped, MatchesTheOneShotDecode) {
  const auto& [jpg, shift] = GetParam();
  Capture oneShot;
  ASSERT_EQ(decode(jpg, shift, oneShot), ProgressiveJpeg::Result::Ok);

  for (const uint16_t units : {uint16_t{1}, uint16_t{3}, uint16_t{UINT16_MAX}}) {
    const SteppedRun run = decodeStepped(jpg, shift, units);
    ASSERT_EQ(run.result, ProgressiveJpeg::Result::Ok) << ProgressiveJpeg::resultName(run.result);
    EXPECT_TRUE(run.capture.orderOk);
    EXPECT_EQ(run.capture.image.w, oneShot.image.w);
    EXPECT_EQ(run.capture.image.h, oneShot.image.h);
    EXPECT_TRUE(run.capture.image.px == oneShot.image.px) << jpg << " units=" << units;
    if (units == 1) {
      EXPECT_GT(run.indexSteps, 1) << "a 4 KB index step must not read the whole file";
      // A band is one MCU row: one callback per block row it holds (two for 4:2:0).
      EXPECT_GT(run.bandSteps, 1);
      EXPECT_LE(run.bandSteps, run.capture.bands);
      EXPECT_GE(run.bandSteps * 2, run.capture.bands) << "one band per unit";
    }
  }
}

INSTANTIATE_TEST_SUITE_P(Fixtures, ProgressiveJpegStepped,
                         testing::Combine(testing::Values("prog_full_420.jpg", "prog_full_gray.jpg",
                                                          "prog_full_444_rst.jpg"),
                                          testing::Values(3)));

// A pass that gives up halfway (the reader opened a book) must leave nothing behind, and the next
// attempt starts clean.
TEST(ProgressiveJpeg, EndMidDecodeReleasesAndRestartsClean) {
  Capture oneShot;
  ASSERT_EQ(decode("prog_full_420.jpg", 1, oneShot), ProgressiveJpeg::Result::Ok);

  FsFile file;
  ASSERT_TRUE(file.openForRead(fixture("prog_full_420.jpg")));
  ProgressiveJpeg::DecodeOptions options;
  options.scaleShift = 1;
  Capture partial;
  ProgressiveJpeg::Decoder decoder;
  ASSERT_EQ(decoder.begin(file, options, Capture::accept, &partial), ProgressiveJpeg::Result::Ok);
  ProgressiveJpeg::Result r = ProgressiveJpeg::Result::Pending;
  while (r == ProgressiveJpeg::Result::Pending && partial.bands < 2) r = decoder.step(1);
  ASSERT_EQ(r, ProgressiveJpeg::Result::Pending);
  decoder.end();
  decoder.end();  // idempotent
  EXPECT_EQ(file.position(), 0u);
  EXPECT_EQ(decoder.step(1), ProgressiveJpeg::Result::InvalidData) << "no session after end()";

  Capture again;
  ASSERT_EQ(decoder.begin(file, options, Capture::accept, &again), ProgressiveJpeg::Result::Ok);
  do {
    r = decoder.step(2);
  } while (r == ProgressiveJpeg::Result::Pending);
  EXPECT_EQ(r, ProgressiveJpeg::Result::Ok);
  EXPECT_TRUE(again.image.px == oneShot.image.px);
  file.close();
}

TEST(ProgressiveJpeg, StepPollsTheAbortHook) {
  FsFile file;
  ASSERT_TRUE(file.openForRead(fixture("prog_full_gray.jpg")));  // one block row per band
  struct Hook {
    int calls = 0;
    int abortAt = 0;
    static bool poll(void* user) {
      auto& h = *static_cast<Hook*>(user);
      return ++h.calls >= h.abortAt;
    }
  } hook;
  hook.abortAt = 3;  // two bands, then abort before the third
  ProgressiveJpeg::DecodeOptions options;
  options.shouldAbort = Hook::poll;
  options.abortUser = &hook;
  Capture capture;
  ProgressiveJpeg::Decoder decoder;
  ASSERT_EQ(decoder.begin(file, options, Capture::accept, &capture), ProgressiveJpeg::Result::Ok);
  ProgressiveJpeg::Result r;
  do {
    r = decoder.step(1);
  } while (r == ProgressiveJpeg::Result::Pending);
  EXPECT_EQ(r, ProgressiveJpeg::Result::Aborted);
  EXPECT_EQ(capture.bands, 2);
  EXPECT_TRUE(decoder.active()) << "an abort leaves the session resumable";
  hook.abortAt = 1000;
  do {
    r = decoder.step(1);
  } while (r == ProgressiveJpeg::Result::Pending);
  EXPECT_EQ(r, ProgressiveJpeg::Result::Ok) << "stepping on after an abort finishes the decode";
  decoder.end();
  file.close();
}

// The reader's image lane has to give its workspace back on every page turn. A checkpoint taken
// at any step -- mid index pass or between bands -- and resumed by a fresh decoder in a fresh
// workspace must continue with exactly the rows the uninterrupted decode would have emitted.
std::string tempPath(const std::string& name) { return (hostTempDir() / ("pjpeg_" + name)).string(); }

class ProgressiveJpegCheckpoint : public testing::TestWithParam<std::tuple<const char*, int>> {};

TEST_P(ProgressiveJpegCheckpoint, ResumesWithIdenticalRowsFromEveryStep) {
  const auto& [jpg, shift] = GetParam();
  Capture oneShot;
  ASSERT_EQ(decode(jpg, shift, oneShot), ProgressiveJpeg::Result::Ok);
  const std::string ckpt = tempPath(std::string(jpg) + "_" + std::to_string(shift) + ".ckpt");

  // How many 1-unit steps the whole decode takes.
  const int totalSteps = [&] {
    SteppedRun run = decodeStepped(jpg, shift, 1);
    return run.indexSteps + run.bandSteps;
  }();
  ASSERT_GT(totalSteps, 3);

  for (int stop = 1; stop < totalSteps; ++stop) {
    SCOPED_TRACE("checkpoint after step " + std::to_string(stop));
    Capture capture;
    ProgressiveJpeg::DecodeOptions options;
    options.scaleShift = static_cast<uint8_t>(shift);
    {
      FsFile file;
      ASSERT_TRUE(file.openForRead(fixture(jpg)));
      ProgressiveJpeg::Decoder first;
      ASSERT_EQ(first.begin(file, options, Capture::accept, &capture), ProgressiveJpeg::Result::Ok);
      for (int i = 0; i < stop; ++i) ASSERT_EQ(first.step(1), ProgressiveJpeg::Result::Pending);
      FsFile out;
      ASSERT_TRUE(out.openForWrite(ckpt));
      ASSERT_TRUE(first.writeCheckpoint(out));
      EXPECT_EQ(out.position(), first.checkpointSize());
      out.close();
      first.end();
      file.close();
    }
    // A different workspace address: the checkpoint must not depend on where the first one sat.
    std::vector<uint8_t> elsewhere;
    {
      FsFile file;
      ASSERT_TRUE(file.openForRead(fixture(jpg)));
      ProgressiveJpeg::ImageInfo info;
      ASSERT_EQ(ProgressiveJpeg::probe(file, info), ProgressiveJpeg::Result::Ok);
      elsewhere.resize(ProgressiveJpeg::workspaceBytes(info, static_cast<uint8_t>(shift)) + 3);
      options.workspace = elsewhere.data() + 3;
      options.workspaceSize = elsewhere.size() - 3;
      FsFile in;
      ASSERT_TRUE(in.openForRead(ckpt));
      ProgressiveJpeg::Decoder second;
      ASSERT_EQ(second.resume(file, options, Capture::accept, &capture, in), ProgressiveJpeg::Result::Ok);
      in.close();
      ProgressiveJpeg::Result r;
      do {
        r = second.step(1);
      } while (r == ProgressiveJpeg::Result::Pending);
      ASSERT_EQ(r, ProgressiveJpeg::Result::Ok);
      second.end();
      file.close();
    }
    EXPECT_TRUE(capture.orderOk);
    EXPECT_EQ(capture.image.h, oneShot.image.h);
    EXPECT_TRUE(capture.image.px == oneShot.image.px);
  }
  std::remove(ckpt.c_str());
}

// 1/8 is a session of another kind, the DC scans alone (a smaller layout), so it is checkpointed too.
INSTANTIATE_TEST_SUITE_P(Fixtures, ProgressiveJpegCheckpoint,
                         testing::Combine(testing::Values("prog_full_420.jpg", "prog_full_gray.jpg",
                                                          "prog_full_444_rst.jpg"),
                                          testing::Values(0, 1, 3)));

// A checkpoint only resumes the decode it was taken of.
TEST(ProgressiveJpeg, ResumeRefusesAForeignCheckpoint) {
  const std::string ckpt = tempPath("foreign.ckpt");
  Capture capture;
  {
    FsFile file;
    ASSERT_TRUE(file.openForRead(fixture("prog_full_420.jpg")));
    ProgressiveJpeg::DecodeOptions options;
    options.scaleShift = 1;
    ProgressiveJpeg::Decoder d;
    ASSERT_EQ(d.begin(file, options, Capture::accept, &capture), ProgressiveJpeg::Result::Ok);
    ASSERT_EQ(d.step(1), ProgressiveJpeg::Result::Pending);
    FsFile out;
    ASSERT_TRUE(out.openForWrite(ckpt));
    ASSERT_TRUE(d.writeCheckpoint(out));
    out.close();
  }
  const auto resumeWith = [&](const char* jpg, const int shift, const size_t truncateTo = 0) {
    if (truncateTo) std::filesystem::resize_file(ckpt, truncateTo);
    FsFile file;
    EXPECT_TRUE(file.openForRead(fixture(jpg)));
    ProgressiveJpeg::DecodeOptions options;
    options.scaleShift = static_cast<uint8_t>(shift);
    FsFile in;
    EXPECT_TRUE(in.openForRead(ckpt));
    ProgressiveJpeg::Decoder d;
    Capture c;
    const auto r = d.resume(file, options, Capture::accept, &c, in);
    EXPECT_FALSE(d.active() && r != ProgressiveJpeg::Result::Ok) << "a refused resume holds nothing";
    return r;
  };
  EXPECT_EQ(resumeWith("prog_full_420.jpg", 2), ProgressiveJpeg::Result::InvalidData) << "another scale";
  EXPECT_EQ(resumeWith("prog_full_gray.jpg", 1), ProgressiveJpeg::Result::InvalidData) << "another image";
  EXPECT_EQ(resumeWith("prog_full_420.jpg", 1), ProgressiveJpeg::Result::Ok) << "the image it was taken of";
  EXPECT_EQ(resumeWith("prog_full_420.jpg", 1, 100), ProgressiveJpeg::Result::InvalidData) << "a truncated file";
  std::remove(ckpt.c_str());
}

// Given read windows (DecodeOptions::readWindows, scanWindowBytes()), the decode reads each scan
// through a window of its own. With one buffer they all share, every scan re-read its 512 bytes in every band: a
// 106 KB cover took 1275 reads and 650 KB. The rows must not change, and a checkpoint taken with or
// without the windows must resume into either.
// The windows sit in the bit reader and the file is read the same way at every scale: one shift.
class ProgressiveJpegReadWindows : public testing::TestWithParam<std::tuple<const char*, int>> {};

struct WindowedRun {
  ProgressiveJpeg::Result result = ProgressiveJpeg::Result::InvalidData;
  ProgressiveJpeg::DecodeStats stats;
  Capture capture;
};

WindowedRun decodeWith(const std::string& name, const int shift, const bool windows) {
  WindowedRun run;
  FsFile file;
  EXPECT_TRUE(file.openForRead(fixture(name)));
  ProgressiveJpeg::ImageInfo info;
  EXPECT_EQ(ProgressiveJpeg::probe(file, info), ProgressiveJpeg::Result::Ok);
  std::vector<uint8_t> workspace(ProgressiveJpeg::workspaceBytes(info, static_cast<uint8_t>(shift)));
  // One byte off alignment: the decoder aligns the windows itself.
  std::vector<uint8_t> readWindows(windows ? ProgressiveJpeg::scanWindowBytes() + 4 : 0);
  ProgressiveJpeg::DecodeOptions options;
  options.scaleShift = static_cast<uint8_t>(shift);
  options.workspace = workspace.data();
  options.workspaceSize = workspace.size();
  if (windows) {
    options.readWindows = readWindows.data() + 1;
    options.readWindowsSize = readWindows.size() - 1;
  }
  options.stats = &run.stats;
  run.result = ProgressiveJpeg::decode(file, options, Capture::accept, &run.capture);
  file.close();
  return run;
}

TEST_P(ProgressiveJpegReadWindows, ReadTheFileFarLessOftenForTheSameRows) {
  const auto& [jpg, shift] = GetParam();
  const WindowedRun shared = decodeWith(jpg, shift, false);
  const WindowedRun windowed = decodeWith(jpg, shift, true);
  ASSERT_EQ(shared.result, ProgressiveJpeg::Result::Ok);
  ASSERT_EQ(windowed.result, ProgressiveJpeg::Result::Ok);
  EXPECT_TRUE(windowed.capture.orderOk);
  EXPECT_EQ(windowed.capture.image.h, shared.capture.image.h);
  EXPECT_TRUE(windowed.capture.image.px == shared.capture.image.px) << "the windows change only how the file is read";
  std::printf("[ pjpeg    ] %s 1/%d: %u reads / %u bytes with one shared buffer, %u / %u with the windows\n", jpg,
              1 << shift, static_cast<unsigned>(shared.stats.reads), static_cast<unsigned>(shared.stats.bytesRead),
              static_cast<unsigned>(windowed.stats.reads), static_cast<unsigned>(windowed.stats.bytesRead));
  EXPECT_LE(windowed.stats.reads * 4, shared.stats.reads);
  EXPECT_LT(windowed.stats.bytesRead, shared.stats.bytesRead);
}

INSTANTIATE_TEST_SUITE_P(Fixtures, ProgressiveJpegReadWindows,
                         testing::Combine(testing::Values("prog_full_420.jpg", "prog_full_gray.jpg",
                                                          "prog_full_444_rst.jpg"),
                                          testing::Values(0)));

TEST(ProgressiveJpeg, ACheckpointResumesWithOrWithoutTheReadWindows) {
  const char* const jpg = "prog_full_420.jpg";
  constexpr int kShift = 1;
  Capture oneShot;
  ASSERT_EQ(decode(jpg, kShift, oneShot), ProgressiveJpeg::Result::Ok);
  const std::string ckpt = tempPath("windows.ckpt");
  FsFile probeFile;
  ASSERT_TRUE(probeFile.openForRead(fixture(jpg)));
  ProgressiveJpeg::ImageInfo info;
  ASSERT_EQ(ProgressiveJpeg::probe(probeFile, info), ProgressiveJpeg::Result::Ok);
  probeFile.close();
  const size_t minimum = ProgressiveJpeg::workspaceBytes(info, kShift);
  for (const bool firstWindows : {false, true}) {
    for (const bool secondWindows : {false, true}) {
      // Stopped partway through the index (step 2), and partway through the bands.
      for (const int stop : {2, 12}) {
        SCOPED_TRACE(std::string("windows ") + (firstWindows ? "on" : "off") + " -> " + (secondWindows ? "on" : "off") +
                     ", stopped after step " + std::to_string(stop));
        Capture capture;
        ProgressiveJpeg::DecodeOptions options;
        options.scaleShift = kShift;
        std::vector<uint8_t> a(minimum);
        std::vector<uint8_t> aWindows(ProgressiveJpeg::scanWindowBytes());
        {
          FsFile file;
          ASSERT_TRUE(file.openForRead(fixture(jpg)));
          options.workspace = a.data();
          options.workspaceSize = a.size();
          options.readWindows = firstWindows ? aWindows.data() : nullptr;
          options.readWindowsSize = firstWindows ? aWindows.size() : 0;
          ProgressiveJpeg::Decoder first;
          ASSERT_EQ(first.begin(file, options, Capture::accept, &capture), ProgressiveJpeg::Result::Ok);
          for (int i = 0; i < stop; ++i) ASSERT_EQ(first.step(1), ProgressiveJpeg::Result::Pending);
          FsFile out;
          ASSERT_TRUE(out.openForWrite(ckpt));
          ASSERT_TRUE(first.writeCheckpoint(out));
          out.close();
          first.end();
          file.close();
        }
        std::vector<uint8_t> b(minimum + 5);
        std::vector<uint8_t> bWindows(ProgressiveJpeg::scanWindowBytes());
        {
          FsFile file;
          ASSERT_TRUE(file.openForRead(fixture(jpg)));
          options.workspace = b.data() + 5;
          options.workspaceSize = b.size() - 5;
          options.readWindows = secondWindows ? bWindows.data() : nullptr;
          options.readWindowsSize = secondWindows ? bWindows.size() : 0;
          FsFile in;
          ASSERT_TRUE(in.openForRead(ckpt));
          ProgressiveJpeg::Decoder second;
          ASSERT_EQ(second.resume(file, options, Capture::accept, &capture, in), ProgressiveJpeg::Result::Ok);
          in.close();
          ProgressiveJpeg::Result r;
          do {
            r = second.step(1);
          } while (r == ProgressiveJpeg::Result::Pending);
          ASSERT_EQ(r, ProgressiveJpeg::Result::Ok);
          second.end();
          file.close();
        }
        EXPECT_TRUE(capture.orderOk);
        EXPECT_TRUE(capture.image.px == oneShot.image.px);
      }
    }
  }
  std::remove(ckpt.c_str());
}

// A seek the card fails inside the file is a failed read, not the end of the data. SdFat's seekSet
// fails there when the FAT read of its cluster-chain walk does, and the banded decode seeks all the
// time. Taken for the end, it cut the scan index short or padded a scan with zero bits, and the
// decode could still report Ok: a wrong picture, cached like a whole one. Every offset a decode
// seeks to is failed in turn: each run reports an I/O error, whatever the data it was left with
// looked like (a converter retries other failures at 1/8 and caches what that draws), and the rows
// it emitted before the failure are the clean decode's.
struct SeekFault {
  explicit SeekFault(const long offset) { FsFile::failSeekAt = offset; }
  ~SeekFault() { FsFile::failSeekAt = -1; }
  SeekFault(const SeekFault&) = delete;
  SeekFault& operator=(const SeekFault&) = delete;
};

struct SeekLog {
  std::vector<size_t> offsets;
  SeekLog() { FsFile::seekLog = &offsets; }
  ~SeekLog() { FsFile::seekLog = nullptr; }
  SeekLog(const SeekLog&) = delete;
  SeekLog& operator=(const SeekLog&) = delete;
};

TEST(ProgressiveJpeg, ASeekTheCardFailsInsideTheFileIsAnError) {
  const char* const jpg = "prog_full_420.jpg";
  const auto fileSize = static_cast<size_t>(std::filesystem::file_size(fixture(jpg)));
  ProgressiveJpeg::ImageInfo info;
  {
    FsFile file;
    ASSERT_TRUE(file.openForRead(fixture(jpg)));
    ASSERT_EQ(ProgressiveJpeg::probe(file, info), ProgressiveJpeg::Result::Ok);
    file.close();
  }
  for (const int shift : {0, 3}) {
    for (const bool windows : {false, true}) {
      SCOPED_TRACE(std::string("1/") + std::to_string(1 << shift) + (windows ? ", read windows" : ", shared buffer"));
      std::vector<uint8_t> workspace(ProgressiveJpeg::workspaceBytes(info, static_cast<uint8_t>(shift)));
      std::vector<uint8_t> readWindows(ProgressiveJpeg::scanWindowBytes());
      const auto run = [&](Capture& capture) {
        FsFile file;
        EXPECT_TRUE(file.openForRead(fixture(jpg)));
        ProgressiveJpeg::DecodeOptions options;
        options.scaleShift = static_cast<uint8_t>(shift);
        options.workspace = workspace.data();
        options.workspaceSize = workspace.size();
        if (windows) {
          options.readWindows = readWindows.data();
          options.readWindowsSize = readWindows.size();
        }
        const auto result = ProgressiveJpeg::decode(file, options, Capture::accept, &capture);
        file.close();
        return result;
      };
      Capture clean;
      std::vector<size_t> offsets;
      {
        const SeekLog log;
        ASSERT_EQ(run(clean), ProgressiveJpeg::Result::Ok);
        offsets = log.offsets;
      }
      std::sort(offsets.begin(), offsets.end());
      offsets.erase(std::unique(offsets.begin(), offsets.end()), offsets.end());
      int failed = 0;
      for (const size_t offset : offsets) {
        if (offset >= fileSize) continue;  // past the end a seek fails by design: the end of the data
        const SeekFault fault(static_cast<long>(offset));
        Capture faulted;
        const auto result = run(faulted);
        ++failed;
        EXPECT_EQ(result, ProgressiveJpeg::Result::IoError)
            << "the seek to " << offset << " failed: " << ProgressiveJpeg::resultName(result);
        const std::vector<uint8_t>& rows = faulted.image.px;
        EXPECT_TRUE(rows.size() <= clean.image.px.size() &&
                    std::equal(rows.begin(), rows.end(), clean.image.px.begin()))
            << "the rows before the failed seek to " << offset << " are the clean decode's";
      }
      std::printf("[ pjpeg    ] %s 1/%d %s: %d seek offsets failed in turn\n", jpg, 1 << shift,
                  windows ? "windows" : "shared", failed);
      EXPECT_GT(failed, 0);
    }
  }
}

// ---- altered copies of a fixture, made on the fly -----------------------------------------------

std::vector<uint8_t> readBytes(const std::string& path) {
  std::vector<uint8_t> bytes;
  FILE* fp = fopen(path.c_str(), "rb");
  if (!fp) return bytes;
  int c;
  while ((c = fgetc(fp)) != EOF) bytes.push_back(static_cast<uint8_t>(c));
  fclose(fp);
  return bytes;
}

std::string writeTemp(const std::string& name, const std::vector<uint8_t>& bytes) {
  const std::string path = tempPath(name);
  FILE* fp = fopen(path.c_str(), "wb");
  EXPECT_NE(fp, nullptr);
  if (fp) {
    fwrite(bytes.data(), 1, bytes.size(), fp);
    fclose(fp);
  }
  return path;
}

// One scan of a JPEG: its header fields and where its entropy-coded data lies.
struct ScanSpan {
  int components = 0;
  int firstComponent = 0;  // the first component's id
  int ss = 0, se = 0, ah = 0, al = 0;
  size_t sosStart = 0;  // its SOS marker
  size_t dataStart = 0;
  size_t dataEnd = 0;  // the marker that ends it
};

std::vector<ScanSpan> scansOf(const std::vector<uint8_t>& d) {
  std::vector<ScanSpan> scans;
  size_t i = 2;
  while (i + 1 < d.size()) {
    if (d[i] != 0xFF) {
      ++i;
      continue;
    }
    const uint8_t marker = d[i + 1];
    if (marker == 0x00 || marker == 0xFF || (marker >= 0xD0 && marker <= 0xD7)) {
      ++i;
      continue;
    }
    if (!scans.empty() && scans.back().dataEnd == 0) scans.back().dataEnd = i;
    if (marker == 0xD9 || i + 3 >= d.size()) break;
    const size_t length = (static_cast<size_t>(d[i + 2]) << 8) | d[i + 3];
    if (marker == 0xDA) {
      ScanSpan s;
      s.components = d[i + 4];
      s.firstComponent = d[i + 5];
      const size_t o = i + 5 + 2 * s.components;
      s.ss = d[o];
      s.se = d[o + 1];
      s.ah = d[o + 2] >> 4;
      s.al = d[o + 2] & 15;
      s.sosStart = i;
      s.dataStart = i + 2 + length;
      scans.push_back(s);
    }
    i += 2 + length;
  }
  if (!scans.empty() && scans.back().dataEnd == 0) scans.back().dataEnd = d.size();
  return scans;
}

ProgressiveJpeg::Result decodePath(const std::string& path, const int shift, Capture& capture) {
  FsFile file;
  EXPECT_TRUE(file.openForRead(path));
  ProgressiveJpeg::DecodeOptions options;
  options.scaleShift = static_cast<uint8_t>(shift);
  const auto result = ProgressiveJpeg::decode(file, options, Capture::accept, &capture);
  file.close();
  return result;
}

// A 1/8 session skips every AC scan unread, so nothing in one's header may refuse the picture: the
// low-heap fallback draws what the DC scans hold. A decode that reads the scan still refuses it.
TEST(ProgressiveJpeg, AnEighthDoesNotReadTheAcScanHeadersItSkips) {
  const std::vector<uint8_t> whole = readBytes(fixture("prog_full_420.jpg"));
  const std::vector<ScanSpan> scans = scansOf(whole);
  const ScanSpan* ac = nullptr;
  for (const ScanSpan& s : scans) {
    if (s.firstComponent == 1 && s.components == 1 && s.ss > 0) {
      ac = &s;
      break;
    }
  }
  ASSERT_NE(ac, nullptr) << "the fixture has a luma AC scan";
  const size_t ns = ac->sosStart + 4;  // FF DA, length, then Ns, Ns x (Cs, Td/Ta), Ss, Se, Ah/Al
  const size_t spectral = ns + 1 + 2 * ac->components;
  struct Corruption {
    const char* name;
    size_t at;
    uint8_t value;
  };
  const Corruption corruptions[] = {
      {"Se below Ss", spectral + 1, 0},
      {"Al above 13", spectral + 2, 0x0E},
      {"two components in an AC scan", ns, 2},
      {"an unknown component", ns + 1, 9},
  };
  Capture clean;
  ASSERT_EQ(decode("prog_full_420.jpg", 3, clean), ProgressiveJpeg::Result::Ok);
  for (const Corruption& c : corruptions) {
    SCOPED_TRACE(c.name);
    std::vector<uint8_t> bytes = whole;
    bytes[c.at] = c.value;
    const std::string path = writeTemp("bad_ac_header.jpg", bytes);
    Capture eighth;
    const auto result = decodePath(path, 3, eighth);
    EXPECT_EQ(result, ProgressiveJpeg::Result::Ok) << ProgressiveJpeg::resultName(result);
    EXPECT_TRUE(eighth.image.px == clean.image.px);
    Capture full;
    EXPECT_EQ(decodePath(path, 0, full), ProgressiveJpeg::Result::InvalidData) << "1/1 decodes the scan";
    std::remove(path.c_str());
  }
}

// At 1/8 a block is one pixel, its DC level: the AC scans cannot change it, so the decode skips
// them. Rows must stay byte for byte what decoding every scan gave (recorded below from the decoder
// that still decoded them), and the file must be read less than at 1/4, which still needs them.
uint64_t fnv1a(const std::vector<uint8_t>& bytes) {
  uint64_t h = 1469598103934665603ULL;
  for (const uint8_t b : bytes) h = (h ^ b) * 1099511628211ULL;
  return h;
}

struct EighthCase {
  const char* jpg;
  uint64_t rowsHash;  // FNV-1a of the 1/8 rows when every scan was decoded
};

class ProgressiveJpegEighth : public testing::TestWithParam<EighthCase> {};

TEST_P(ProgressiveJpegEighth, SkipsTheAcScansWithTheSameRows) {
  const EighthCase& c = GetParam();
  for (const bool windows : {false, true}) {
    SCOPED_TRACE(windows ? "with read windows" : "with the shared buffer");
    const WindowedRun eighth = decodeWith(c.jpg, 3, windows);
    const WindowedRun quarter = decodeWith(c.jpg, 2, windows);
    ASSERT_EQ(eighth.result, ProgressiveJpeg::Result::Ok);
    ASSERT_EQ(quarter.result, ProgressiveJpeg::Result::Ok);
    EXPECT_TRUE(eighth.capture.orderOk);
    EXPECT_EQ(fnv1a(eighth.capture.image.px), c.rowsHash) << c.jpg;
    std::printf("[ pjpeg    ] %s %s: 1/8 %u reads / %u bytes, 1/4 %u / %u\n", c.jpg, windows ? "windows" : "shared",
                static_cast<unsigned>(eighth.stats.reads), static_cast<unsigned>(eighth.stats.bytesRead),
                static_cast<unsigned>(quarter.stats.reads), static_cast<unsigned>(quarter.stats.bytesRead));
    EXPECT_LT(eighth.stats.reads, quarter.stats.reads);
    EXPECT_LT(eighth.stats.bytesRead, quarter.stats.bytesRead);
  }
}

INSTANTIATE_TEST_SUITE_P(Fixtures, ProgressiveJpegEighth,
                         testing::Values(EighthCase{"prog_full_420.jpg", 13821861766860504631ULL},
                                         EighthCase{"prog_full_gray.jpg", 7087090682878387780ULL},
                                         EighthCase{"prog_full_444_rst.jpg", 10387207835323122819ULL},
                                         EighthCase{"thin_lines_prog.jpg", 2001519597461149831ULL},
                                         EighthCase{"progressive_tall.jpg", 11623068769939918297ULL},
                                         EighthCase{"prog_422_rst.jpg", 7783887560982999707ULL},
                                         EighthCase{"prog_420_rst_row.jpg", 5568282327642717411ULL},
                                         EighthCase{"prog_gray_rst.jpg", 11315821893079572744ULL},
                                         // prog_full_420.jpg's coefficients, DC in the first scan
                                         EighthCase{"prog_420_dc_first.jpg", 13821861766860504631ULL},
                                         // ...and with chroma DC alone in the first scan
                                         EighthCase{"prog_420_chroma_first.jpg", 13821861766860504631ULL}));

// A 1/8 decode needs nothing past the scan that makes luma DC final (a luma DC scan at Al = 0), so
// its index pass ends there and it reads the file no further. With every read that starts past
// that scan's data failing, the 1/8 decode is still Ok with the same rows, while a 1/4 decode,
// which needs the AC scans after it, fails. prog_420_dc_first.jpg completes DC in its first scan,
// as the real covers measured do; libjpeg's script (prog_full_420.jpg) in its DC refinement.
struct ReadsFailFrom {
  explicit ReadsFailFrom(const long offset) { FsFile::failReadsFrom = offset; }
  ~ReadsFailFrom() { FsFile::failReadsFrom = -1; }
  ReadsFailFrom(const ReadsFailFrom&) = delete;
  ReadsFailFrom& operator=(const ReadsFailFrom&) = delete;
};

TEST(ProgressiveJpeg, AnEighthReadsNothingPastTheScanThatCompletesLumaDc) {
  for (const char* jpg : {"prog_420_dc_first.jpg", "prog_full_420.jpg"}) {
    SCOPED_TRACE(jpg);
    const std::vector<uint8_t> bytes = readBytes(fixture(jpg));
    const std::vector<ScanSpan> scans = scansOf(bytes);
    const ScanSpan* completing = nullptr;
    for (const ScanSpan& s : scans) {
      if (s.firstComponent == 1 && s.ss == 0 && s.al == 0) {
        completing = &s;
        break;
      }
    }
    ASSERT_NE(completing, nullptr) << "the fixture's luma DC is complete somewhere";
    // The index reads the marker that ends the scan's data: its two bytes are the last it needs.
    const auto limit = static_cast<long>(completing->dataEnd + 2);
    ASSERT_LT(static_cast<size_t>(limit) + 1024, bytes.size()) << "AC data must follow";
    for (const bool windows : {false, true}) {
      SCOPED_TRACE(windows ? "with read windows" : "with the shared buffer");
      const WindowedRun clean = decodeWith(jpg, 3, windows);
      ASSERT_EQ(clean.result, ProgressiveJpeg::Result::Ok);
      WindowedRun eighth;
      WindowedRun quarter;
      {
        const ReadsFailFrom cut(limit);
        eighth = decodeWith(jpg, 3, windows);
        quarter = decodeWith(jpg, 2, windows);
      }
      EXPECT_EQ(eighth.result, ProgressiveJpeg::Result::Ok) << ProgressiveJpeg::resultName(eighth.result);
      EXPECT_TRUE(eighth.capture.image.px == clean.capture.image.px);
      EXPECT_EQ(quarter.result, ProgressiveJpeg::Result::IoError) << "1/4 reads the AC scans that follow";
      std::printf("[ pjpeg    ] %s %s: 1/8 %u reads / %u bytes of a %zu-byte file, luma DC complete at %ld\n", jpg,
                  windows ? "windows" : "shared", static_cast<unsigned>(clean.stats.reads),
                  static_cast<unsigned>(clean.stats.bytesRead), bytes.size(), limit);
    }
  }
}

// A first scan of chroma DC alone (a jpegtran scan script can put it first) touches no luma, so the
// index records no scan for it. The 1/8 resize (DecodeOptions::firstDcScanOnly) then judged a first
// scan that was not there -- a default Scan, Al = 0 -- ended the index with nothing recorded and
// failed the picture as invalid data. It must read on to the luma DC scan and draw what the same
// coefficients in libjpeg's script draw (prog_full_420.jpg: its first scan is interleaved DC at Al = 1).
TEST(ProgressiveJpeg, AFirstScanOfChromaAloneIsReadPast) {
  const std::vector<ScanSpan> scans = scansOf(readBytes(fixture("prog_420_chroma_first.jpg")));
  ASSERT_GE(scans.size(), 2u);
  EXPECT_NE(scans[0].firstComponent, 1) << "the first scan is chroma alone";
  EXPECT_EQ(scans[0].ss, 0);
  EXPECT_EQ(scans[1].firstComponent, 1) << "luma DC follows in a scan of its own";
  EXPECT_EQ(scans[1].components, 1);
  EXPECT_EQ(scans[1].ss, 0);
  EXPECT_EQ(scans[1].al, 1);

  struct Rows {
    Gray image;
    static bool take(void* user, uint16_t y, const uint8_t* gray, uint16_t width) {
      auto& r = *static_cast<Rows*>(user);
      if (y != r.image.h) return false;
      r.image.w = width;
      r.image.px.insert(r.image.px.end(), gray, gray + width);
      ++r.image.h;
      return true;
    }
  };
  const auto resized = [](const char* jpg, const uint16_t width, const uint16_t height, Rows& rows) {
    FsFile file;
    EXPECT_TRUE(file.openForRead(fixture(jpg)));
    ProgressiveJpeg::DecodeOptions options;
    const auto result = ProgressiveJpeg::decodeResized(file, options, width, height, Rows::take, &rows);
    file.close();
    return result;
  };
  // The 1/8 picture over every block (203 x 141 -> 26 x 18), and a box that enlarges it.
  const uint16_t boxes[][2] = {{26, 18}, {90, 60}};
  for (const auto& box : boxes) {
    SCOPED_TRACE(std::to_string(box[0]) + "x" + std::to_string(box[1]));
    Rows chromaFirst;
    Rows libjpegScript;
    const auto result = resized("prog_420_chroma_first.jpg", box[0], box[1], chromaFirst);
    ASSERT_EQ(result, ProgressiveJpeg::Result::Ok) << ProgressiveJpeg::resultName(result);
    ASSERT_EQ(resized("prog_full_420.jpg", box[0], box[1], libjpegScript), ProgressiveJpeg::Result::Ok);
    EXPECT_EQ(chromaFirst.image.w, box[0]);
    EXPECT_EQ(chromaFirst.image.h, box[1]);
    EXPECT_TRUE(chromaFirst.image.px == libjpegScript.image.px);
  }
  // Every scale reads past it too, and decodes the same rows as libjpeg's script.
  for (const int shift : {0, 1, 2, 3}) {
    SCOPED_TRACE(std::string("1/") + std::to_string(1 << shift));
    Capture chromaFirst;
    Capture libjpegScript;
    ASSERT_EQ(decode("prog_420_chroma_first.jpg", shift, chromaFirst), ProgressiveJpeg::Result::Ok);
    ASSERT_EQ(decode("prog_full_420.jpg", shift, libjpegScript), ProgressiveJpeg::Result::Ok);
    ASSERT_FALSE(chromaFirst.image.px.empty());
    EXPECT_TRUE(chromaFirst.image.px == libjpegScript.image.px);
  }
}

struct SeeksFailFrom {
  explicit SeeksFailFrom(const long offset) { FsFile::failSeeksFrom = offset; }
  ~SeeksFailFrom() { FsFile::failSeeksFrom = -1; }
  SeeksFailFrom(const SeeksFailFrom&) = delete;
  SeeksFailFrom& operator=(const SeeksFailFrom&) = delete;
};

// A seek at or past the end of the file fails on the card (SdFat's seekSet refuses a position past
// the size; the stub fails at the size too): that is the end of the data, which the bit reader
// pads like libjpeg, not the card's error. A file cut inside its first scan makes the index and
// the scan's bit reader both run into its end; with those seeks failing it decodes exactly as when
// they succeed and read nothing.
TEST(ProgressiveJpeg, ASeekAtOrPastTheEndIsTheEndOfTheData) {
  const std::vector<uint8_t> whole = readBytes(fixture("prog_full_420.jpg"));
  const std::vector<ScanSpan> scans = scansOf(whole);
  ASSERT_FALSE(scans.empty());
  const size_t cutAt = (scans[0].dataStart + scans[0].dataEnd) / 2;
  const std::string path =
      writeTemp("cut_in_first_scan.jpg", std::vector<uint8_t>(whole.begin(), whole.begin() + cutAt));
  for (const int shift : {0, 3}) {
    for (const bool windows : {false, true}) {
      SCOPED_TRACE(std::string("1/") + std::to_string(1 << shift) + (windows ? ", read windows" : ", shared buffer"));
      std::vector<uint8_t> readWindows(ProgressiveJpeg::scanWindowBytes());
      const auto run = [&](Capture& capture) {
        FsFile file;
        EXPECT_TRUE(file.openForRead(path));
        ProgressiveJpeg::DecodeOptions options;
        options.scaleShift = static_cast<uint8_t>(shift);
        if (windows) {
          options.readWindows = readWindows.data();
          options.readWindowsSize = readWindows.size();
        }
        const auto result = ProgressiveJpeg::decode(file, options, Capture::accept, &capture);
        file.close();
        return result;
      };
      Capture readsNothing;
      const auto expected = run(readsNothing);  // stdio: those seeks succeed, the reads after them return 0
      Capture failing;
      ProgressiveJpeg::Result result;
      size_t atOrPastTheEnd = 0;
      {
        const SeekLog log;
        const SeeksFailFrom end(static_cast<long>(cutAt));
        result = run(failing);
        for (const size_t offset : log.offsets) atOrPastTheEnd += offset >= cutAt;
      }
      EXPECT_GT(atOrPastTheEnd, 0u) << "the decode sought the end of the file";
      EXPECT_NE(result, ProgressiveJpeg::Result::IoError) << ProgressiveJpeg::resultName(result);
      EXPECT_EQ(result, expected) << ProgressiveJpeg::resultName(result);
      EXPECT_FALSE(failing.image.px.empty());
      EXPECT_TRUE(failing.image.px == readsNothing.image.px);
    }
  }
  std::remove(path.c_str());
}

// Smaller output keeps fewer coefficients per block: the working set has to shrink with it.
TEST(ProgressiveJpeg, WorkspaceShrinksWithScale) {
  ProgressiveJpeg::ImageInfo info;
  info.width = 1210;
  info.height = 1327;
  info.componentCount = 3;
  const size_t full = ProgressiveJpeg::workspaceBytes(info, 0);
  const size_t half = ProgressiveJpeg::workspaceBytes(info, 1);
  const size_t eighth = ProgressiveJpeg::workspaceBytes(info, 3);
  EXPECT_GT(full, half);
  EXPECT_GT(half, eighth);
  EXPECT_LT(half, 20u * 1024) << "the Strange Pictures diagrams decode at 1/2; this is their budget";
}

// At 1/8 a block is its DC level, so the session holds only what the DC scans need: the decode the
// converters fall back to when the heap is short costs what a DC-only preview decoder costs
// (about 2 KB of state plus a row of blocks), not the 13-16 KB of a full session. Host sizes are
// 64-bit; the C3's are smaller.
TEST(ProgressiveJpeg, AnEighthNeedsNoMoreThanTheDcScans) {
  ProgressiveJpeg::ImageInfo info;
  info.width = 1200;
  info.height = 1600;
  info.componentCount = 3;
  info.maxHorizontal = 2;
  info.maxVertical = 2;
  const size_t eighth = ProgressiveJpeg::workspaceBytes(info, 3);
  EXPECT_LT(eighth, 4u * 1024);
  EXPECT_LT(eighth * 4, ProgressiveJpeg::workspaceBytes(info, 2));
}

}  // namespace
