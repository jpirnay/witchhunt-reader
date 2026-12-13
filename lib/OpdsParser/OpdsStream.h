#pragma once

#include <Print.h>
#include <Stream.h>

// A feed parser (OpdsFeedParser, or either of its two) as the Stream a download writes into. The
// parser is flushed, the end of its document, when this goes.
class OpdsParserStream : public Stream {
 public:
  explicit OpdsParserStream(Print& parser);

  // These functions are not implemented for this stream
  int available() override;
  int peek() override;
  int read() override;

  virtual size_t write(uint8_t c) override;
  virtual size_t write(const uint8_t* buffer, size_t size) override;

  ~OpdsParserStream() override;

 private:
  Print& parser;
};
