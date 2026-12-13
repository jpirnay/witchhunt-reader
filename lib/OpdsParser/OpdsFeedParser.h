#pragma once
#include <Print.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

#include "Opds2Parser.h"
#include "OpdsParser.h"

/**
 * An OPDS feed of either kind. The first byte of the body past a UTF-8 BOM and white space picks the
 * parser: '{' an OPDS 2.0 JSON feed (Opds2Parser), anything else an OPDS 1.x Atom feed (OpdsParser).
 * The body is not buffered, and only the parser it needs is made, on the heap: this runs on the loop
 * task under a TLS connection's stack. A catalog serves either kind under any media type, so the
 * body decides, not the Content-Type.
 *
 * After the shape of the Free-Ink SDK's OpdsFeedParser (Justin Mitchell, CrossPoint PR #3629).
 */
class OpdsFeedParser final : public Print {
 public:
  OpdsFeedParser() = default;
  OpdsFeedParser(const OpdsFeedParser&) = delete;
  OpdsFeedParser& operator=(const OpdsFeedParser&) = delete;

  // Set before the first write; handed to whichever parser the body picks.
  std::function<void(OpdsEntry)> onEntryParsed;
  // Set before the first write; handed on as onEntryParsed is (OpdsParser::offerLoans).
  bool offerLoans = false;

  size_t write(uint8_t c) override;
  size_t write(const uint8_t* data, size_t length) override;
  void flush() override;

  // Also true for a body with nothing in it but white space, and when the parser could not be made.
  bool error() const;
  // The body is an OPDS 2.0 feed (false until its first byte is in).
  bool isOpds2() const { return json != nullptr; }

  const std::string& getSearchTemplate() const;
  const std::string& getOsdUrl() const;
  const std::string& getNextPageUrl() const;
  const std::string& getPrevPageUrl() const;
  // OpdsParser::truncationFlags() of an Atom feed, 0 for a JSON one.
  uint32_t truncationFlags() const { return atom ? atom->truncationFlags() : 0; }
  // Opds2Parser::droppedValues() of a JSON feed, 0 for an Atom one.
  uint32_t droppedValues() const { return json ? json->droppedValues() : 0; }

 private:
  bool selectParser(uint8_t firstByte);

  std::unique_ptr<OpdsParser> atom;
  std::unique_ptr<Opds2Parser> json;
  uint8_t bomBytesSkipped = 0;
  bool allocFailed = false;
};
