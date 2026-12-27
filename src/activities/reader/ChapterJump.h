#pragma once

#include <optional>

#include "EpubNavigationTarget.h"

class Epub;
class Section;

// A jump to a chapter: from the chapter list, or by Next Section and Previous Section. The file the reader is in may be
// one that is still being laid out, and hold every chapter of the book: a chapter's page is then known once the build
// has come to it, and until then the target says where the reader is.
struct ChapterJump {
  int spine = 0;  // the file it leads to; the spine's size is the end of the book
  EpubNavigationTarget target;
  // The section the reader has goes on: it has the chapter's page, or its build comes to it.
  bool staysInSection = false;
  std::optional<int> page;  // in that section, where it is known

  // The contents entry the reader is in, -1 where the contents have none. nullopt while only the build can tell: a file
  // of several entries, and a target it has not come to. `section` is null while the file is not loaded.
  static std::optional<int> entryAt(const Epub& epub, int spine, const Section* section,
                                    const EpubNavigationTarget& target);
  // To `entry`, from the file `spine` loaded in `section`.
  static ChapterJump toEntry(const Epub& epub, int spine, const Section* section, int entry);
  // To the entry after or before `entry`, the one the reader is in (entryAt). To `entry` itself, forward, from a page
  // before its own: what a file has before the place its first entry names counts as that entry's. nullopt when it has
  // no page to go to. `restToCome`: `section` is of a file cut short, and entered anew it is laid out again, so its
  // chapters behind the cut are not passed. Without that the step goes on in the next file.
  static std::optional<ChapterJump> toNeighbour(const Epub& epub, int spine, const Section* section,
                                                const EpubNavigationTarget& target, int entry, bool forward,
                                                bool restToCome);
};
