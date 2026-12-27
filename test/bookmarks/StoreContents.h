#pragma once
// All that a BookmarkStore has, for tests: the store itself reads it from the card and holds next to none of it.

#include <gtest/gtest.h>

#include <cstddef>
#include <vector>

#include "../../src/BookmarkStore.h"

inline std::vector<BookmarkStore::Star> starsOf(const BookmarkStore& store) {
  std::vector<BookmarkStore::Star> all;
  EXPECT_TRUE(store.forEach([&](const size_t index, const Bookmark& bookmark, const StarAnchor& anchor) {
    EXPECT_EQ(index, all.size());
    all.push_back({index, bookmark, anchor});
    return true;
  })) << "the card did not give the bookmarks";
  EXPECT_EQ(all.size(), store.count());
  return all;
}

inline std::vector<Bookmark> allOf(const BookmarkStore& store) {
  std::vector<Bookmark> all;
  for (auto& star : starsOf(store)) all.push_back(std::move(star.bookmark));
  return all;
}

inline std::vector<StarAnchor> anchorsOf(const BookmarkStore& store) {
  std::vector<StarAnchor> all;
  for (auto& star : starsOf(store)) all.push_back(std::move(star.anchor));
  return all;
}

// `edit(Bookmark&, StarAnchor&)` on the one with this number, on the card.
template <typename Edit>
BookmarkStore::Written editStar(BookmarkStore& store, const size_t index, Edit&& edit) {
  return store.change([&](const size_t i, Bookmark& bookmark, StarAnchor& anchor) {
    if (i != index) return BookmarkStore::Edit::None;
    edit(bookmark, anchor);
    return BookmarkStore::Edit::Changed;
  });
}
