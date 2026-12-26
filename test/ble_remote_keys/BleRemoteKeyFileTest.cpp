// /.crosspoint/ble-remotes.bin, the keys taught to each remote (src/BleRemoteKeyFile.h).

#include <gtest/gtest.h>

#include <cstring>

#include "BleRemoteKeyFile.h"

using BleRemoteKeys::KeyTable;
using BleRemoteKeys::Slot;
namespace File = BleRemoteKeyFile;

namespace {

KeyTable free2Keys() {
  KeyTable keys;
  keys.learn(Slot::PageForward, 0x010250, 0x50);
  keys.learn(Slot::PageBack, 0x01024F, 0x4F);
  return keys;
}

void expectSame(const KeyTable& a, const KeyTable& b) {
  for (uint8_t i = 0; i < BleRemoteKeys::kSlotCount; ++i) {
    EXPECT_EQ(a.slots[i].code, b.slots[i].code) << "slot " << static_cast<int>(i);
    EXPECT_EQ(a.slots[i].keycode, b.slots[i].keycode) << "slot " << static_cast<int>(i);
  }
}

}  // namespace

TEST(BleRemoteKeyFile, RoundTripsByAddressWithoutCase) {
  uint8_t data[File::kMaxBytes] = {};
  size_t len = File::put(data, 0, "aa:bb:cc:dd:ee:01", free2Keys());
  EXPECT_EQ(len, File::kHeaderBytes + File::kRecordBytes);
  EXPECT_EQ(std::memcmp(data, "BRK\x01\x01", 5), 0);
  KeyTable other;
  other.learn(Slot::PageForwardHold, 0x050102, 0);
  len = File::put(data, len, "aa:bb:cc:dd:ee:02", other);
  EXPECT_EQ(File::recordCount(data, len), 2);
  expectSame(File::load(data, len, "AA:BB:CC:DD:EE:01"), free2Keys());
  expectSame(File::load(data, len, "aa:bb:cc:dd:ee:02"), other);
  EXPECT_FALSE(File::load(data, len, "aa:bb:cc:dd:ee:03").any());
}

TEST(BleRemoteKeyFile, ReplacingMovesTheRecordToTheEndAndAnEmptyTableDropsIt) {
  uint8_t data[File::kMaxBytes] = {};
  size_t len = File::put(data, 0, "aa:bb:cc:dd:ee:01", free2Keys());
  len = File::put(data, len, "aa:bb:cc:dd:ee:02", free2Keys());
  KeyTable changed = free2Keys();
  changed.learn(Slot::Confirm, 0x010228, 0x28);
  len = File::put(data, len, "aa:bb:cc:dd:ee:01", changed);
  EXPECT_EQ(File::recordCount(data, len), 2);
  EXPECT_EQ(File::findRecord(data, len, "aa:bb:cc:dd:ee:01"),
            static_cast<int>(File::kHeaderBytes + File::kRecordBytes));
  expectSame(File::load(data, len, "aa:bb:cc:dd:ee:01"), changed);
  len = File::put(data, len, "aa:bb:cc:dd:ee:01", KeyTable{});
  len = File::put(data, len, "aa:bb:cc:dd:ee:02", KeyTable{});
  EXPECT_EQ(len, File::kHeaderBytes);
  EXPECT_EQ(File::recordCount(data, len), 0);
}

TEST(BleRemoteKeyFile, AFullFileDropsItsOldestRecord) {
  uint8_t data[File::kMaxBytes] = {};
  size_t len = 0;
  char addr[18];
  for (int i = 0; i <= File::kMaxRecords; ++i) {
    snprintf(addr, sizeof(addr), "aa:bb:cc:dd:ee:%02x", i);
    len = File::put(data, len, addr, free2Keys());
  }
  EXPECT_EQ(len, File::kMaxBytes);
  EXPECT_EQ(File::recordCount(data, len), File::kMaxRecords);
  EXPECT_FALSE(File::load(data, len, "aa:bb:cc:dd:ee:00").any());
  EXPECT_TRUE(File::load(data, len, "aa:bb:cc:dd:ee:01").any());
  snprintf(addr, sizeof(addr), "aa:bb:cc:dd:ee:%02x", File::kMaxRecords);
  EXPECT_TRUE(File::load(data, len, addr).any());
}

// A remote that reports presses only is marked in the byte behind its address, with keys taught to it or without.
TEST(BleRemoteKeyFile, KeepsThatARemoteReportsPressesOnly) {
  uint8_t data[File::kMaxBytes] = {};
  KeyTable marked;
  marked.pressesOnly = true;
  EXPECT_FALSE(marked.any());
  size_t len = File::put(data, 0, "aa:bb:cc:dd:ee:01", marked);
  EXPECT_EQ(File::recordCount(data, len), 1);
  EXPECT_EQ(data[File::kHeaderBytes + 17], 1);
  EXPECT_TRUE(File::load(data, len, "AA:BB:CC:DD:EE:01").pressesOnly);
  EXPECT_FALSE(File::load(data, len, "aa:bb:cc:dd:ee:02").pressesOnly);

  KeyTable both = free2Keys();
  both.pressesOnly = true;
  len = File::put(data, len, "aa:bb:cc:dd:ee:01", both);
  EXPECT_EQ(File::recordCount(data, len), 1);
  expectSame(File::load(data, len, "aa:bb:cc:dd:ee:01"), both);
  EXPECT_TRUE(File::load(data, len, "aa:bb:cc:dd:ee:01").pressesOnly);

  // It sends releases after all: the mark goes, the keys stay, and the byte is the NUL 2.58 wrote.
  len = File::put(data, len, "aa:bb:cc:dd:ee:01", free2Keys());
  EXPECT_EQ(data[File::kHeaderBytes + 17], 0);
  expectSame(File::load(data, len, "aa:bb:cc:dd:ee:01"), free2Keys());
  EXPECT_FALSE(File::load(data, len, "aa:bb:cc:dd:ee:01").pressesOnly);
  len = File::put(data, len, "aa:bb:cc:dd:ee:01", KeyTable{});
  EXPECT_EQ(len, File::kHeaderBytes);
}

// 2.58 does not find a marked record and adds one of its own when a key is taught there: that one is the newer.
// A failed read at the link leaves the router without the taught keys. What is saved next, the remote's kind or one
// more key, starts from the file.
TEST(BleRemoteKeyFile, AChangeKeepsWhatTheFileHas) {
  uint8_t data[File::kMaxBytes] = {};
  size_t len = File::put(data, 0, "aa:bb:cc:dd:ee:01", free2Keys());
  len = File::put(data, len, "aa:bb:cc:dd:ee:02", free2Keys());
  KeyTable now;  // as the router has it
  len = File::change(data, len, "aa:bb:cc:dd:ee:01", now, [](KeyTable& keys) { keys.pressesOnly = true; });
  expectSame(now, free2Keys());
  expectSame(File::load(data, len, "aa:bb:cc:dd:ee:01"), free2Keys());
  EXPECT_TRUE(File::load(data, len, "aa:bb:cc:dd:ee:01").pressesOnly);

  len = File::change(data, len, "aa:bb:cc:dd:ee:01", now,
                     [](KeyTable& keys) { keys.learn(Slot::Confirm, 0x010228, 0x28); });
  KeyTable taught = free2Keys();
  taught.learn(Slot::Confirm, 0x010228, 0x28);
  expectSame(File::load(data, len, "aa:bb:cc:dd:ee:01"), taught);
  EXPECT_TRUE(File::load(data, len, "aa:bb:cc:dd:ee:01").pressesOnly) << "teaching a key says nothing of the kind";

  // The first change of a remote the file does not have.
  len = File::change(data, len, "aa:bb:cc:dd:ee:03", now, [](KeyTable& keys) { keys.pressesOnly = true; });
  EXPECT_FALSE(now.any());
  EXPECT_EQ(File::recordCount(data, len), 3);
  expectSame(File::load(data, len, "aa:bb:cc:dd:ee:02"), free2Keys());
}

TEST(BleRemoteKeyFile, TheLastRecordOfAnAddressCountsAndASaveDropsTheOther) {
  uint8_t data[File::kMaxBytes] = {};
  KeyTable marked;
  marked.pressesOnly = true;
  File::put(data, 0, "aa:bb:cc:dd:ee:01", marked);
  uint8_t second[File::kMaxBytes] = {};
  File::put(second, 0, "aa:bb:cc:dd:ee:01", free2Keys());
  size_t len = File::kHeaderBytes + 2 * File::kRecordBytes;
  std::memcpy(data + File::kHeaderBytes + File::kRecordBytes, second + File::kHeaderBytes, File::kRecordBytes);
  data[4] = 2;
  expectSame(File::load(data, len, "aa:bb:cc:dd:ee:01"), free2Keys());
  len = File::put(data, len, "aa:bb:cc:dd:ee:01", marked);
  EXPECT_EQ(File::recordCount(data, len), 1);
  EXPECT_FALSE(File::load(data, len, "aa:bb:cc:dd:ee:01").any());
}

// Another version, a short file or a count that does not match the length is no file: nothing loads, and a save starts
// it over.
TEST(BleRemoteKeyFile, AFileItCannotReadIsStartedOver) {
  uint8_t data[File::kMaxBytes] = {};
  size_t len = File::put(data, 0, "aa:bb:cc:dd:ee:01", free2Keys());
  data[3] = 2;
  EXPECT_EQ(File::recordCount(data, len), -1);
  EXPECT_FALSE(File::load(data, len, "aa:bb:cc:dd:ee:01").any());
  data[3] = File::kVersion;
  EXPECT_EQ(File::recordCount(data, len - 1), -1);
  data[4] = 2;
  EXPECT_EQ(File::recordCount(data, len), -1);
  len = File::put(data, len, "aa:bb:cc:dd:ee:02", free2Keys());
  EXPECT_EQ(File::recordCount(data, len), 1);
  EXPECT_FALSE(File::load(data, len, "aa:bb:cc:dd:ee:01").any());
  EXPECT_TRUE(File::load(data, len, "aa:bb:cc:dd:ee:02").any());
  EXPECT_EQ(File::recordCount(data, 3), -1);
}
