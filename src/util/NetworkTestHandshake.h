#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

/// The pure parts of the network test port's login (NetworkTestPort.h): what counts as a key, and the answer's form.
namespace network_test {

constexpr size_t kMinKeyChars = 16;
constexpr size_t kMaxKeyChars = 64;

/// The key in a key file's text: its first line without the spaces around it. Empty when that is no key: shorter or
/// longer than one may be, or with a character that is not printable ASCII.
constexpr std::string_view keyFrom(std::string_view text) {
  text = text.substr(0, text.find_first_of("\r\n"));
  while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
  while (!text.empty() && text.back() == ' ') text.remove_suffix(1);
  if (text.size() < kMinKeyChars || text.size() > kMaxKeyChars) return {};
  for (const char c : text) {
    if (c <= ' ' || c > '~') return {};
  }
  return text;
}

/// A file that says "off" closes the port for good.
constexpr bool turnsOff(const std::string_view text) { return text.substr(0, 3) == "off" && keyFrom(text).empty(); }

/// Whether `line` is "AUTH:" and `size` bytes in lowercase hex that equal `mac`. Looks at every digit whatever the
/// first ones say, so the time it takes tells nothing about them.
constexpr bool answers(const std::string_view line, const uint8_t* mac, const size_t size) {
  constexpr std::string_view kHead = "AUTH:";
  if (line.size() != kHead.size() + 2 * size || line.substr(0, kHead.size()) != kHead) return false;
  unsigned different = 0;
  for (size_t i = 0; i < 2 * size; ++i) {
    const unsigned nibble = i % 2 == 0 ? mac[i / 2] >> 4U : mac[i / 2] & 0xFU;
    different |= static_cast<unsigned char>(line[kHead.size() + i]) ^ static_cast<unsigned>("0123456789abcdef"[nibble]);
  }
  return different == 0;
}

}  // namespace network_test
