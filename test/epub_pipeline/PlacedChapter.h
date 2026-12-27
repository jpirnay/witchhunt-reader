#pragma once

#include <gtest/gtest.h>
#include <unistd.h>

#include <filesystem>
#include <string>
#include <vector>

#include "Epub/Page.h"
#include "Epub/Section.h"
#include "Epub/blocks/ImageBlock.h"
#include "GfxRenderer.h"
#include "PipelineRunner.h"
#include "SyntheticBook.h"

// A book of one chapter with the body a test gives it, and where its pictures, tables, rules, frames and lines stand.

struct Placed {
  std::string name;
  int page = 0;
  int x = 0;
  int y = 0;
  int width = 0;
  int height = 0;
  int textHeight = 0;  // of a line: its first word's, by which a heading is told from a paragraph
};

struct PlacedChapter : testing::Test {
  std::filesystem::path work;
  int books = 0;
  pipeline_harness::Profile profile;
  std::vector<Placed> pictures;  // of the last shown(), outside tables
  std::vector<Placed> blocks;    // its tables and rules
  std::vector<Placed> frames;    // the frames around them
  std::vector<Placed> lines;     // its lines of text, each under its words, from the first to the end of the last
  int pages = 0;                 // how many it has
  int emptyPages = 0;            // and how many of them with nothing on them
  bool degraded = false;         // the last shown()'s chapter waits for a build with more memory
  bool cut = false;              // and it ends before the book's does
  std::string language = "en";

  void SetUp() override {
    work = std::filesystem::temp_directory_path() / ("epub_placed_" + std::to_string(getpid()) + "_" +
                                                     testing::UnitTest::GetInstance()->current_test_info()->name());
    std::filesystem::remove_all(work);
    std::filesystem::create_directories(work);
  }
  void TearDown() override { std::filesystem::remove_all(work); }

  static void addWords(std::string& out, const TextBlock& line) {
    for (uint16_t w = 0; w < line.wordCount(); ++w) {
      const bool first = out.empty() || out.back() == '|' || out.back() == '/' || out.back() == '}';
      if (!first && !(w > 0 && line.wordContinues(w))) out += ' ';
      out += line.wordText(w);
    }
  }

  // What the chapter shows, in the order of its pages: a line as "words/", a grid row as "one|two/", a picture as
  // "{AAA}", by its alt text.
  std::string shown(const std::string& body) {
    std::string out;
    pictures.clear();
    blocks.clear();
    frames.clear();
    lines.clear();
    emptyPages = 0;
    const std::vector<SyntheticFile> files = {
        {"a.png", "image/png", syntheticPngHeader(60, 40)}, {"b.png", "image/png", syntheticPngHeader(70, 50)},
        {"c.png", "image/png", syntheticPngHeader(80, 60)}, {"tall.png", "image/png", syntheticPngHeader(100, 300)},
        {"broken.png", "image/png", "no picture"},          {"x.svg", "image/svg+xml", "<svg/>"}};
    const std::string epub = syntheticBook(work, books, body, files, language)->getPath();
    const std::string cache = (work / ("cache" + std::to_string(books++))).string();
    int pageNumber = -1;
    EXPECT_TRUE(pipeline_harness::forEachPage(
        epub, cache, profile, [&](int, const Section& section, const Page& page, GfxRenderer& renderer) {
          ++pageNumber;
          if (page.elements.empty()) ++emptyPages;
          degraded = section.isImageHeaderDegraded();
          cut = section.isTruncatedCache();
          for (const auto& element : page.elements) {
            if (element->getTag() == TAG_PageLine) {
              const auto& line = static_cast<const PageLine&>(*element).getBlock();
              if (line && line->wordCount() > 0) {
                std::string words;
                addWords(words, *line);
                const int fontId = profile.fontId;
                const auto first = line->wordBox(renderer, 0, fontId, element->xPos, element->yPos);
                const auto last = line->wordBox(renderer, line->wordCount() - 1, fontId, element->xPos, element->yPos);
                lines.push_back(
                    {words, pageNumber, first.x, element->yPos, last.x + last.width - first.x, 24, first.height});
                addWords(out, *line);
                out += '/';
              }
            } else if (element->getTag() == TAG_PageImage) {
              const auto& image = static_cast<const PageImage&>(*element).getImageBlock();
              out += "{" + image.getAltText() + "}";
              pictures.push_back({image.getAltText(), pageNumber, element->xPos, element->yPos, image.getWidth(),
                                  image.getRenderedHeight()});
            } else if (element->getTag() == TAG_PageHR) {
              blocks.push_back({"rule", pageNumber, 0, element->yPos, profile.viewportWidth, 1});
            } else if (element->getTag() == TAG_PageBox) {
              const auto& box = static_cast<const PageBox&>(*element);
              frames.push_back({"frame", pageNumber, element->xPos, element->yPos, box.getWidth(), box.getHeight()});
            } else if (element->getTag() == TAG_PageTable) {
              const auto& table = static_cast<const PageTableFragment&>(*element);
              blocks.push_back(
                  {"table", pageNumber, element->xPos, element->yPos, table.getTotalWidth(), table.getTotalHeight()});
              for (const auto& row : static_cast<const PageTableFragment&>(*element).getRows()) {
                for (size_t c = 0; c < row.cells.size(); ++c) {
                  if (c > 0) out += '|';
                  for (const auto& line : row.cells[c].lines) addWords(out, *line);
                  for (const auto& image : row.cells[c].images) out += "{" + image->getAltText() + "}";
                }
                out += '/';
              }
            }
          }
        }));
    pages = pageNumber + 1;
    return out;
  }

  // Everything of the last shown() stands on its page, whole, and no page is empty.
  void expectOnThePages() const {
    EXPECT_EQ(0, emptyPages);
    for (const auto* placed : {&pictures, &blocks, &lines, &frames}) {
      for (const Placed& it : *placed) {
        EXPECT_GE(it.y, 0) << it.name << " on page " << it.page;
        EXPECT_LE(it.y + it.height, profile.viewportHeight) << it.name << " on page " << it.page;
      }
    }
  }

  // No two pictures, tables or rules of a page over one another.
  void expectApart() const {
    std::vector<Placed> all = pictures;
    all.insert(all.end(), blocks.begin(), blocks.end());
    for (size_t i = 0; i < all.size(); ++i) {
      for (size_t j = i + 1; j < all.size(); ++j) {
        const Placed& a = all[i];
        const Placed& b = all[j];
        if (a.page != b.page) continue;
        const bool apart =
            a.x + a.width <= b.x || b.x + b.width <= a.x || a.y + a.height <= b.y || b.y + b.height <= a.y;
        EXPECT_TRUE(apart) << a.name << " at " << a.x << "," << a.y << " and " << b.name << " at " << b.x << "," << b.y;
      }
    }
  }
};
