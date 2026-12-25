#pragma once

#include <cstddef>
#include <cstdint>

// The Don't Fragment flag of an outgoing IPv4 packet. Bytes only, no lwIP, so that the host tests can run it;
// TcpDontFragment.h says why it is set and puts it into the network stack.
//
// Ported from crosspoint-reader/crosspoint-reader PR #3612
// ("fix: set Don't Fragment on outgoing TCP for phone hotspots", Doxxxxxx).
namespace Ipv4DontFragment {

// Sets the flag in the header at `packet` and makes the header checksum match. Only on a whole TCP packet: other
// protocols, a piece of a packet lwIP has split, a header that is not all within `length` and one that has the flag
// already stay as they are, and the answer is false. Reads and writes bytes: the header has no promised alignment.
inline bool setOnTcp(uint8_t* packet, const size_t length) {
  constexpr size_t kMinHeader = 20;
  constexpr uint8_t kTcp = 6;
  constexpr uint8_t kDontFragment = 0x40;
  constexpr uint8_t kMoreFragmentsAndOffset = 0x3f;
  if (length < kMinHeader || (packet[0] >> 4) != 4 || packet[9] != kTcp) return false;
  const size_t headerLength = static_cast<size_t>(packet[0] & 0x0f) * 4;
  if (headerLength < kMinHeader || headerLength > length) return false;
  if ((packet[6] & (kDontFragment | kMoreFragmentsAndOffset)) != 0 || packet[7] != 0) return false;

  packet[6] |= kDontFragment;
  packet[10] = 0;
  packet[11] = 0;
  uint32_t sum = 0;
  for (size_t i = 0; i < headerLength; i += 2) sum += static_cast<uint32_t>(packet[i] << 8) | packet[i + 1];
  while (sum > 0xffff) sum = (sum & 0xffff) + (sum >> 16);
  packet[10] = static_cast<uint8_t>(~sum >> 8);
  packet[11] = static_cast<uint8_t>(~sum);
  return true;
}

}  // namespace Ipv4DontFragment
