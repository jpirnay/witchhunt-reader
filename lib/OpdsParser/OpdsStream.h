#pragma once

#include <Print.h>
#include <Stream.h>

#include <functional>

// A feed parser (OpdsFeedParser, or either of its two) as the Stream a download writes into. The
// parser is flushed, the end of its document, when this goes.
// `carryOn` is asked before each piece: once it says no, nothing more is taken, and the download ends there.
class OpdsParserStream : public Stream {
 public:
  explicit OpdsParserStream(Print& parser, std::function<bool()> carryOn = {});

  // These functions are not implemented for this stream
  int available() override;
  int peek() override;
  int read() override;

  virtual size_t write(uint8_t c) override;
  virtual size_t write(const uint8_t* buffer, size_t size) override;

  ~OpdsParserStream() override;

 private:
  Print& parser;
  std::function<bool()> carryOn;
};
