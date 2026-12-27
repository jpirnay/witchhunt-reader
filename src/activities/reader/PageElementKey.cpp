#include "PageElementKey.h"

#include <string_view>

namespace {
// FNV-1a, with where the text ends: "ab c" is not "a bc".
uint32_t hashText(uint32_t hash, const std::string_view text) {
  for (const char c : text) hash = (hash ^ static_cast<uint8_t>(c)) * 16777619u;
  return hash * 16777619u;
}

uint32_t hashWords(uint32_t hash, const TextBlock& line) {
  for (uint16_t i = 0; i < line.wordCount(); ++i) hash = hashText(hash, {line.wordText(i), line.wordTextLen(i)});
  return hash;
}
}  // namespace

PageLook::PageLook(const Page& page, const PageElementKey& key) {
  const auto see = [&](const PageElementTag kind, const uint32_t hash) {
    const bool top = first.kind == 0;
    if (top) first = {kind, hash};
    last = {kind, hash};
    if (found) {
      found->last = false;
    } else if (last == key) {
      found = LayoutPreviewPages::Found{0, top, true};
    }
  };
  constexpr uint32_t kStart = 2166136261u;
  for (const auto& element : page.elements) {
    const PageElementTag kind = element->getTag();
    switch (kind) {
      case TAG_PageBox:
        break;
      case TAG_PageLine:
        see(kind, hashWords(kStart, *static_cast<const PageLine&>(*element).getBlock()));
        break;
      case TAG_PageImage:
        see(kind, hashText(kStart, static_cast<const PageImage&>(*element).getImageBlock().getImagePath()));
        break;
      case TAG_PageHR:
        see(kind, kStart);
        break;
      case TAG_PageTable:
        for (const TableRow& row : static_cast<const PageTableFragment&>(*element).getRows()) {
          uint32_t hash = kStart;
          for (const TableCell& cell : row.cells) {
            for (const auto& line : cell.lines) hash = hashWords(hash, *line);
            for (const auto& image : cell.images) hash = hashText(hash, image->getImagePath());
          }
          see(kind, hash);
        }
        break;
    }
  }
}
