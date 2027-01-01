// Outlines with more points than the scratch block holds, which the engine streams from the font instead
// (TtfOutlineStream.h). A block planned to hold none streams every glyph, so the stream is checked against the held
// outlines over whole fonts, and against FreeType for outlines the block never holds.
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "CffBuilder.h"
#include "FreeTypeReference.h"
#include "TtfBuilder.h"
#include "TtfRasterizer.h"
#include "TtfTestUtil.h"

using namespace ttf;
using namespace ttf_test;

namespace {

// Every step the engine takes after load(), in its order.
struct Steps {
  const char* name;
  bool bold;
  bool fit;
  bool slant;
  uint8_t weight = 0;
  bool kept = false;  // the weight leaves the advance as it is

  Strength strength(const uint32_t ppem) const { return drawnStrength(ppem, bold, weight, kept); }
};
constexpr Steps kSteps[] = {{"plain", false, false, false},
                            {"bold", true, false, false},
                            {"slanted", false, false, true},
                            {"bold slanted", true, false, true},
                            {"fitted", false, true, false},
                            {"bold fitted", true, true, false},
                            {"fitted slanted", false, true, true},
                            {"heavier", false, true, false, 1},
                            {"heavier in place", false, true, false, 3, true},
                            {"bold heavier slanted in place", true, true, true, 2, true}};

StemFitReferences referencesOf(Rasterizer& rasterizer, FontBytes& bytes, const Face& face, const uint32_t ppem,
                               const Strength& strength) {
  FitScript script = FitScript::Default;
  EXPECT_TRUE(shapedScriptOf(bytes, face, &script));
  StemFitReferences references = stemFitLines(face, ppem, strength.y);
  if (script != FitScript::Default) {
    EXPECT_EQ(Status::Ok, rasterizer.measureScript(bytes, face, ppem, strength, script, &references));
    return references;
  }
  EpdGlyph metrics{};
  Status status = rasterizer.load(bytes, face, glyphIndex(bytes, face, 'o'), ppem, &metrics);
  if (status == Status::Ok && strength.any()) status = rasterizer.embolden(strength, &metrics);
  EXPECT_EQ(Status::Ok, rasterizer.measureStemFit(&references));
  return references;
}

bool same(const StemFitReferences& a, const StemFitReferences& b) {
  return a.stdWidth[0] == b.stdWidth[0] && a.stdWidth[1] == b.stdWidth[1] && a.hasXHeight == b.hasXHeight &&
         a.xHeight == b.xHeight && a.xHeightRow == b.xHeightRow && a.hasCapHeight == b.hasCapHeight &&
         a.capHeight == b.capHeight && a.capRow == b.capRow && a.marksFollow == b.marksFollow && a.fits == b.fits;
}

Status draw(Rasterizer& rasterizer, FontBytes& bytes, const Face& face, const uint16_t glyph, const uint32_t ppem,
            const Steps& steps, const StemFitReferences& references, EpdGlyph* metrics) {
  Status status = rasterizer.load(bytes, face, glyph, ppem, metrics);
  const Strength strength = steps.strength(ppem);
  if (status == Status::Ok && strength.any()) status = rasterizer.embolden(strength, metrics);
  if (status == Status::Ok && steps.fit) status = rasterizer.fit(references, !steps.slant, metrics);
  if (status == Status::Ok && steps.slant) status = rasterizer.slant(metrics);
  return status == Status::Ok ? rasterizer.rasterize(rasterizer.output()) : status;
}

ScratchPlan holding(const Face& face, const uint32_t ppem) {
  ScratchPlan plan = planScratch(face, ppem, true, true, true);
  plan.outputBytes = kMaxOutputBytes;
  return plan;
}

ScratchPlan streaming(ScratchPlan plan) {
  plan.heldPoints = 0;
  return plan;
}

std::vector<std::string> allFonts() {
  std::vector<std::string> fonts = bundledTtfs();
  const std::vector<std::string>& cff = cffTestFonts();
  fonts.insert(fonts.end(), cff.begin(), cff.end());
  for (const char* fixture :
       {"NotoSansJP-TrueType.ttf", "NotoSansDevanagari-Book-Regular.ttf", "NotoSansBengali-Book-Regular.ttf",
        "NotoNaskhArabic-Book-Regular.ttf", "NotoSansMyanmar-Book-Regular.ttf", "NotoSansMalayalam-Book-Regular.ttf"}) {
    fonts.emplace_back(fixture);
  }
  return fonts;
}

std::vector<uint8_t> readAny(const std::string& name) {
  return name.find('/') != std::string::npos ? readFont(name) : readFixture(name);
}

class TtfStreamed : public ::testing::TestWithParam<std::string> {};

}  // namespace

TEST_P(TtfStreamed, EveryGlyphIsDrawnAsWhenItIsHeld) {
  const std::vector<uint8_t> data = readAny(GetParam());
  ASSERT_FALSE(data.empty());
  FontBytes bytes(data.data(), static_cast<uint32_t>(data.size()));
  Face face;
  ASSERT_EQ(FaceStatus::Ok, parseFace(bytes, &face));
  // Small print, the body size and the largest size that is fitted; every glyph at each with a third of the steps, and
  // every step at each over the font.
  const uint32_t sizes[] = {ppemFromPoints(8), ppemFromPoints(14), kStemFitMaxPpem26_6};
  uint32_t drawn = 0;
  for (uint32_t size = 0; size < 3; ++size) {
    const uint32_t ppem = sizes[size];
    Rasterizer held;
    Rasterizer stream;
    ASSERT_TRUE(held.allocate(holding(face, ppem)));
    ASSERT_TRUE(stream.allocate(streaming(holding(face, ppem))));
    for (uint32_t s = 0; s < std::size(kSteps); ++s) {
      const Steps& steps = kSteps[s];
      StemFitReferences references;
      if (steps.fit) {
        references = referencesOf(held, bytes, face, ppem, steps.strength(ppem));
        ASSERT_TRUE(same(references, referencesOf(stream, bytes, face, ppem, steps.strength(ppem)))) << steps.name;
      }
      for (uint32_t g = (s + size) % 3; g < face.numGlyphs; g += 3) {
        EpdGlyph want{};
        EpdGlyph got{};
        const auto glyph = static_cast<uint16_t>(g);
        const Status wanted = draw(held, bytes, face, glyph, ppem, steps, references, &want);
        ASSERT_EQ(wanted, draw(stream, bytes, face, glyph, ppem, steps, references, &got))
            << "glyph " << g << " " << steps.name << " @" << ppem;
        if (wanted != Status::Ok) continue;
        ASSERT_TRUE(want.dataLength == 0 || stream.streamed()) << g;
        ASSERT_TRUE(want.width == got.width && want.height == got.height && want.left == got.left &&
                    want.top == got.top && want.advanceX == got.advanceX && want.dataLength == got.dataLength)
            << "glyph " << g << " " << steps.name << " @" << ppem;
        ASSERT_EQ(0, std::memcmp(held.output(), stream.output(), want.dataLength))
            << "glyph " << g << " " << steps.name << " @" << ppem << ", held then streamed:\n"
            << picture(want, held.output()) << "---\n"
            << picture(got, stream.output());
        drawn += want.dataLength > 0;
      }
    }
  }
  EXPECT_GT(drawn, 300u);
}

INSTANTIATE_TEST_SUITE_P(Fonts, TtfStreamed, ::testing::ValuesIn(allFonts()),
                         [](const ::testing::TestParamInfo<std::string>& info) {
                           std::string name = info.param.substr(info.param.find('/') + 1);
                           for (char& c : name) {
                             if (c == '-' || c == '.') c = '_';
                           }
                           return name;
                         });

namespace {

// Glyphs of a built font against FreeType: plain, emboldened (the engine's strength, and FreeType's own on both axes),
// slanted and both, at three sizes.
void expectAsFreeType(const Font& font, const bool expectStreamed) {
  const Bytes data = buildFont(font);
  FontBytes bytes(data.data(), static_cast<uint32_t>(data.size()));
  Face face;
  ASSERT_EQ(FaceStatus::Ok, parseFace(bytes, &face));
  for (const uint32_t points : {8u, 14u, 40u}) {
    const uint32_t ppem = ppemFromPoints(points);
    const FreeTypeReference reference(data, points);
    ASSERT_TRUE(reference.ok());
    ScratchPlan plan = holding(face, ppem);
    if (!expectStreamed) plan = streaming(plan);  // small enough to be held: made to stream
    Rasterizer rasterizer;
    ASSERT_TRUE(rasterizer.allocate(plan));
    const int32_t strength = emboldenStrength(ppem).x;
    for (const Strength& bold : {Strength{}, Strength{strength, 0}, Strength{strength, strength}}) {
      for (const bool slant : {false, true}) {
        for (uint16_t g = 1; g < font.glyphs.size(); ++g) {
          SCOPED_TRACE(testing::Message() << "glyph " << g << " @" << points << " bold " << bold.x << "," << bold.y
                                          << (slant ? " slanted" : ""));
          const ReferenceGlyph expected = reference.glyph(g, false, bold.x, bold.y, slant);
          ASSERT_TRUE(expected.loaded);
          EpdGlyph metrics{};
          Status status = rasterizer.load(bytes, face, g, ppem, &metrics);
          ASSERT_EQ(Status::Ok, status);
          ASSERT_TRUE(rasterizer.streamed());
          if (bold.x != 0) status = rasterizer.embolden(bold, &metrics);
          if (status == Status::Ok && slant) status = rasterizer.slant(&metrics);
          if (status == Status::Ok) status = rasterizer.rasterize(rasterizer.output());
          ASSERT_EQ(Status::Ok, status);
          ASSERT_EQ(expected.width, metrics.width);
          ASSERT_EQ(expected.height, metrics.height);
          EXPECT_EQ(expected.left, metrics.left);
          EXPECT_EQ(expected.top, metrics.top);
          ASSERT_EQ(0, std::memcmp(rasterizer.output(), expected.bitmap.data(), expected.bitmap.size()))
              << "ours then FreeType's:\n"
              << picture(metrics, rasterizer.output()) << "---\n"
              << picture(metrics, expected.bitmap.data());
        }
      }
    }
  }
}

// A closed contour of `count` points round (cx, cy), each `radius` or a little less away, on or off the curve by
// `pattern`. Integer: a diamond walked in even steps, which is all the test needs.
std::vector<Point> ring(const int count, const int cx, const int cy, const int radius, const uint32_t pattern) {
  std::vector<Point> out;
  for (int i = 0; i < count; ++i) {
    const int r = radius - (i * 7 % 5) * 6;
    const int t = i * 4 * 1000 / count;  // 0..3999 round the diamond
    const int side = t / 1000;
    const int along = t % 1000;
    const int dx[] = {1000 - along, -along, along - 1000, along};
    const int dy[] = {along, 1000 - along, -along, along - 1000};
    out.push_back({static_cast<int16_t>(cx + dx[side] * r / 1000), static_cast<int16_t>(cy + dy[side] * r / 1000),
                   ((pattern >> (i % 32)) & 1) != 0});
  }
  return out;
}

}  // namespace

TEST(TtfOutlineStream, OutlinesTheBlockNeverHoldsMatchFreeType) {
  Font font;
  font.glyphs.resize(8);
  font.glyphs[0].contours = {rect(0, 0, 400, 700)};
  font.glyphs[1].contours = {ring(1025, 400, 350, 340, 0xFFFFFFFF)};                              // one over
  font.glyphs[2].contours = {ring(1400, 400, 350, 340, 0x6DB6DB6D)};                              // one long contour
  font.glyphs[3].contours = {ring(900, 400, 350, 340, 0), ring(700, 400, 350, 200, 0x55555555)};  // off the curve all
  for (int y = 0; y < 20; ++y) {  // more contours than a bold pass draws
    for (int x = 0; x < 15; ++x) {
      font.glyphs[4].contours.push_back(rect(static_cast<int16_t>(x * 50), static_cast<int16_t>(y * 40),
                                             static_cast<int16_t>(x * 50 + 30), static_cast<int16_t>(y * 40 + 25)));
    }
  }
  // Compounds over them: moved, scaled, mirrored, turned, nested, with the metrics of a component.
  font.glyphs[2].lsbIsXMin = false;
  font.glyphs[2].lsb = 20;
  font.glyphs[5].components = {{1, 100, -30, {0x2000}}, {2, -40, 80, {0x3000, 0x2000}, 0x0200}};
  font.glyphs[6].components = {{5, 30, 10, {0x3800, 0x0C00, -0x0C00, 0x3800}}, {3, 200, 0, {-0x2000, 0x2000}}};
  font.glyphs[7].components = {{6, 0, 50}, {4, 10, 20, {0x1800}, 0x0200}};
  expectAsFreeType(font, true);
}

TEST(TtfOutlineStream, OddContoursMatchFreeType) {
  // Small contours with every turn the decomposition and the emboldening take: all of it made to stream.
  Font font;
  const std::vector<std::vector<Point>> contours = {
      {{0, 0, false}, {300, 0, true}, {300, 300, false}, {0, 300, true}},            // begins off the curve, ends on it
      {{0, 0, false}, {300, 0, false}, {300, 300, false}, {0, 300, false}},          // never on it
      {{0, 0, false}, {300, 0, false}, {300, 300, true}, {0, 300, false}},           // begins and ends off it
      {{0, 0}, {300, 0}, {150, 300, false}},                                         // ends off it
      {{0, 0}, {300, 300}},                                                          // a line there and back
      {{0, 0}, {0, 0}, {0, 0}, {300, 0}, {300, 300}, {300, 300}, {0, 300}, {0, 0}},  // points in one place ...
      {{0, 0}, {0, 0, false}, {300, 0}, {300, 0, false}, {300, 0, false}, {300, 300}},  // ... on the curve and off
      {{0, 0, false}, {0, 0, false}, {0, 0, false}, {300, 0}, {300, 300}, {0, 0, false}},
      {{0, 0, false}, {300, 0}, {300, 0, false}, {300, 0, false}, {300, 0, false}, {300, 300, false}, {0, 300}},
      {{0, 0}, {300, 0}, {0, 0}, {300, 300}, {0, 0}, {0, 300}},  // back through its first point
      {{0, 0}, {300, 0}, {301, 300}, {299, 0}, {0, 5}},          // a turn of nearly 180 degrees
  };
  font.glyphs.resize(1);
  font.glyphs[0].contours = {rect(0, 0, 400, 700)};
  for (const auto& contour : contours) {
    Glyph alone;
    alone.contours = {contour};
    Glyph beside;  // the same, hollow: inside a square the other way round, with a point and a dot of points beside it
    beside.contours = {rect(-100, -100, 500, 500), contour, {{450, 450}}, {{460, 460}, {460, 460}, {460, 460}}};
    font.glyphs.push_back(alone);
    font.glyphs.push_back(beside);
  }
  expectAsFreeType(font, false);
}

TEST(TtfOutlineStream, MorePointsThanFreeTypeCountsAreUnsupported) {
  Font font;
  font.glyphs.resize(3);
  font.glyphs[0].contours = {rect(0, 0, 400, 700)};
  font.glyphs[1].contours = {ring(30000, 400, 350, 340, 0xFFFFFFFF)};
  font.glyphs[2].components = {{1, 0, 0}, {1, 10, 0}, {1, 20, 0}};
  const Bytes data = buildFont(font);
  FontBytes bytes(data.data(), static_cast<uint32_t>(data.size()));
  Face face;
  ASSERT_EQ(FaceStatus::Ok, parseFace(bytes, &face));
  Rasterizer rasterizer;
  ASSERT_TRUE(rasterizer.allocate(planScratch(face, ppemFromPoints(14))));
  EpdGlyph metrics{};
  EXPECT_EQ(Status::Ok, rasterizer.render(bytes, face, 1, ppemFromPoints(14), &metrics));
  EXPECT_EQ(Status::Unsupported, rasterizer.render(bytes, face, 2, ppemFromPoints(14), &metrics));
}

TEST(TtfOutlineStream, AMaxpThatCountsTooLowRefusesNothing) {
  // FreeType does not trust maxp's counts for an outline either.
  Font font;
  font.glyphs.resize(2);
  font.glyphs[0].contours = {rect(0, 0, 400, 700)};
  font.glyphs[1].contours = {ring(90, 400, 350, 340, 0x77777777), ring(40, 400, 350, 200, 0xFFFFFFFF)};
  Bytes data = buildFont(font);
  const size_t record = findRecord(data, "maxp");
  const size_t maxp =
      static_cast<size_t>(data[record + 8]) << 24 | data[record + 9] << 16 | data[record + 10] << 8 | data[record + 11];
  set16(data, maxp + 6, 4);   // maxPoints
  set16(data, maxp + 8, 1);   // maxContours
  set16(data, maxp + 10, 0);  // ... and the compounds'
  set16(data, maxp + 12, 0);
  FontBytes bytes(data.data(), static_cast<uint32_t>(data.size()));
  Face face;
  ASSERT_EQ(FaceStatus::Ok, parseFace(bytes, &face));
  Rasterizer rasterizer;
  ASSERT_TRUE(rasterizer.allocate(planScratch(face, ppemFromPoints(14))));
  EpdGlyph metrics{};
  ASSERT_EQ(Status::Ok, rasterizer.render(bytes, face, 1, ppemFromPoints(14), &metrics));
  const ReferenceGlyph expected = FreeTypeReference(data, 14).glyph(1);
  ASSERT_EQ(expected.bitmap.size(), metrics.dataLength);
  EXPECT_EQ(0, std::memcmp(expected.bitmap.data(), rasterizer.output(), expected.bitmap.size()));
}

TEST(TtfOutlineStream, TheStepsComeOnceAndInOrder) {
  const std::vector<uint8_t> data = readFont("Inter/Inter-Regular.ttf");
  FontBytes bytes(data.data(), static_cast<uint32_t>(data.size()));
  Face face;
  ASSERT_EQ(FaceStatus::Ok, parseFace(bytes, &face));
  const uint32_t ppem = ppemFromPoints(14);
  Rasterizer rasterizer;
  ASSERT_TRUE(rasterizer.allocate(streaming(holding(face, ppem))));
  const StemFitReferences references = stemFitLines(face, ppem);
  const uint16_t a = glyphIndex(bytes, face, 'a');
  EpdGlyph metrics{};
  ASSERT_EQ(Status::Ok, rasterizer.load(bytes, face, a, ppem, &metrics));
  EXPECT_EQ(Status::Ok, rasterizer.fit(references, true, &metrics));
  EXPECT_EQ(Status::Unsupported, rasterizer.embolden(emboldenStrength(ppem), &metrics));
  ASSERT_EQ(Status::Ok, rasterizer.load(bytes, face, a, ppem, &metrics));
  EXPECT_EQ(Status::Ok, rasterizer.slant(&metrics));
  EXPECT_EQ(Status::Unsupported, rasterizer.fit(references, true, &metrics));
  ASSERT_EQ(Status::Ok, rasterizer.load(bytes, face, a, ppem, &metrics));
  EXPECT_EQ(Status::Ok, rasterizer.slant(&metrics));
  EXPECT_EQ(Status::Unsupported, rasterizer.slant(&metrics));
}

namespace {

// A font on a card whose read number `failing` fails (0: none).
struct Card {
  const std::vector<uint8_t>* data;
  uint32_t reads = 0;
  uint32_t failing = 0;
  FileSource source() {
    return {static_cast<uint32_t>(data->size()),
            [](void* ctx, const uint32_t offset, void* dst, const uint32_t len) {
              Card& card = *static_cast<Card*>(ctx);
              if (++card.reads == card.failing) return false;
              if (offset > card.data->size() || len > card.data->size() - offset) return false;
              std::copy_n(card.data->data() + offset, len, static_cast<uint8_t*>(dst));
              return true;
            },
            this};
  }
};

}  // namespace

TEST(TtfOutlineStream, AReadThatFailsInAnyPassIsTransient) {
  // An outline longer than the eight pages held, so that each pass reads the card again: whichever read fails, the
  // glyph is to be tried again, not marked missing, and the next try draws it.
  Font font;
  font.glyphs.resize(2);
  font.glyphs[0].contours = {rect(0, 0, 400, 700)};
  font.glyphs[1].contours = {ring(1500, 400, 350, 340, 0x6DB6DB6D), ring(900, 400, 350, 200, 0xFFFFFFFF)};
  const Bytes data = buildFont(font);
  FontBytes whole(data.data(), static_cast<uint32_t>(data.size()));
  Face face;
  ASSERT_EQ(FaceStatus::Ok, parseFace(whole, &face));
  const uint32_t ppem = ppemFromPoints(14);
  Rasterizer rasterizer;
  ASSERT_TRUE(rasterizer.allocate(holding(face, ppem)));
  const StemFitReferences references = stemFitLines(face, ppem);
  const Steps& steps = kSteps[5];  // bold and fitted: the most passes
  EpdGlyph want{};
  ASSERT_EQ(Status::Ok, draw(rasterizer, whole, face, 1, ppem, steps, references, &want));
  const std::vector<uint8_t> bitmap(rasterizer.output(), rasterizer.output() + want.dataLength);

  // glyf alone is on the card, past the tables.
  Card card{&data};
  Face onCard = face;
  onCard.glyf = static_cast<uint32_t>(data.size());
  const auto attempt = [&](const uint32_t failing, EpdGlyph* metrics) {
    SdPageCache cache;
    card.reads = 0;
    card.failing = failing;
    const SdRange range{card.source(), onCard.glyf, face.glyf, face.glyfLength, &cache};
    FontBytes bytes(data.data(), static_cast<uint32_t>(data.size()), &range);
    return draw(rasterizer, bytes, onCard, 1, ppem, steps, references, metrics);
  };
  EpdGlyph got{};
  ASSERT_EQ(Status::Ok, attempt(0, &got));
  const uint32_t reads = card.reads;
  EXPECT_GT(reads, 40u);  // every pass read
  for (uint32_t failing = 1; failing <= reads; ++failing) {
    ASSERT_EQ(Status::Transient, attempt(failing, &got)) << failing << " of " << reads;
  }
  ASSERT_EQ(Status::Ok, attempt(0, &got));
  ASSERT_EQ(want.dataLength, got.dataLength);
  EXPECT_EQ(0, std::memcmp(bitmap.data(), rasterizer.output(), bitmap.size()));
}

TEST(TtfOutlineStream, ACffOutlineTheBlockNeverHoldsMatchesFreeType) {
  // 400 curves in one contour, 300 boxes, and a contour that closes on its first point before its end.
  const auto put = [](Bytes& out, std::initializer_list<int32_t> operands, const uint8_t op) {
    putType2Op(out, operands, op);
  };
  Bytes curves;
  put(curves, {100, 100}, 21);
  for (int i = 0; i < 100; ++i) put(curves, {1, 2, 2, 1, 2, 0}, 8);
  for (int i = 0; i < 100; ++i) put(curves, {-1, 2, 1, 1, 0, 2}, 8);
  for (int i = 0; i < 100; ++i) put(curves, {-1, -1, -2, 1, -2, 0}, 8);
  for (int i = 0; i < 100; ++i) put(curves, {0, -2, 0, -2, 0, -2}, 8);
  curves.push_back(14);
  Bytes boxes;
  put(boxes, {10, 10}, 21);
  for (int i = 0; i < 300; ++i) {
    put(boxes, {20, 20, -20}, 6);
    put(boxes, {i % 20 == 19 ? -38 * 19 : 38, i % 20 == 19 ? 20 : -20}, 21);
  }
  boxes.push_back(14);
  Bytes loops;
  put(loops, {50, 50}, 21);
  for (int i = 0; i < 90; ++i) {
    put(loops, {200 + i, 0, 0, 200, -(200 + i), 0, 0, -200}, 5);  // out and back to the first point
    put(loops, {0, 0}, 5);                                        // ... and there once more
  }
  loops.push_back(14);
  CffSpec spec;
  spec.charStrings = {{14}, curves, boxes, loops};
  spec.fds = {cffFontDict("", {})};
  const std::vector<uint8_t> data = buildOtf(spec);
  FontBytes bytes(data.data(), static_cast<uint32_t>(data.size()));
  Face face;
  ASSERT_EQ(FaceStatus::Ok, parseFace(bytes, &face));
  for (const uint32_t points : {8u, 14u, 40u}) {
    const uint32_t ppem = ppemFromPoints(points);
    const FreeTypeReference reference(data, points);
    Rasterizer rasterizer;
    ASSERT_TRUE(rasterizer.allocate(holding(face, ppem)));
    for (const int32_t bold : {0, emboldenStrength(ppem).x}) {
      for (uint16_t g = 1; g <= 3; ++g) {
        SCOPED_TRACE(testing::Message() << "glyph " << g << " @" << points << " bold " << bold);
        const ReferenceGlyph expected = reference.glyph(g, false, bold, 0);
        ASSERT_TRUE(expected.loaded);
        EpdGlyph metrics{};
        ASSERT_EQ(Status::Ok, rasterizer.load(bytes, face, g, ppem, &metrics));
        ASSERT_TRUE(g == 3 || rasterizer.streamed());
        ASSERT_EQ(Status::Ok, bold != 0 ? rasterizer.embolden({bold, 0}, &metrics) : Status::Ok);
        ASSERT_EQ(Status::Ok, rasterizer.rasterize(rasterizer.output()));
        ASSERT_EQ(expected.width, metrics.width);
        ASSERT_EQ(expected.height, metrics.height);
        ASSERT_EQ(0, std::memcmp(rasterizer.output(), expected.bitmap.data(), expected.bitmap.size()))
            << picture(metrics, rasterizer.output()) << "---\n"
            << picture(metrics, expected.bitmap.data());
      }
    }
  }
}
