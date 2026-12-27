#include "OpdsStream.h"

#include <cstdlib>
#include <utility>

OpdsParserStream::OpdsParserStream(Print& parser, std::function<bool()> carryOn)
    : parser(parser), carryOn(std::move(carryOn)) {}

int OpdsParserStream::available() { return 0; }

int OpdsParserStream::peek() { abort(); }

int OpdsParserStream::read() { abort(); }

size_t OpdsParserStream::write(uint8_t c) { return write(&c, 1); }

size_t OpdsParserStream::write(const uint8_t* buffer, size_t size) {
  if (carryOn && !carryOn()) return 0;
  return parser.write(buffer, size);
}

OpdsParserStream::~OpdsParserStream() { parser.flush(); }
