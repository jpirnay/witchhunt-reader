#pragma once

#include <cstdint>
#include <ctime>
#include <string>
#include <vector>

#include "../Activity.h"
#include "ReadingStats.h"

class BookInfoActivity final : public Activity {
  const std::string filePath;

  // Metadata populated in onEnter
  std::string title;
  std::string author;
  std::string series;
  std::string seriesIndex;
  std::string description;
  std::string coverBmpPath;
  std::string loadError;
  bool loadSucceeded = false;
  size_t fileSizeBytes = 0;

  // Reading stats snapshot, populated in loadData() when this book has history.
  bool hasReadingStats = false;
  uint32_t statTotalSeconds = 0;
  uint8_t statProgress = 0;
  time_t statLastReadEpoch = 0;

  // Page 0 is the overview: the cover, the details and as much of the description as fits under them. Where that is not
  // all of it, the pages after it hold the whole description, under the title and the author alone. loop() turns the
  // pages and render() counts them, each a single aligned int.
  int page = 0;
  int pageCount = 1;
  std::vector<std::string> descLines;  // the description wrapped for those pages; empty while the overview holds it all

  // Where a description page's parts go. The overview asks too, for how many lines such a page takes.
  struct DescriptionLayout {
    std::vector<std::string> title;
    std::vector<std::string> author;
    int titleY = 0;
    int authorY = 0;
    int ruleY = 0;
    int textY = 0;
    int linesPerPage = 0;
  };

  static std::string formatFileSize(size_t bytes);
  void renderLoading();
  void loadData();
  DescriptionLayout layOutDescriptionPage() const;
  void renderDescriptionPage(int shownPage);
  void drawHints(int shownPage);
  void nextPage();
  void previousPage();

 public:
  bool drawsBookText() const override { return true; }
  explicit BookInfoActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::string filePath)
      : Activity("BookInfo", renderer, mappedInput), filePath(std::move(filePath)) {}

  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;
};
