#pragma once

#include <Epub/Page.h>

#include <memory>
#include <optional>

#include "LayoutPreviewPages.h"

// What tells an element of a page from the others in any layout: its kind and a hash of its words and its pictures'
// paths. Each row of a table is one, since another layout can cut the table after another row. A rule is any rule, and
// a box is none: it is drawn behind what comes after it.
struct PageElementKey {
  uint8_t kind = 0;  // PageElementTag; 0: none
  uint32_t hash = 0;
  bool operator==(const PageElementKey&) const = default;
};

// A page's elements looked at: its first, its last, and the first one that is `key` (Found::page is the caller's).
struct PageLook {
  PageElementKey first;
  PageElementKey last;
  std::optional<LayoutPreviewPages::Found> found;
  explicit PageLook(const Page& page, const PageElementKey& key = {});
};

// Looks for `key` on `pages` in turn. `load`: one of them by its number, freed before the next. Nothing as soon as one
// cannot be loaded (null): what it holds is not known then, and the same picture can be on a later one again.
template <typename Load>
std::optional<LayoutPreviewPages::Found> findElement(const PageElementKey& key, const LayoutPreviewPages::Pages& pages,
                                                     Load&& load) {
  for (int i = 0; key.kind != 0 && i < pages.count; ++i) {
    const std::unique_ptr<Page> page = load(pages.page[i]);
    if (!page) break;
    if (auto found = PageLook(*page, key).found) {
      found->page = pages.page[i];
      return found;
    }
  }
  return std::nullopt;
}
