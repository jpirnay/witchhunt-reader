#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <vector>

#include "Ipv4DontFragment.h"

// The IPv4 headers of outgoing packets: which get the Don't Fragment flag, and that the header checksum stays right,
// because a router drops a packet whose checksum is wrong.
namespace {

using Bytes = std::vector<uint8_t>;

// A TCP packet as Linux sends it, with the flag set (0x40 in byte 6) and the checksum 0xb1e6 in bytes 10 and 11.
const Bytes kTcpWithFlag = {0x45, 0x00, 0x00, 0x3c, 0x1c, 0x46, 0x40, 0x00, 0x40, 0x06,
                            0xb1, 0xe6, 0xac, 0x10, 0x0a, 0x63, 0xac, 0x10, 0x0a, 0x0c};

// What a receiver does: the ones' complement sum over the whole header, its checksum included, is 0xffff.
bool checksumHolds(const Bytes& header) {
  uint32_t sum = 0;
  for (size_t i = 0; i + 1 < header.size(); i += 2) sum += (header[i] << 8) | header[i + 1];
  while (sum > 0xffff) sum = (sum & 0xffff) + (sum >> 16);
  return sum == 0xffff;
}

void writeChecksum(Bytes& header) {
  header[10] = header[11] = 0;
  uint32_t sum = 0;
  for (size_t i = 0; i + 1 < header.size(); i += 2) sum += (header[i] << 8) | header[i + 1];
  while (sum > 0xffff) sum = (sum & 0xffff) + (sum >> 16);
  header[10] = static_cast<uint8_t>(~sum >> 8);
  header[11] = static_cast<uint8_t>(~sum);
}

// The same packet as lwIP sends it: flag clear, checksum to match.
Bytes tcpFromLwip() {
  Bytes header = kTcpWithFlag;
  header[6] = 0;
  writeChecksum(header);
  return header;
}

TEST(DontFragment, AWholeTcpPacketGetsTheFlagAndAMatchingChecksum) {
  Bytes header = tcpFromLwip();
  EXPECT_TRUE(Ipv4DontFragment::setOnTcp(header.data(), header.size()));
  EXPECT_EQ(header, kTcpWithFlag);
}

// Every identification a connection counts through, so that every carry of the sum comes up.
TEST(DontFragment, TheChecksumHoldsForEveryIdentification) {
  for (uint32_t id = 0; id <= 0xffff; id++) {
    Bytes header = tcpFromLwip();
    header[4] = static_cast<uint8_t>(id >> 8);
    header[5] = static_cast<uint8_t>(id);
    writeChecksum(header);
    ASSERT_TRUE(Ipv4DontFragment::setOnTcp(header.data(), header.size()));
    ASSERT_TRUE(checksumHolds(header)) << "identification " << id;
  }
}

TEST(DontFragment, TheChecksumCoversHeaderOptions) {
  Bytes header = tcpFromLwip();
  header[0] = 0x46;                                       // six words: one of options
  header.insert(header.end(), {0x94, 0x04, 0x00, 0x00});  // router alert
  writeChecksum(header);
  EXPECT_TRUE(Ipv4DontFragment::setOnTcp(header.data(), header.size()));
  EXPECT_EQ(header[6], 0x40);
  EXPECT_TRUE(checksumHolds(header));
}

void expectUntouched(Bytes header) {
  const Bytes before = header;
  EXPECT_FALSE(Ipv4DontFragment::setOnTcp(header.data(), header.size()));
  EXPECT_EQ(header, before);
}

TEST(DontFragment, OtherProtocolsStayAsTheyAre) {
  Bytes udp = tcpFromLwip();
  udp[9] = 17;
  writeChecksum(udp);
  expectUntouched(udp);
}

// lwIP has split these already; a piece that says it must not be split would be a contradiction.
TEST(DontFragment, PiecesOfASplitPacketStayAsTheyAre) {
  Bytes first = tcpFromLwip();
  first[6] = 0x20;  // more pieces follow
  writeChecksum(first);
  expectUntouched(first);
  Bytes last = tcpFromLwip();
  last[7] = 0xb9;  // starts at 1480
  writeChecksum(last);
  expectUntouched(last);
}

TEST(DontFragment, APacketThatHasTheFlagStaysAsItIs) { expectUntouched(kTcpWithFlag); }

TEST(DontFragment, AHeaderThatIsNotWholeOrNotIpv4StaysAsItIs) {
  Bytes shortHeader = tcpFromLwip();
  shortHeader.pop_back();
  expectUntouched(shortHeader);
  Bytes optionsMissing = tcpFromLwip();
  optionsMissing[0] = 0x46;  // says 24 bytes, has 20
  expectUntouched(optionsMissing);
  Bytes tooFewWords = tcpFromLwip();
  tooFewWords[0] = 0x44;
  expectUntouched(tooFewWords);
  Bytes otherVersion = tcpFromLwip();
  otherVersion[0] = 0x65;
  expectUntouched(otherVersion);
  expectUntouched({});
}

}  // namespace
