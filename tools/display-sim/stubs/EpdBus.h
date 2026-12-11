#pragma once
// Recording stand-in for src/bus/EpdBus.h: the SDK's own (test/host/pro_stubs/EpdBus.h), completed with the calls the
// X3 drivers make. Every command and the data bytes that follow it are kept in order, as they go over the wire: the
// plane helpers send the rows the real bus sends (EpdBus.cpp:523-560).
#include <cassert>
#include <cstdint>
#include <functional>
#include <vector>
namespace freeink {
enum class BusyPolarity { ActiveHigh, ActiveLow, X3TwoPhase, UcIdleHigh, ActiveLowReady };
struct EpdPins {
  int8_t sclk, mosi, cs, dc, rst, busy, powerEnable = -1;
};
class EpdBus {
 public:
  struct Write {
    uint8_t command;
    std::vector<uint8_t> bytes;
    unsigned transactions = 0;
  };
  class Transaction {
   public:
    Transaction() = default;
    explicit Transaction(EpdBus& bus) : _bus(&bus) {
      assert(!_bus->transaction);
      _bus->transaction = true;
      if (!_bus->writes.empty()) ++_bus->writes.back().transactions;
    }
    ~Transaction() { end(); }
    Transaction(const Transaction&) = delete;
    Transaction& operator=(const Transaction&) = delete;
    Transaction(Transaction&& other) noexcept : _bus(other._bus) { other._bus = nullptr; }
    Transaction& operator=(Transaction&& other) noexcept {
      if (this != &other) {
        end();
        _bus = other._bus;
        other._bus = nullptr;
      }
      return *this;
    }
    void end() {
      if (_bus) {
        assert(_bus->transaction);
        _bus->transaction = false;
        _bus = nullptr;
      }
    }
    void cmd(uint8_t c) { _bus->writes.push_back({c, {}, 1}); }
    void data(uint8_t d) { writeBytes(&d, 1); }
    uint8_t transfer(uint8_t d) {
      writeBytes(&d, 1);
      return _bus->onTransfer ? _bus->onTransfer(_bus->writes.back().command, int(_bus->writes.back().bytes.size()) - 1)
                              : 0;
    }
    void writeBytes(const uint8_t* p, uint16_t n) {
      assert(_bus && _bus->transaction && !_bus->writes.empty());
      _bus->writes.back().bytes.insert(_bus->writes.back().bytes.end(), p, p + n);
    }

   private:
    EpdBus* _bus = nullptr;
  };
  std::vector<Write> writes;
  bool transaction = false;
  unsigned waits = 0;
  std::vector<size_t> busyWaitWriteCounts;
  std::vector<size_t> refreshWaitWriteCounts;
  bool busy = false;
  std::function<void()> onWait;
  // What a full-duplex read answers: (command, index of the byte clocked). A model installs it.
  std::function<uint8_t(uint8_t, int)> onTransfer;
  unsigned noWaits = 0;
  void clear() {
    assert(!transaction);
    writes.clear();
    waits = 0;
    noWaits = 0;
    busyWaitWriteCounts.clear();
    refreshWaitWriteCounts.clear();
    resetSettles.clear();
  }
  void begin(const EpdPins& p, uint32_t, BusyPolarity, int8_t = -1, int8_t = -1) { _pins = p; }
  void cmd(uint8_t c) {
    assert(!transaction);
    writes.push_back({c, {}});
  }
  void data(uint8_t b) { data(&b, 1); }
  void data(const uint8_t* p, uint16_t n) {
    assert(!transaction);
    ++writes.back().transactions;
    writes.back().bytes.insert(writes.back().bytes.end(), p, p + n);
  }
  Transaction beginTxn() { return Transaction(*this); }
  void sendPlaneFlipped(uint8_t c, const uint8_t* plane, uint16_t h, uint16_t wb) {
    cmd(c);
    auto txn = beginTxn();
    for (int y = int(h) - 1; y >= 0; --y) txn.writeBytes(plane + size_t(y) * wb, wb);
  }
  void sendPlaneFlippedInverted(uint8_t c, const uint8_t* plane, uint16_t h, uint16_t wb) {
    cmd(c);
    auto txn = beginTxn();
    std::vector<uint8_t> row(wb);
    for (int y = int(h) - 1; y >= 0; --y) {
      for (uint16_t i = 0; i < wb; ++i) row[i] = uint8_t(~plane[size_t(y) * wb + i]);
      txn.writeBytes(row.data(), wb);
    }
  }
  void fillPlane(uint8_t c, uint8_t v, uint16_t h, uint16_t wb) {
    cmd(c);
    auto txn = beginTxn();
    writes.back().bytes.assign(size_t(h) * wb, v);
  }
  void cmdData2(uint8_t c, uint8_t a, uint8_t b) {
    cmd(c);
    data(a);
    data(b);
  }
  void cmdData(uint8_t c, const uint8_t* p, uint16_t n) {
    cmd(c);
    data(p, n);
  }
  void cmdNoWait(uint8_t c, const char* = nullptr, uint16_t = 0) {
    cmd(c);
    ++noWaits;
  }
  void settle() {}
  std::vector<uint16_t> resetSettles;
  void reset(uint16_t extraSettleMs = 0) {
    resetSettles.push_back(extraSettleMs);
    // A hardware reset is not a command; models that care see this marker (no real command uses 0x100).
    ++resets;
    if (onReset) onReset();
  }
  unsigned resets = 0;
  std::function<void()> onReset;
  void waitBusy(const char* = nullptr) {
    assert(!transaction);
    ++waits;
    busyWaitWriteCounts.push_back(writes.size());
    if (onWait) onWait();
  }
  void waitBusy(BusyPolarity, const char* tag = nullptr) { waitBusy(tag); }
  void waitRefreshComplete(const char* = nullptr) {
    assert(!transaction);
    ++waits;
    refreshWaitWriteCounts.push_back(writes.size());
    if (onWait) onWait();
  }
  bool isBusy() const { return busy; }
  EpdPins pins() const { return _pins; }
  EpdPins _pins{};
  void setBusyWaitHooks(void (*)(), void (*)()) {}
  void setBusyWaitSliceHook(bool (*)(int8_t, uint8_t)) {}
};
}  // namespace freeink
