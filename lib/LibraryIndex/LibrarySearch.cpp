#include "LibrarySearch.h"

#include <Logging.h>

#include <algorithm>
#include <memory>
#include <new>

#include "LibraryIndexReader.h"
#include "LibraryKeys.h"

namespace library {

std::string searchText(const std::string& title, const std::string& author, const std::string& series) {
  std::string text;
  text.reserve(std::min<size_t>(title.size() + author.size() + series.size() + 2, MAX_SEARCH_TEXT));
  const std::string* const parts[] = {&title, &author, &series};
  for (const std::string* const part : parts) {
    if (part != &title) text += '\n';
    for (const char c : *part) text += c == '\n' ? ' ' : c;
  }
  while (!text.empty() && text.back() == '\n') text.pop_back();  // what the book does not give
  if (text.size() > MAX_SEARCH_TEXT) {
    size_t end = MAX_SEARCH_TEXT;
    while (end > 0 && (static_cast<uint8_t>(text[end]) & 0xC0) == 0x80) --end;
    text.resize(end);
  }
  return text;
}

std::string_view searchTextLine(std::string_view text, int line) {
  for (; line > 0; --line) {
    const size_t next = text.find('\n');
    if (next == std::string_view::npos) return {};
    text.remove_prefix(next + 1);
  }
  return text.substr(0, text.find('\n'));
}

}  // namespace library

namespace LibrarySearch {

Query::Query(const std::string& text) {
  const std::string folded = LibraryKeys::fold(text);
  size_t at = 0;
  while (at < folded.size()) {
    const size_t end = std::min(folded.find_first_of(" ,;", at), folded.size());  // "Pratchett, Terry" is two words
    if (end > at) words_.push_back(folded.substr(at, end - at));
    at = end + 1;
  }
}

bool Query::matches(const std::string& text) const {
  if (words_.empty() || text.empty()) return false;
  const std::string folded = LibraryKeys::fold(text);
  return std::all_of(words_.begin(), words_.end(),
                     [&folded](const std::string& word) { return folded.find(word) != std::string::npos; });
}

namespace {

constexpr size_t WINDOW_BYTES = 2048;  // four sectors

struct Hit {
  uint32_t pathOff;
  uint32_t textOff;
};

// The batch's books in path order. Read without the window: a path and a text lie far apart, and each would fill it
// anew. False when `take` ended the search, or the card (`unread`).
bool hand(LibraryIndexReader& index, Hit* hits, const size_t count, const Take take, void* user, bool& unread) {
  std::sort(hits, hits + count, [](const Hit& a, const Hit& b) { return a.pathOff < b.pathOff; });
  std::string path;
  std::string text;
  library::SearchTextEntry entry{};
  for (size_t i = 0; i < count; ++i) {
    uint32_t at = hits[i].textOff;
    if (!index.searchText(at, entry, text) || !index.blobString(hits[i].pathOff, path)) {
      unread = true;
      return false;
    }
    if (!take(user, path, text)) return false;
  }
  return true;
}

}  // namespace

End each(LibraryIndexReader& index, const Query& query, const Take take, void* user) {
  if (!index.hasSearchTexts() || query.empty()) return End::All;
  Hit one{};  // the batch when no memory could be had for one
  const std::unique_ptr<Hit[]> held(new (std::nothrow) Hit[BATCH]);
  const std::unique_ptr<uint8_t[]> window(new (std::nothrow) uint8_t[WINDOW_BYTES]);
  Hit* const hits = held ? held.get() : &one;
  const size_t room = held ? BATCH : 1;

  const uint16_t books = index.header().bookCount;
  uint32_t at = index.searchTextsOff();
  size_t count = 0;
  bool unread = false;
  bool going = true;
  std::string text;
  library::SearchTextEntry entry{};
  index.setReadWindow(window.get(), WINDOW_BYTES);
  for (uint16_t i = 0; going && i < books; ++i) {
    const uint32_t textOff = at;
    if (!index.searchText(at, entry, text)) {
      LOG_ERR("LIB", "search: the index ends at book %u of %u", static_cast<unsigned>(i), static_cast<unsigned>(books));
      unread = true;
      break;
    }
    if (!query.matches(text)) continue;
    hits[count++] = {entry.pathOff, textOff};
    if (count < room) continue;
    index.setReadWindow(nullptr, 0);
    going = hand(index, hits, count, take, user, unread);
    index.setReadWindow(window.get(), WINDOW_BYTES);
    count = 0;
  }
  index.setReadWindow(nullptr, 0);
  if (going && count > 0)
    going = hand(index, hits, count, take, user, unread);  // what was found before a card error too
  if (unread) return End::Unread;
  return going ? End::All : End::Stopped;
}

}  // namespace LibrarySearch
