#pragma once

#include <Epub/Page.h>
#include <Epub/PagePreview.h>

#include <algorithm>

// How a page starts, for the search of its place in the chapter (PagePreviewFinder).
struct PageStart {
  // Starts::LinePicture: the picture stands before the words of the page's first line. Or after them, for a line can
  // read from the right.
  PagePreviewFinder::Starts starts = PagePreviewFinder::Starts::Other;

  PageStart() = default;
  explicit PageStart(const Page& page) {
    const PageLine* line = nullptr;
    for (const auto& element : page.elements) {
      const PageElementTag kind = element->getTag();
      if (kind == TAG_PageBox) continue;  // drawn behind what it holds, which comes after it
      if (line != nullptr) {
        // The pictures of a line come right after it.
        if (kind != TAG_PageImage || !static_cast<const PageImage&>(*element).isInLine()) return;
        if (isBesideWords(*line, element->xPos)) starts = PagePreviewFinder::Starts::LinePicture;
        continue;
      }
      if (kind == TAG_PageTable) starts = PagePreviewFinder::Starts::Table;
      if (kind != TAG_PageLine) return;
      starts = PagePreviewFinder::Starts::Text;
      line = static_cast<const PageLine*>(element.get());
    }
  }

  // The place found is after the picture the page's first line begins with: laid out from there, the page would not
  // have it.
  bool losesPicture(const PagePreview& found) const {
    return starts == PagePreviewFinder::Starts::LinePicture && found.afterLinePicture;
  }

 private:
  static bool isBesideWords(const PageLine& line, const int x) {
    const TextBlock* const words = line.getBlock();
    if (words == nullptr || words->wordCount() == 0) return false;
    // The list form: of two arguments std::minmax returns references, here to converted copies that are gone by then.
    const auto [left, right] = std::minmax({int{words->wordXpos(0)}, int{words->wordXpos(words->wordCount() - 1)}});
    return x < line.xPos + left || x > line.xPos + right;
  }
};
