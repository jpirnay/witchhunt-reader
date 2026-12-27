#pragma once

#include <Epub.h>

#include <memory>
#include <optional>
#include <string>

#include "../Activity.h"
#include "BookmarkStore.h"
#include "util/ButtonNavigator.h"

class StarredPagesActivity final : public Activity {
  std::shared_ptr<Epub> epub;  // nullptr for TXT files
  BookmarkStore& bookmarkStore;
  ButtonNavigator buttonNavigator;
  int selectorIndex = 0;

  [[nodiscard]] int rowCount() const { return static_cast<int>(bookmarkStore.count()); }
  // The one the selection is on. Nothing in an empty list, or when the card does not give it, which is said.
  std::optional<Bookmark> readSelected();
  // What a star with no name shows. Reads the book's cache, and so runs under the render lock.
  std::string getDefaultTitle(const Bookmark& bookmark) const;
  void startRename();
  void deleteSelected();
  void leave();

 public:
  bool drawsBookText() const override { return true; }
  explicit StarredPagesActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, BookmarkStore& bookmarkStore,
                                std::shared_ptr<Epub> epub = nullptr)
      : Activity("StarredPages", renderer, mappedInput), epub(std::move(epub)), bookmarkStore(bookmarkStore) {}
  void onEnter() override;
  // Tap on a list row -> move the selection there; ActivityManager then synthesizes Confirm.
  ListRowTap::Result selectListRow(int index) override;
  // A swipe must not reach Left/Right, which are Rename and Delete here. Consumed without effect.
  bool pageList(ListPageDirection direction) override;
  void loop() override;
  void render(RenderLock&&) override;
};
