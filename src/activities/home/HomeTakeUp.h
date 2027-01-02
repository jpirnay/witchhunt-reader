#pragma once

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

#include "RecentBooksStore.h"

// Where Home takes up after the Options of a book it shows changed that book: the same book in front, and that book
// selected, or the one that took its place.
struct HomeTakeUp {
  std::string front;   // the book the list starts with; "" for the newest
  std::string select;  // "" for none

  // `books` as Home showed them, `changed` the path the Options were for, `nowAt` its path now, "" where it has left
  // the list.
  static HomeTakeUp after(const std::vector<RecentBook>& books, const std::string& changed, const std::string& nowAt) {
    std::vector<std::string> left;
    left.reserve(books.size());
    size_t place = 0;
    for (const RecentBook& book : books) {
      if (book.path != changed) {
        left.push_back(book.path);
        continue;
      }
      place = left.size();
      if (!nowAt.empty()) left.push_back(nowAt);
    }
    if (left.empty()) return {};
    return {left.front(), left[std::min(place, left.size() - 1)]};
  }

  // Turns `books`, newest first, round until `front` leads: a swipe may have brought another book than the newest to
  // the front (HomeActivity::cycleRecentBooks). As it is where the book is not in it.
  static void bringToFront(std::vector<RecentBook>& books, const std::string& front) {
    const auto lead = std::find_if(books.begin(), books.end(), [&](const RecentBook& b) { return b.path == front; });
    if (lead != books.end()) std::rotate(books.begin(), lead, books.end());
  }
};
