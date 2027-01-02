#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

class LibraryIndexReader;

// Finding books by what they say of themselves, from the book index's search texts
// (docs/design/library-index.md, "Search").
namespace library {

// What a book is found by besides its filename: its title, its authors and its series, a line each, as the book
// spells them. Cut to MAX_SEARCH_TEXT between two characters.
std::string searchText(const std::string& title, const std::string& author, const std::string& series);
// A line of a search text: 0 the title, 1 the authors, 2 the series.
std::string_view searchTextLine(std::string_view text, int line);

}  // namespace library

namespace LibrarySearch {

// A query's words, folded as the index folds names (LibraryKeys::fold): case and accents make no difference.
class Query {
 public:
  explicit Query(const std::string& text);
  [[nodiscard]] bool empty() const { return words_.empty(); }
  // Every word is somewhere in `text`, in whatever order: "pratchett guards" finds "Guards! Guards!" by him.
  [[nodiscard]] bool matches(const std::string& text) const;

 private:
  std::vector<std::string> words_;
};

// A book found: its path on the card and its search text. False ends the search.
using Take = bool (*)(void* user, const std::string& path, const std::string& text);

enum class End : uint8_t {
  All,      // every book of the index was looked at
  Stopped,  // `take` ended it
  Unread,   // the card did not give the index to its end
};

// Hands every book of `index` that `query` matches to `take`, in the order the card's folders list them (the order the
// index stores paths in), a batch of BATCH at a time: more matches than that come batch by batch. Holds one batch and a
// read window, 4 KB together, whatever the index holds; the window is taken off the index again at the end.
constexpr uint16_t BATCH = 256;
End each(LibraryIndexReader& index, const Query& query, Take take, void* user);

}  // namespace LibrarySearch
