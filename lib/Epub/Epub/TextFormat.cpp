#include "TextFormat.h"

#include <Memory.h>
#include <TxtScan.h>
#include <TxtToHtml.h>

namespace {

constexpr TextFormat kTxtFormat = {
    .format = BookFormat::Txt,
    .version = 1,
    .makeScan = [](TextScanSink& sink) -> std::unique_ptr<TextScan> { return makeUniqueNoThrow<TxtScan>(sink); },
    .makeWriter = [](const TextSpine& range, const uint8_t formatByte, Print& out) -> std::unique_ptr<TextHtmlWriter> {
      const TxtHtmlOptions options{formatByte != 0 ? TxtShape::Wrapped : TxtShape::Lines, range.state == kTxtTitled};
      return makeUniqueNoThrow<TxtHtmlWriter>(options, out);
    },
};

}  // namespace

const TextFormat* TextFormat::of(const BookFormat format) {
  switch (format) {
    case BookFormat::Txt:
      return &kTxtFormat;
    case BookFormat::Epub:
      break;
  }
  return nullptr;
}
