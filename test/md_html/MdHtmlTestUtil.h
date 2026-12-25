#pragma once

#include <SaxParser/SaxParser.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <memory>
#include <string>

#include "Epub/VisibleText.h"
#include "MdHtmlWriter.h"

namespace md_test {

class StringPrint final : public Print {
 public:
  size_t write(const uint8_t byte) override { return write(&byte, 1); }
  size_t write(const uint8_t* data, const size_t size) override {
    const size_t taken = std::min(size, room - std::min(room, text.size()));
    text.append(reinterpret_cast<const char*>(data), taken);
    return taken;
  }
  std::string text;
  size_t room = SIZE_MAX;
};

// The document of `text`, the bytes of `range` (whose end does not matter here), fed in chunks.
inline std::string write(const std::string& text, const TextSpine& range, const size_t chunk) {
  StringPrint out;
  const auto writer = std::make_unique<MdHtmlWriter>(range, out);
  for (size_t at = 0; at < text.size(); at += chunk) {
    EXPECT_TRUE(writer->feed(reinterpret_cast<const uint8_t*>(text.data()) + at, std::min(chunk, text.size() - at)));
  }
  EXPECT_TRUE(writer->finish());
  return out.text;
}

inline std::string bodyOf(const std::string& document) {
  const std::string head = "<html><head><title></title></head><body>\n";
  const std::string foot(kTextHtmlEnd);
  EXPECT_TRUE(document.starts_with(head)) << document;
  EXPECT_TRUE(document.ends_with(foot)) << document;
  return document.substr(head.size(), document.size() - head.size() - foot.size());
}

// What the parser of the section build reads in a document: every byte of the body's text but space. Fails the test
// where the document is not well-formed.
inline std::string visibleText(const std::string& document) {
  struct Reader {
    std::string text;
    int hidden = 0;
  } reader;
  SaxParser parser;
  EXPECT_TRUE(parser.init(
      &reader,
      [](void* self, const char* name, const char**) {
        static_cast<Reader*>(self)->hidden += VisibleText::isNonVisibleTag(name) ? 1 : 0;
      },
      [](void* self, const char* name) {
        static_cast<Reader*>(self)->hidden -= VisibleText::isNonVisibleTag(name) ? 1 : 0;
      },
      [](void* self, const char* text, const int length) {
        auto& to = *static_cast<Reader*>(self);
        if (to.hidden != 0) return;
        for (int i = 0; i < length; ++i) {
          if (!VisibleText::isSpace(static_cast<unsigned char>(text[i]))) to.text += text[i];
        }
      },
      nullptr, true));
  EXPECT_TRUE(parser.feed(reinterpret_cast<const uint8_t*>(document.data()), document.size()))
      << parser.errorString() << " in line " << parser.errorLine();
  EXPECT_TRUE(parser.finalize()) << parser.errorString();
  EXPECT_EQ(parser.truncationFlags(), 0u);
  return reader.text;
}

}  // namespace md_test
