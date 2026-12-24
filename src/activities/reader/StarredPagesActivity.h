#pragma once

#include <Epub.h>

#include <memory>
#include <vector>

#include "../Activity.h"
#include "BookmarkStore.h"
#include "util/ButtonNavigator.h"

class StarredPagesActivity final : public Activity {
  std::shared_ptr<Epub> epub;  // nullptr for TXT files
  BookmarkStore& bookmarkStore;
  ButtonNavigator buttonNavigator;
  int selectorIndex = 0;

  std::string getItemTitle(int index) const;
  // The page of a star that shows its chapter: beside the title, where a long one cannot push it off the row.
  std::string getItemValue(int index) const;
  // What a star with no name shows. Reads the book's cache, and so runs under the render lock.
  std::string getDefaultTitle(int index) const;
  void startRename();
  void deleteSelected();

 public:
  bool drawsBookText() const override { return true; }
  explicit StarredPagesActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, BookmarkStore& bookmarkStore,
                                std::shared_ptr<Epub> epub = nullptr)
      : Activity("StarredPages", renderer, mappedInput), epub(std::move(epub)), bookmarkStore(bookmarkStore) {}
  void onEnter() override;
  void onExit() override;
  // Tap on a list row -> move the selection there; ActivityManager then synthesizes Confirm.
  ListRowTap::Result selectListRow(int index) override;
  // A swipe must not reach Left/Right, which are Rename and Delete here. Consumed without effect.
  bool pageList(ListPageDirection direction) override;
  void loop() override;
  void render(RenderLock&&) override;
};
