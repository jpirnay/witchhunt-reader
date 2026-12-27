#pragma once

// /.crosspoint/ble-remotes.bin: the keys taught to each Bluetooth LE remote (BleRemoteKeyTable.h), by the remote's
// address. Read when a remote links, rewritten when the Remote Keys screen teaches or clears a key and when a remote is
// forgotten; src/BleRadio.cpp does the reading and writing, this header the bytes (host tests:
// test/ble_remote_keys/).
//
// On the card, not in NVS beside the SDK's bonds: the firmware's own files live under /.crosspoint/, where a backup
// finds them. Only the linked remote's table is ever in RAM (the router's), so the C3 boards pay nothing per remote.
//
// Version 1: "BRK" 0x01, a record count, then per record the address ("aa:bb:cc:dd:ee:ff", 17 bytes), a byte that is 1
// for a remote that reports presses only (KeyTable::pressesOnly), and per slot (Slot's order) the code in three bytes,
// little-endian, and the keycode. A record with nothing taught and no such mark is not kept.
//
// Up to 2.58 that byte was the address's NUL, always 0, so its files read as they are. The other way round, 2.58 does
// not find a marked record: that remote has its built-in keys there, and teaching it adds a second record. The last one
// counts, and the next save here drops the other.

#include <strings.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "BleRemoteKeyTable.h"

namespace BleRemoteKeyFile {

inline constexpr char kPath[] = "/.crosspoint/ble-remotes.bin";
inline constexpr char kMagic[3] = {'B', 'R', 'K'};
inline constexpr uint8_t kVersion = 1;
inline constexpr size_t kHeaderBytes = 5;
inline constexpr size_t kAddrBytes = 17;
inline constexpr size_t kMarkBytes = 1;
inline constexpr size_t kSlotBytes = 4;
inline constexpr size_t kRecordBytes = kAddrBytes + kMarkBytes + kSlotBytes * BleRemoteKeys::kSlotCount;
// The SDK keeps four bonds. Room for more, for records whose bond went without a forget (an erased NVS): when it is
// full the oldest record goes.
inline constexpr uint8_t kMaxRecords = 8;
inline constexpr size_t kMaxBytes = kHeaderBytes + kMaxRecords * kRecordBytes;

// The record count of a well-formed file, -1 for anything else (a file of another version is read as none).
inline int recordCount(const uint8_t* data, const size_t len) {
  if (len < kHeaderBytes || std::memcmp(data, kMagic, sizeof(kMagic)) != 0 || data[3] != kVersion) return -1;
  const uint8_t count = data[4];
  if (count > kMaxRecords || len != kHeaderBytes + count * kRecordBytes) return -1;
  return count;
}

// The offset of `addr`'s last record, -1 when there is none. Addresses compare without case.
inline int findRecord(const uint8_t* data, const size_t len, const char* addr) {
  const int count = recordCount(data, len);
  for (int i = count - 1; i >= 0; --i) {
    const size_t at = kHeaderBytes + static_cast<size_t>(i) * kRecordBytes;
    char stored[kAddrBytes + 1] = {};
    std::memcpy(stored, data + at, kAddrBytes);
    if (strcasecmp(stored, addr) == 0) return static_cast<int>(at);
  }
  return -1;
}

// `addr`'s taught keys; an empty table when the file has none for it.
inline BleRemoteKeys::KeyTable load(const uint8_t* data, const size_t len, const char* addr) {
  BleRemoteKeys::KeyTable keys;
  const int at = findRecord(data, len, addr);
  if (at < 0) return keys;
  keys.pressesOnly = data[at + kAddrBytes] == 1;
  const uint8_t* slot = data + at + kAddrBytes + kMarkBytes;
  for (BleRemoteKeys::LearnedKey& key : keys.slots) {
    key.code =
        static_cast<uint32_t>(slot[0]) | static_cast<uint32_t>(slot[1]) << 8 | static_cast<uint32_t>(slot[2]) << 16;
    key.keycode = slot[3];
    slot += kSlotBytes;
  }
  return keys;
}

// Puts `addr`'s keys in the file held in `data` (room for kMaxBytes; `len` bytes of it in use, anything not well formed
// is started over) and returns the new length: the record replaced, added at the end, or dropped when `keys` holds
// nothing and no mark. A file left with no records is just its header.
inline size_t put(uint8_t* data, size_t len, const char* addr, const BleRemoteKeys::KeyTable& keys) {
  int count = recordCount(data, len);
  if (count < 0) {
    std::memcpy(data, kMagic, sizeof(kMagic));
    data[3] = kVersion;
    data[4] = 0;
    len = kHeaderBytes;
    count = 0;
  }
  for (int found = findRecord(data, len, addr); found >= 0; found = findRecord(data, len, addr)) {
    std::memmove(data + found, data + found + kRecordBytes, len - (static_cast<size_t>(found) + kRecordBytes));
    len -= kRecordBytes;
    data[4] = static_cast<uint8_t>(--count);
  }
  if (keys.any() || keys.pressesOnly) {
    if (count == kMaxRecords) {
      std::memmove(data + kHeaderBytes, data + kHeaderBytes + kRecordBytes, len - kHeaderBytes - kRecordBytes);
      len -= kRecordBytes;
      --count;
    }
    uint8_t* record = data + len;
    std::memset(record, 0, kAddrBytes);
    std::memcpy(record, addr, std::min(std::strlen(addr), kAddrBytes));
    record[kAddrBytes] = keys.pressesOnly ? 1 : 0;
    uint8_t* slot = record + kAddrBytes + kMarkBytes;
    for (const BleRemoteKeys::LearnedKey& key : keys.slots) {
      slot[0] = static_cast<uint8_t>(key.code);
      slot[1] = static_cast<uint8_t>(key.code >> 8);
      slot[2] = static_cast<uint8_t>(key.code >> 16);
      slot[3] = key.keycode;
      slot += kSlotBytes;
    }
    len += kRecordBytes;
    ++count;
  }
  data[4] = static_cast<uint8_t>(count);
  return len;
}

// put() for one change to `addr`'s keys: `apply` gets them as the file has them, and `keys` is what they are then. Not
// from the router's table, which holds none after a failed read at the link: a save of that dropped the taught keys.
template <typename Change>
size_t change(uint8_t* data, const size_t len, const char* addr, BleRemoteKeys::KeyTable& keys, const Change& apply) {
  keys = load(data, len, addr);
  apply(keys);
  return put(data, len, addr, keys);
}

}  // namespace BleRemoteKeyFile
