#pragma once

#include "Epub/Page.h"
#include "Epub/PagePreview.h"

// What the page starts with, as the reader asks it (a frame around it is drawn first).
inline PagePreviewFinder::Starts startsWith(const Page& page) {
  for (const auto& el : page.elements) {
    if (el->getTag() == TAG_PageBox) continue;
    if (el->getTag() == TAG_PageLine) return PagePreviewFinder::Starts::Text;
    if (el->getTag() == TAG_PageTable) return PagePreviewFinder::Starts::Table;
    return PagePreviewFinder::Starts::Other;
  }
  return PagePreviewFinder::Starts::Text;
}
