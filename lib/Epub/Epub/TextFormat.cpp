#include "TextFormat.h"

#include <MdHtmlWriter.h>
#include <MdScan.h>
#include <Memory.h>
#include <TxtScan.h>
#include <TxtToHtml.h>

namespace {

constexpr TextFormat kTxtFormat = {
    .format = BookFormat::Txt,
    .version = 1,
    .hrefFolder = "txt",
    .headingsShareItems = false,
    .makeScan = [](TextScanSink& sink) -> std::unique_ptr<TextScan> { return makeUniqueNoThrow<TxtScan>(sink); },
    .makeWriter = [](const TextSpine& range, const uint8_t formatByte, Print& out) -> std::unique_ptr<TextHtmlWriter> {
      const TxtHtmlOptions options{formatByte != 0 ? TxtShape::Wrapped : TxtShape::Lines, range.state == kTxtTitled};
      return makeUniqueNoThrow<TxtHtmlWriter>(options, out);
    },
};

constexpr TextFormat kMarkdownFormat = {
    .format = BookFormat::Markdown,
    .version = 1,
    .hrefFolder = "md",
    .headingsShareItems = true,
    .makeScan = [](TextScanSink& sink) -> std::unique_ptr<TextScan> { return makeUniqueNoThrow<MdScan>(sink); },
    .makeWriter = [](const TextSpine& range, uint8_t, Print& out) -> std::unique_ptr<TextHtmlWriter> {
      return makeUniqueNoThrow<MdHtmlWriter>(range, out);
    },
};

}  // namespace

const TextFormat* TextFormat::of(const BookFormat format) {
  switch (format) {
    case BookFormat::Txt:
      return &kTxtFormat;
    case BookFormat::Markdown:
      return &kMarkdownFormat;
    case BookFormat::Epub:
      break;
  }
  return nullptr;
}
