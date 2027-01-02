// Display simulator (Witch Reader #1067): a page with a picture in Dark Mode, against the same page in normal polarity.
//
// In Dark Mode the picture is drawn inverted into the frame (GfxRenderer::keepsImagePolarity), so the glass shows it as
// it is, and where the panel can (HalDisplay::graysPicturesWhileInverted) its gray pass goes over the dark page with
// the planes of the picture alone (PageGrayPass::drawPlane). This runs the page both ways on two devices and compares:
// the picture's black and white, its gray pixels and every byte the pass sends for them are the same, and the page
// around it is the exact inverse with nothing on a gray tone. A panel that cannot keeps the picture in black and white.
// Two turns by FAST, a HALF and the switch of polarity follow on both, under the checker's rules (README). The page in
// normal polarity is a case of its own, `picture`: the walks' pages have text only, whose grays all lie on ink, and a
// picture's lie on white dots of its dither as well.
//
// No operation of Ops.h draws a picture, so the two are not sequences of operations.
#pragma once
#include "Sim.h"

namespace sim {

struct PictureCase {
  bool failed = false;
  int hard = 0, soft = 0;  // the checker's violations
  std::string first;       // the first hard one, or what differs between the two; "-": none
  std::string what;        // what became of the picture
};
struct PictureCases {
  PictureCase picture, darkPicture;
};

namespace darkpicture {

using Write = freeink::EpdBus::Write;

// The picture's box: whole bytes and rows, in the middle of the frame, so a controller that scans mirrored maps it onto
// itself and a plane on the wire can be compared in it without undoing the scan.
struct Box {
  int xb0, xb1, y0, y1;
  bool has(size_t i, int wb) const {
    const int y = int(i / wb), xb = int(i % wb);
    return xb >= xb0 && xb < xb1 && y >= y0 && y < y1;
  }
};

struct Shot {
  bool gray = false;
  Box box{};
  int wb = 0;
  Bytes frame, glass, tones;
  std::vector<Write> sent;  // by the gray pass, up to its refresh
  int leftByFast = 0;
  std::vector<Violation> violations;
};

// The page with its picture: four tones at random, a gray one dithered in the base as the reader's 1-bit cache has it.
// GRAYSCALE_LSB marks the dark gray and GRAYSCALE_MSB both (DirectPixelWriter), in either polarity.
inline Shot shoot(const BoardFactory& make, App app, bool dark, bool trace) {
  Shot out;
  auto board = make();
  board->prepare();
  Sim s(*board, app);
  s.trace = trace;
  if (trace) std::printf("    -- %s\n", dark ? "Dark Mode" : "normal polarity");
  out.wb = s.WB;
  out.box = {s.WB / 4, s.WB - s.WB / 4, s.H / 4, s.H - s.H / 4};
  if (dark) s.halSetInverted(true);
  s.draw(s.page(1));
  s.displayBuffer(Mode::Half);
  s.draw(s.page(2));
  s.displayBuffer(Mode::Fast);

  Bytes lsb(s.N, 0x00), msb(s.N, 0x00);
  out.frame = s.page(3);
  std::mt19937 rng(21362974);
  for (size_t i = 0; i < s.N; ++i) {
    if (!out.box.has(i, s.WB)) continue;
    uint8_t white = 0;
    for (uint8_t bit = 0x80; bit; bit = uint8_t(bit >> 1)) {
      const unsigned tone = rng() % 4;  // 0 black, 1 dark gray, 2 light gray, 3 white
      if (tone == 3 || ((tone == 1 || tone == 2) && (rng() & 1))) white |= bit;
      if (tone == 1) lsb[i] |= bit;
      if (tone == 1 || tone == 2) msb[i] |= bit;
    }
    out.frame[i] = dark ? uint8_t(~white) : white;
  }
  ++s.step;
  s.draw(out.frame);
  s.triggerAsync(Mode::Fast, "page with a picture");
  s.finishAsync();
  out.gray = s.grayOverlaySupported();
  if (out.gray) s.grayPassWith(lsb, msb, 0, &out.sent);
  out.glass = s.m.glass;
  out.tones = s.m.grayMask;

  const auto turn = [&s](unsigned seed, Mode mode) {
    ++s.step;
    s.draw(s.page(seed));
    s.triggerAsync(mode, "turn after the picture");
    s.finishAsync();
  };
  turn(4, Mode::Fast);
  out.leftByFast = countBits(s.m.grayMask);
  turn(5, Mode::Fast);
  turn(6, Mode::Half);
  ++s.step;
  s.halSetInverted(!dark);
  s.draw(s.page(7));
  s.displayBuffer(Mode::Half, "the other polarity");
  turn(8, Mode::Fast);
  out.violations = s.violations;
  return out;
}

// Differing bits in the picture (`inside`) or around it.
inline int differ(const Bytes& a, const Bytes& b, const Box& box, int wb, bool inside) {
  int n = 0;
  for (size_t i = 0; i < a.size() && i < b.size(); ++i)
    if (box.has(i, wb) == inside) n += popcount8(uint8_t(a[i] ^ b[i]));
  return n;
}

// What the gray pass sent: the same commands with the same bytes, but for a full plane, which has to agree in the
// picture only (a driver may compose the page's old frame into it). A plane may carry rows of padding before or after
// the panel's own (the UC8279's 600 gates).
inline bool sentTheSame(const std::vector<Write>& a, const std::vector<Write>& b, const Box& box, int wb, size_t n) {
  if (a.size() != b.size()) return false;
  for (size_t w = 0; w < a.size(); ++w) {
    const Bytes &x = a[w].bytes, &y = b[w].bytes;
    if (a[w].command != b[w].command || x.size() != y.size()) return false;
    if (x == y) continue;
    if (x.size() < n) return false;
    const auto agreesFrom = [&](size_t off) {
      return differ(Bytes(x.begin() + off, x.begin() + off + n), Bytes(y.begin() + off, y.begin() + off + n), box, wb,
                    true) == 0;
    };
    if (!agreesFrom(0) && !agreesFrom(x.size() - n)) return false;
  }
  return true;
}

}  // namespace darkpicture

inline PictureCases pictureCases(const BoardFactory& make, App app, bool trace) {
  using namespace darkpicture;
  const Shot light = shoot(make, app, false, trace), dark = shoot(make, app, true, trace);
  PictureCases out;
  const auto fail = [](PictureCase& c, const std::string& text, int pixels) {
    if (pixels == 0) return;
    if (!c.failed) c.first = text + " " + std::to_string(pixels) + " px";
    c.failed = true;
  };
  for (const bool isDark : {false, true}) {
    const Shot& shot = isDark ? dark : light;
    PictureCase& c = isDark ? out.darkPicture : out.picture;
    c.first = "-";
    for (const auto& v : shot.violations) {
      if (v.kind == Violation::Kind::GrayLeft) {
        ++c.soft;
      } else {
        ++c.hard;
        fail(c, std::string(name(v.kind)) + " (" + v.where + ")", v.pixels);
      }
    }
    char buf[120];
    std::snprintf(buf, sizeof buf, "%s, %d px on a tone, %d after the next FAST",
                  shot.gray ? "gray" : "black and white", countBits(shot.tones), shot.leftByFast);
    c.what = buf;
  }
  PictureCase& c = out.darkPicture;
  const Box& box = dark.box;
  const Bytes none(dark.tones.size(), 0x00);
  // A picture that stays black and white is the light page's before its gray: under a tone the glass bit says nothing
  // that holds for every panel (the T5S3's models give the nearer rail).
  fail(c, "the picture's black and white differs",
       differ(dark.gray ? light.glass : light.frame, dark.glass, box, dark.wb, true));
  fail(c, "the page around it is not the inverse", differ(dark.glass, inverted(dark.frame), box, dark.wb, false));
  fail(c, "a tone on the page around it", differ(dark.tones, none, box, dark.wb, false));
  fail(c, "the picture's tones differ", differ(dark.gray ? light.tones : none, dark.tones, box, dark.wb, true));
  if (dark.gray && !sentTheSame(light.sent, dark.sent, box, dark.wb, dark.glass.size()))
    fail(c, "what the gray pass sent for the picture differs", countBits(dark.tones));
  return out;
}

}  // namespace sim
