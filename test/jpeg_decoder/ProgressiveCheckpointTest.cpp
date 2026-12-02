// A resumed checkpoint of a progressive decode (lib/ProgressiveJpeg; image decoder review 2026-11-30, S4).
//
// A checkpoint is the decode session's raw bytes, read back over a fresh session: a damaged one, or one a
// layout change left the same size, can hold any value in any field. This file compiles ProgressiveJpeg.cpp
// itself, so it can name the session's fields. It breaks one field at a time in a real checkpoint and
// requires the resume to refuse it; and it flips every byte of a session in turn and requires the decode to
// stay inside its workspace and emit only rows of the picture. Built with AddressSanitizer and UBSan where
// the toolchain has them (CMakeLists.txt).
#include <gtest/gtest.h>
#include <unistd.h>

#include <algorithm>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "HalStorage.h"         // FsFile (stdio-backed shim)
#include "ProgressiveJpeg.cpp"  // the session's layout is private to this file

#ifndef FIXTURE_DIR
#define FIXTURE_DIR "."
#endif

namespace {

namespace PJ = ProgressiveJpeg;

std::string fixture(const std::string& name) { return std::string(FIXTURE_DIR) + "/" + name; }

std::string tempPath(const std::string& name) {
  const auto dir = std::filesystem::temp_directory_path() / ("pjpeg_ckpt_" + std::to_string(getpid()));
  std::filesystem::create_directories(dir);
  return (dir / name).string();
}

// The rows a decode emits, and whether every call stayed inside the picture.
struct Rows {
  uint16_t width = 0;
  uint16_t height = 0;  // the picture's output height
  uint32_t next = 0;    // the row the next call must start at
  bool sane = true;
  std::vector<uint8_t> px;

  static bool accept(void* user, const uint16_t y, const uint8_t* gray, const uint16_t width, const uint16_t rows,
                     const uint16_t stride) {
    auto& r = *static_cast<Rows*>(user);
    if (width != r.width || stride < width || rows == 0 || rows > 8 || y != r.next || y + rows > r.height) {
      r.sane = false;
      return false;
    }
    for (uint16_t i = 0; i < rows; ++i) r.px.insert(r.px.end(), gray + i * stride, gray + i * stride + width);
    r.next = y + rows;
    return true;
  }
};

struct ResumeRun {
  PJ::Result resumed = PJ::Result::InvalidData;
  PJ::Result finished = PJ::Result::InvalidData;
  Rows rows;
};

PJ::ImageInfo probeFixture(const char* jpg) {
  FsFile file;
  EXPECT_TRUE(file.openForRead(fixture(jpg)));
  PJ::ImageInfo info;
  EXPECT_EQ(PJ::probe(file, info), PJ::Result::Ok);
  file.close();
  return info;
}

Rows rowsFor(const char* jpg, const int shift) {
  const PJ::ImageInfo info = probeFixture(jpg);
  Rows r;
  r.width = static_cast<uint16_t>(info.width >> shift);
  r.height = static_cast<uint16_t>(info.height >> shift);
  return r;
}

// The whole picture, decoded in one go.
std::vector<uint8_t> oneShot(const char* jpg, const int shift) {
  Rows rows = rowsFor(jpg, shift);
  FsFile file;
  EXPECT_TRUE(file.openForRead(fixture(jpg)));
  PJ::DecodeOptions options;
  options.scaleShift = static_cast<uint8_t>(shift);
  EXPECT_EQ(PJ::decode(file, options, Rows::accept, &rows), PJ::Result::Ok);
  file.close();
  return rows.px;
}

// Where a checkpoint is taken: after `indexSteps` one-unit steps of the index pass, or once `bands` bands are done.
struct Stop {
  int indexSteps = 0;
  int bands = 0;  // < 0: that many bands before the last
};

// A checkpoint of `jpg` at `shift`, taken at `stop`, and the rows emitted before it.
std::vector<uint8_t> takeCheckpoint(const char* jpg, const int shift, const Stop stop, Rows* before = nullptr) {
  const std::string path = tempPath("take.ckpt");
  Rows rows = rowsFor(jpg, shift);
  {
    FsFile file;
    EXPECT_TRUE(file.openForRead(fixture(jpg)));
    PJ::DecodeOptions options;
    options.scaleShift = static_cast<uint8_t>(shift);
    PJ::Decoder d;
    EXPECT_EQ(d.begin(file, options, Rows::accept, &rows), PJ::Result::Ok);
    if (stop.indexSteps > 0) {
      for (int i = 0; i < stop.indexSteps; ++i) EXPECT_EQ(d.step(1), PJ::Result::Pending);
      EXPECT_TRUE(d.indexing()) << "the index pass is over: no mid-index checkpoint";
    } else {
      while (d.indexing() || d.bandsDone() < (stop.bands < 0 ? d.bandCount() + stop.bands : stop.bands)) {
        EXPECT_EQ(d.step(1), PJ::Result::Pending);
      }
      EXPECT_LT(d.bandsDone(), d.bandCount()) << "the decode is over: no checkpoint between bands";
    }
    FsFile out;
    EXPECT_TRUE(out.openForWrite(path));
    EXPECT_TRUE(d.writeCheckpoint(out));
    out.close();
    d.end();
    file.close();
  }
  if (before) *before = rows;
  std::vector<uint8_t> bytes(std::filesystem::file_size(path));
  FILE* f = fopen(path.c_str(), "rb");
  EXPECT_EQ(fread(bytes.data(), 1, bytes.size(), f), bytes.size());
  fclose(f);
  std::remove(path.c_str());
  return bytes;
}

void writeFile(const std::string& path, const std::vector<uint8_t>& bytes) {
  FILE* f = fopen(path.c_str(), "wb");
  ASSERT_NE(f, nullptr);
  EXPECT_EQ(fwrite(bytes.data(), 1, bytes.size(), f), bytes.size());
  fclose(f);
}

// Resumes from the checkpoint at `in`'s position in a workspace of exactly the size the decode asks for (an
// overrun reaches the sanitizer's redzone), and on success runs the decode on: to its end, or until it has
// decoded `bands` bands past where it resumed. `rows` continues where it stood.
ResumeRun resumeAndRun(const char* jpg, const int shift, FsFile& in, const Rows& rows, const PJ::ImageInfo& info,
                       const int bands = INT_MAX) {
  ResumeRun run;
  run.rows = rows;
  std::vector<uint8_t> workspace(PJ::workspaceBytes(info, static_cast<uint8_t>(shift)));
  FsFile file;
  EXPECT_TRUE(file.openForRead(fixture(jpg)));
  PJ::DecodeOptions options;
  options.scaleShift = static_cast<uint8_t>(shift);
  options.workspace = workspace.data();
  options.workspaceSize = workspace.size();
  PJ::Decoder d;
  run.resumed = d.resume(file, options, Rows::accept, &run.rows, in);
  if (run.resumed == PJ::Result::Ok) {
    const int stopAt = d.bandsDone() + std::min<int>(bands, d.bandCount());
    do {
      run.finished = d.step(1);
    } while (run.finished == PJ::Result::Pending && (d.indexing() || d.bandsDone() < stopAt));
  }
  d.end();
  file.close();
  return run;
}

ResumeRun resumeAndRun(const char* jpg, const int shift, const std::vector<uint8_t>& bytes, const Rows& rows) {
  const std::string path = tempPath("resume.ckpt");
  writeFile(path, bytes);
  FsFile in;
  EXPECT_TRUE(in.openForRead(path));
  const ResumeRun run = resumeAndRun(jpg, shift, in, rows, probeFixture(jpg));
  in.close();
  std::remove(path.c_str());
  return run;
}

// `bytes` with its session changed by `edit`.
template <class C>
std::vector<uint8_t> edited(std::vector<uint8_t> bytes, const std::function<void(PJ::Session<C>&)>& edit) {
  EXPECT_EQ(bytes.size(), sizeof(PJ::CheckpointHeader) + sizeof(PJ::Session<C>));
  PJ::Session<C> ss;
  memcpy(&ss, bytes.data() + sizeof(PJ::CheckpointHeader), sizeof(ss));
  edit(ss);
  memcpy(bytes.data() + sizeof(PJ::CheckpointHeader), &ss, sizeof(ss));
  return bytes;
}

template <class C>
PJ::Session<C> sessionOf(const std::vector<uint8_t>& bytes) {
  PJ::Session<C> ss;
  memcpy(&ss, bytes.data() + sizeof(PJ::CheckpointHeader), sizeof(ss));
  return ss;
}

// The index of the first recorded scan matching `pred`, or -1.
template <class C>
int scanWhere(const PJ::Session<C>& ss, const std::function<bool(const PJ::Scan&)>& pred) {
  for (int s = 0; s < ss.st.scanCount; ++s) {
    if (pred(ss.st.scans[s])) return s;
  }
  return -1;
}

}  // namespace

// prog_full_420.jpg at 1/1, parked between bands: three components at 2x2/1x1, interleaved DC scans,
// spectral-selection and refinement AC scans. Each case breaks one field the band loop addresses memory
// with; every one must be refused.
TEST(ProgressiveCheckpoint, RefusesASessionWithAFieldOutOfRange) {
  constexpr const char* JPG = "prog_full_420.jpg";
  using Full = PJ::Session<PJ::FullCaps>;
  Rows before;
  const std::vector<uint8_t> good = takeCheckpoint(JPG, 0, Stop{0, 3}, &before);
  const Full ss = sessionOf<PJ::FullCaps>(good);
  ASSERT_EQ(ss.phase, PJ::Phase::Bands);
  ASSERT_GT(ss.nextBand, 0);
  ASSERT_EQ(ss.st.compCount, 3);
  const int dcFirst = scanWhere(ss, [](const PJ::Scan& s) { return s.ss == 0 && s.ah == 0; });
  const int interleaved = scanWhere(ss, [](const PJ::Scan& s) { return s.compCount > 1; });
  const int ac = scanWhere(ss, [](const PJ::Scan& s) { return s.ss > 0; });
  ASSERT_GE(dcFirst, 0);
  ASSERT_GE(interleaved, 0);
  ASSERT_GE(ac, 0);

  const ResumeRun control = resumeAndRun(JPG, 0, good, before);
  ASSERT_EQ(control.resumed, PJ::Result::Ok);
  ASSERT_EQ(control.finished, PJ::Result::Ok);
  EXPECT_TRUE(control.rows.sane);
  EXPECT_TRUE(control.rows.px == oneShot(JPG, 0));

  struct Case {
    const char* what;
    std::function<void(Full&)> edit;
  };
  const Case cases[] = {
      {"component count", [](Full& s) { s.st.compCount = 5; }},
      {"component count against the image", [](Full& s) { s.st.compCount = 2; }},
      {"widest sampling", [](Full& s) { s.st.maxH = 3; }},
      {"a component's sampling past the widest", [](Full& s) { s.st.comps[1].h = 3; }},
      {"a component's quantizer", [](Full& s) { s.st.comps[0].quantizer = 4; }},
      {"width", [](Full& s) { s.st.width = 1; }},
      {"scan count", [](Full& s) { s.st.scanCount = PJ::FullCaps::kScans + 1; }},
      {"a scan's component count", [interleaved](Full& s) { s.st.scans[interleaved].compCount = 5; }},
      {"a scan with no component", [dcFirst](Full& s) { s.st.scans[dcFirst].compCount = 0; }},
      {"a scan's component", [interleaved](Full& s) { s.st.scans[interleaved].comp[1] = 3; }},
      {"a scan naming a component twice", [interleaved](Full& s) { s.st.scans[interleaved].comp[1] = 0; }},
      {"a lone scan not of luma", [ac](Full& s) { s.st.scans[ac].comp[0] = 1; }},
      {"a DC table", [dcFirst](Full& s) { s.st.scans[dcFirst].dcTable[0] = PJ::FullCaps::kTables; }},
      {"an AC table", [ac](Full& s) { s.st.scans[ac].acTable = PJ::FullCaps::kTables; }},
      {"spectral end", [ac](Full& s) { s.st.scans[ac].se = 64; }},
      {"spectral start after its end", [ac](Full& s) { s.st.scans[ac].ss = s.st.scans[ac].se + 1; }},
      {"an interleaved AC scan",
       [interleaved](Full& s) { s.st.scans[interleaved].se = s.st.scans[interleaved].ss = 1; }},
      {"successive approximation", [ac](Full& s) { s.st.scans[ac].al = 14; }},
      {"a cursor's bit count", [](Full& s) { s.st.cursors[0].bitCount = 33; }},
      {"tables in use", [](Full& s) { s.st.poolUsed = PJ::FullCaps::kTables + 1; }},
      {"lookaheads in use", [](Full& s) { s.st.lookaheadsUsed = PJ::FullCaps::kLookaheads + 1; }},
      {"a current table", [](Full& s) { s.st.current[1][0] = PJ::FullCaps::kTables; }},
      {"a table's symbol count", [](Full& s) { s.st.pool[0].symbolCount = PJ::FullCaps::kSymbols + 1; }},
      {"a table's codes past its symbols",
       [](Full& s) {
         s.st.pool[0].firstSymbol[16] = static_cast<uint16_t>(s.st.pool[0].symbolCount);
         s.st.pool[0].count[16] = 1;
       }},
      {"a lookahead entry's length", [](Full& s) { s.st.lookaheads[0].entry[0] = 9 << 8; }},
      {"band rows", [](Full& s) { s.g.bandBlockRows = 3; }},
      {"luma columns", [](Full& s) { ++s.g.lumaCols; }},
      {"MCU columns", [](Full& s) { ++s.g.mcuCols; }},
      {"coefficients kept", [](Full& s) { s.g.kept = 1; }},
      {"coefficient offset", [](Full& s) { s.layout.coefOffset += 8; }},
      {"widest sampling the image declares", [](Full& s) { s.info.maxHorizontal = 1; }},
      {"phase", [](Full& s) { s.phase = static_cast<PJ::Phase>(7); }},
      {"a band past the last", [](Full& s) { s.nextBand = static_cast<uint16_t>(s.g.bandCount + 1); }},
      {"bands done while indexing", [](Full& s) { s.phase = PJ::Phase::Index; }},
  };
  for (const Case& c : cases) {
    SCOPED_TRACE(c.what);
    const ResumeRun run = resumeAndRun(JPG, 0, edited<PJ::FullCaps>(good, c.edit), before);
    EXPECT_EQ(run.resumed, PJ::Result::InvalidData);
  }
}

// The 1/8 session keeps the DC scans alone (DcCaps): an AC scan in one, or more scans than it holds, is
// refused too.
TEST(ProgressiveCheckpoint, RefusesADcSessionWithAFieldOutOfRange) {
  constexpr const char* JPG = "prog_full_420.jpg";
  using Dc = PJ::Session<PJ::DcCaps>;
  Rows before;
  const std::vector<uint8_t> good = takeCheckpoint(JPG, 3, Stop{0, 2}, &before);
  const Dc ss = sessionOf<PJ::DcCaps>(good);
  ASSERT_EQ(ss.phase, PJ::Phase::Bands);
  const ResumeRun control = resumeAndRun(JPG, 3, good, before);
  ASSERT_EQ(control.resumed, PJ::Result::Ok);
  ASSERT_EQ(control.finished, PJ::Result::Ok);
  EXPECT_TRUE(control.rows.px == oneShot(JPG, 3));

  for (const auto& [what, edit] : std::initializer_list<std::pair<const char*, std::function<void(Dc&)>>>{
           {"an AC scan", [](Dc& s) { s.st.scans[0].ss = s.st.scans[0].se = 1; }},
           {"scan count", [](Dc& s) { s.st.scanCount = PJ::DcCaps::kScans + 1; }},
           {"a DC table", [](Dc& s) { s.st.scans[0].dcTable[0] = PJ::DcCaps::kTables; }},
       }) {
    SCOPED_TRACE(what);
    EXPECT_EQ(resumeAndRun(JPG, 3, edited<PJ::DcCaps>(good, edit), before).resumed, PJ::Result::InvalidData);
  }
}

// The IDCT basis and which coefficients a block keeps follow from the output scale alone: a resume builds
// them again rather than taking the checkpoint's.
TEST(ProgressiveCheckpoint, BuildsTheBasisAgainOnResume) {
  constexpr const char* JPG = "prog_full_gray.jpg";
  Rows before;
  const std::vector<uint8_t> good = takeCheckpoint(JPG, 1, Stop{0, 3}, &before);
  const auto scribbled = edited<PJ::FullCaps>(good, [](PJ::Session<PJ::FullCaps>& s) {
    memset(s.st.keptIndex, 0x7F, sizeof(s.st.keptIndex));
    memset(s.st.basis, 0x7F, sizeof(s.st.basis));
  });
  const ResumeRun run = resumeAndRun(JPG, 1, scribbled, before);
  ASSERT_EQ(run.resumed, PJ::Result::Ok);
  ASSERT_EQ(run.finished, PJ::Result::Ok);
  EXPECT_TRUE(run.rows.px == oneShot(JPG, 1));
}

// The session bytes the sweep below flips: every byte of the counts, indices, cursors, geometry and table
// shapes, and every 16th of the bulk arrays -- Huffman symbols, lookahead entries, quantizers, the input
// buffer, the IDCT basis -- where one byte is another of the same kind.
template <class C>
std::vector<size_t> sweptOffsets(const PJ::Session<C>& ss) {
  const auto* base = reinterpret_cast<const uint8_t*>(&ss);
  std::vector<std::pair<size_t, size_t>> bulk;
  const auto add = [&](const void* p, const size_t n) {
    const auto at = static_cast<size_t>(static_cast<const uint8_t*>(p) - base);
    bulk.emplace_back(at, at + n);
  };
  for (const auto& table : ss.st.pool) add(table.symbols, sizeof(table.symbols));
  for (const auto& la : ss.st.lookaheads) add(la.entry, sizeof(la.entry));
  add(ss.st.quant, sizeof(ss.st.quant));
  add(ss.st.source.buffer, sizeof(ss.st.source.buffer));
  add(ss.st.basis, sizeof(ss.st.basis));
  add(ss.st.keptIndex, sizeof(ss.st.keptIndex));
  std::vector<size_t> offsets;
  for (size_t i = 0; i < sizeof(ss); ++i) {
    bool skip = false;
    for (const auto& [from, to] : bulk) {
      if (i >= from && i < to) skip = (i - from) % 16 != 0;
    }
    if (!skip) offsets.push_back(i);
  }
  return offsets;
}

// A session's bytes flipped one at a time: the resume either refuses it or decodes rows of the picture, in
// order, inside the workspace. Checkpoints taken mid index pass and between bands, of a full session and of
// a DC one. The flipped checkpoints go to the card 128 to a file: on Windows the first open of a file just
// written costs 14 ms, which one file each made minutes.
template <class C>
void sweep(const char* jpg, const int shift, const Stop stop) {
  Rows before;
  const std::vector<uint8_t> good = takeCheckpoint(jpg, shift, stop, &before);
  ASSERT_EQ(good.size(), sizeof(PJ::CheckpointHeader) + sizeof(PJ::Session<C>));
  const std::vector<size_t> offsets = sweptOffsets(sessionOf<C>(good));
  const PJ::ImageInfo info = probeFixture(jpg);
  const std::string path = tempPath("sweep.ckpt");
  constexpr size_t BATCH = 128;
  int refused = 0;
  int resumed = 0;
  for (size_t first = 0; first < offsets.size(); first += BATCH) {
    const size_t count = std::min(BATCH, offsets.size() - first);
    std::vector<uint8_t> batch;
    batch.reserve(count * good.size());
    for (size_t k = 0; k < count; ++k) {
      batch.insert(batch.end(), good.begin(), good.end());
      batch[k * good.size() + sizeof(PJ::CheckpointHeader) + offsets[first + k]] ^= 0xFF;
    }
    writeFile(path, batch);
    FsFile in;
    ASSERT_TRUE(in.openForRead(path));
    for (size_t k = 0; k < count; ++k) {
      ASSERT_TRUE(in.seek(k * good.size()));
      // Two bands show what a damaged session does: every band runs every scan.
      const ResumeRun run = resumeAndRun(jpg, shift, in, before, info, 2);
      if (run.resumed != PJ::Result::Ok) {
        ++refused;
        continue;
      }
      ++resumed;
      ASSERT_TRUE(run.rows.sane) << "session byte " << offsets[first + k]
                                 << " flipped: a row outside the picture or out of order";
    }
    in.close();
  }
  std::remove(path.c_str());
  EXPECT_GT(refused, 0);
  EXPECT_GT(resumed, 0);
}

TEST(ProgressiveCheckpoint, NoByteOfASessionLeadsOutsideThePicture) {
  {
    SCOPED_TRACE("prog_full_gray.jpg at 1/2, mid index");
    sweep<PJ::FullCaps>("prog_full_gray.jpg", 1, Stop{1, 0});
  }
  // Between bands, one before the last.
  {
    SCOPED_TRACE("prog_full_444_rst.jpg at 1/2, between bands");
    sweep<PJ::FullCaps>("prog_full_444_rst.jpg", 1, Stop{0, -1});
  }
  {
    SCOPED_TRACE("prog_full_420.jpg at 1/8 (a DC session), between bands");
    sweep<PJ::DcCaps>("prog_full_420.jpg", 3, Stop{0, -1});
  }
}
