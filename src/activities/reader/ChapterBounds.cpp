#include "ChapterBounds.h"

#include <Epub.h>

ChapterBounds ChapterBounds::of(const Epub& epub, const int toc, const int spine) {
  ChapterBounds bounds;
  bounds.toc = toc;
  bounds.first = bounds.last = spine;
  // Without a TOC that names at least a quarter of the files there is no chapter list to group
  // them by (and getTocIndexForSpineIndex may already be answering one chapter per file).
  if (toc < 0 || !epub.hasReliableToc()) return bounds;
  const int first = epub.getTocItem(toc).spineIndex;
  if (first < 0 || first > spine) return bounds;
  // A file holding several entries shares its pages between them. That is the per-page TOC lookup's business
  // (Section::getTocIndexForPage), not a run of whole files, so the counter stays per spine there. A file's only entry
  // has all of its pages, those before its anchor too: that is most often the top of the file (#1463).
  // The entry is the file's first for the file itself and its last for one that goes on with it: asked both ways, so
  // that the two count alike.
  if (toc + 1 < epub.getTocItemsCount() && epub.getTocItem(toc + 1).spineIndex == first) return bounds;
  if (toc > 0 && epub.getTocItem(toc - 1).spineIndex == first) return bounds;

  // A file with no TOC entry of its own inherits the one before it (BookMetadataCache), so the
  // chapter is the file the entry points at plus the run of inheritors after it. Walking forward by
  // spine rather than to the next TOC entry's spine also survives a TOC out of reading order.
  const int spineCount = epub.getSpineItemsCount();
  int last = spine;
  while (last + 1 < spineCount && epub.getTocIndexForSpineIndex(last + 1) == toc) {
    ++last;
    if (last - first + 1 > MAX_FILES) return bounds;
  }
  if (last - first + 1 > MAX_FILES) return bounds;
  bounds.first = first;
  bounds.last = last;
  return bounds;
}
