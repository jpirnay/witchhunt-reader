// A plugin's event queue on the card (src/util/PluginOutbox.h): what a full one loses, and what a card error does to
// it.

#include <HalStorage.h>
#include <gtest/gtest.h>

#include <string>

#include "util/PluginEventCore.h"
#include "util/PluginOutbox.h"

using namespace plugin_events;

namespace {

constexpr const char* PATH = "/plugins/kosync/events.jsonl";
constexpr const char* TMP = "/plugins/kosync/events.jsonl.tmp";
constexpr const char* ASIDE = "/plugins/kosync/events.jsonl.old";

// A whole line of `bytes` bytes that can be told from the others.
std::string line(const int number, const size_t bytes = 200) {
  std::string l = "{\"id\":\"" + std::to_string(number) + "\",\"pad\":\"";
  l.append(bytes - l.size() - 3, 'x');
  return l + "\"}\n";
}

std::string lines(const int from, const int to) {
  std::string all;
  for (int i = from; i <= to; i++) all += line(i);
  return all;
}

class PluginOutbox : public testing::Test {
 protected:
  void SetUp() override { Storage.reset(); }
};

TEST_F(PluginOutbox, AnEventGoesToTheEnd) {
  EXPECT_TRUE(appendToOutbox(PATH, line(1)));
  EXPECT_TRUE(appendToOutbox(PATH, line(2)));
  EXPECT_EQ(Storage.content(PATH), lines(1, 2));
}

// It was removed whole: a reader that had been away from its network for some days lost all it had queued.
TEST_F(PluginOutbox, AFullQueueLosesItsOldestEventsOnly) {
  Storage.put(PATH, lines(1, 21));  // 4200 bytes
  EXPECT_TRUE(appendToOutbox(PATH, line(22)));
  EXPECT_EQ(Storage.content(PATH), lines(3, 22));
  EXPECT_LE(Storage.content(PATH).size(), kMaxOutboxBytes);
  EXPECT_FALSE(Storage.exists(TMP));
}

TEST_F(PluginOutbox, ManyEventsLeaveTheNewestWhole) {
  for (int i = 1; i <= 500; i++) {
    ASSERT_TRUE(appendToOutbox(PATH, line(i)));
    ASSERT_LE(Storage.content(PATH).size(), kMaxOutboxBytes + kMaxEventLine);  // what a drain reads
  }
  const std::string queue = Storage.content(PATH);
  const int kept = static_cast<int>(queue.size() / line(1).size());
  EXPECT_GE(kept, 19);
  EXPECT_EQ(queue, lines(501 - kept, 500));
}

// Longer than a drain reads, as a file copied to the card or an older firmware may leave it: it would never be sent.
TEST_F(PluginOutbox, AQueueOfAnyLengthComesBackUnderTheLimit) {
  Storage.put(PATH, lines(1, 5000));
  HalFile::reads = 0;
  EXPECT_TRUE(appendToOutbox(PATH, line(5001)));
  EXPECT_EQ(Storage.content(PATH), lines(4982, 5001));
  EXPECT_LE(HalFile::reads, 40u);  // its end only, not the megabyte before it
}

TEST_F(PluginOutbox, ALineThatNeverEndsGoes) {
  Storage.put(PATH, std::string(10000, 'x'));
  EXPECT_TRUE(appendToOutbox(PATH, line(1)));
  EXPECT_EQ(Storage.content(PATH), line(1));
}

TEST_F(PluginOutbox, ACardThatTakesNoMoreKeepsTheQueue) {
  Storage.put(PATH, lines(1, 21));
  Storage.writeBudget = 1000;
  EXPECT_FALSE(appendToOutbox(PATH, line(22)));
  EXPECT_EQ(Storage.content(PATH), lines(1, 21));
  EXPECT_FALSE(Storage.exists(TMP));
}

TEST_F(PluginOutbox, AQueueThatCannotBeReplacedStays) {
  Storage.put(PATH, lines(1, 21));
  Storage.failRenameFrom.insert(HalStorage::key(TMP));
  EXPECT_FALSE(appendToOutbox(PATH, line(22)));
  EXPECT_EQ(Storage.content(PATH), lines(1, 21));
  EXPECT_FALSE(Storage.exists(TMP));
}

// A drain reads the queue whole, so one with a bad sector is never sent, and kept it would take in no event either.
TEST_F(PluginOutbox, AFullQueueThatCannotBeReadStartsAnew) {
  Storage.put(PATH, lines(1, 21));
  HalFile::failReadsFrom = 2000;
  EXPECT_TRUE(appendToOutbox(PATH, line(22)));
  EXPECT_EQ(Storage.content(PATH), line(22));
}

// Most card errors are gone at the next try.
TEST_F(PluginOutbox, OneFailedReadCostsNoEvents) {
  Storage.put(PATH, lines(1, 21));
  HalFile::failReadsFrom = 2000;
  HalFile::failReadsAtMost = 1;
  EXPECT_TRUE(appendToOutbox(PATH, line(22)));
  EXPECT_EQ(Storage.content(PATH), lines(3, 22));
}

// A power cut between the two renames of FileReplace leaves the queue set aside, alone.
TEST_F(PluginOutbox, AQueueSetAsideByAPowerCutComesBack) {
  Storage.put(ASIDE, lines(1, 5));
  EXPECT_TRUE(outboxExists(PATH));
  EXPECT_EQ(Storage.content(PATH), lines(1, 5));
  EXPECT_FALSE(Storage.exists(ASIDE));
}

TEST_F(PluginOutbox, AnEventGoesBehindAQueueSetAside) {
  Storage.put(ASIDE, lines(1, 5));
  EXPECT_TRUE(appendToOutbox(PATH, line(6)));
  EXPECT_EQ(Storage.content(PATH), lines(1, 6));
}

// A new queue beside it would make the next replace remove it.
TEST_F(PluginOutbox, AQueueSetAsideThatCannotComeBackIsNotReplaced) {
  Storage.put(ASIDE, lines(1, 5));
  Storage.failRenameFrom.insert(HalStorage::key(ASIDE));
  EXPECT_FALSE(appendToOutbox(PATH, line(6)));
  EXPECT_FALSE(Storage.exists(PATH));
  EXPECT_EQ(Storage.content(ASIDE), lines(1, 5));
}

// A cut after the second rename, or a remove that failed, leaves both. The older one came back once the drain had sent
// the queue and removed it, and its events went out again.
TEST_F(PluginOutbox, ASentQueueTakesTheOneSetAsideWithIt) {
  Storage.put(PATH, lines(3, 6));
  Storage.put(ASIDE, lines(1, 5));
  removeOutbox(PATH);
  EXPECT_FALSE(outboxExists(PATH));
  EXPECT_EQ(Storage.content(PATH), "<none>");
}

// The card gives an error for the first look and answers the next one.
TEST_F(PluginOutbox, AnErrorThatPassesCostsNoEvent) {
  Storage.put(PATH, lines(1, 5));
  Storage.failLookup.insert(HalStorage::key(PATH));
  Storage.failLookupsAtMost = 1;
  EXPECT_TRUE(appendToOutbox(PATH, line(6)));
  EXPECT_EQ(Storage.content(PATH), lines(1, 6));
}

// A drain that stops part of the way keeps what it has not sent.
TEST_F(PluginOutbox, TheRestOfAQueueTakesItsPlace) {
  Storage.put(PATH, lines(1, 5));
  EXPECT_TRUE(rewriteOutbox(PATH, lines(3, 5)));
  EXPECT_EQ(Storage.content(PATH), lines(3, 5));
  EXPECT_FALSE(Storage.exists(TMP));
}

TEST_F(PluginOutbox, ARewrittenQueueTakesANewEventAtItsEnd) {
  Storage.put(PATH, lines(1, 5));
  EXPECT_TRUE(rewriteOutbox(PATH, lines(3, 5), line(6)));
  EXPECT_EQ(Storage.content(PATH), lines(3, 6));
}

TEST_F(PluginOutbox, ARewriteTheCardDoesNotTakeKeepsTheQueue) {
  Storage.put(PATH, lines(1, 5));
  for (const int budget : {0, 100, 700}) {
    Storage.writeBudget = budget;
    EXPECT_FALSE(rewriteOutbox(PATH, lines(3, 5), line(6))) << budget;
    EXPECT_EQ(Storage.content(PATH), lines(1, 5)) << budget;
    EXPECT_FALSE(Storage.exists(TMP)) << budget;
  }
  Storage.writeBudget = -1;
  Storage.failRenameFrom.insert(HalStorage::key(TMP));
  EXPECT_FALSE(rewriteOutbox(PATH, lines(3, 5)));
  EXPECT_EQ(Storage.content(PATH), lines(1, 5));
  EXPECT_FALSE(Storage.exists(TMP));
}

TEST_F(PluginOutbox, NoQueueIsNone) { EXPECT_FALSE(outboxExists(PATH)); }

}  // namespace
