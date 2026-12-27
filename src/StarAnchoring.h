#pragma once

#include <BuildArena.h>
#include <Epub.h>
#include <Epub/Section.h>

#include <cstdint>
#include <memory>
#include <optional>

#include "BookmarkStore.h"
#include "activities/reader/EpubProgressRecord.h"

// Starred EPUB pages through a relayout, by the route KOReader sync takes. A star names its page's first text with the
// KOReader XPath, as a push does (ChapterXPathIndexer::findXPathForVisibleOffset), and finds that text again in
// another layout from the XPath, as a pull does (ChapterXPathIndexer::findProgressForXPath, then
// Section::getPageForVisibleTextOffset). No mapping of its own: both directions are the sync's mappers.
//
// Each mapping parses the chapter's XHTML once, which is idle-time work on the X3 (the reader's stepStarredPages()).
// What they turn into, the visible-text offset of the page's start, is kept with the star (StarAnchor::offset), so a
// relayout or a jump parses nothing while the section format it was counted under stands. `scratch`, where given, is
// a lent region the parse works in instead of the heap (ChapterXPathIndexer): the reader on the X3 has been measured
// with less contiguous heap than the inflate ring's 32 KB.
namespace StarAnchoring {

// The star's text offset while it can be trusted: counted under the section format this firmware has. Under another
// format the count may differ, and the XPath finds the text again (parse(), textOffset()), which refreshes it. A
// star with no XPath, or one that does not resolve, goes by the old count.
std::optional<uint32_t> knownOffset(const StarAnchor& anchor);

// Which of the pages of pictures before its text the star is on, if any: what the offset alone does not say.
EpubProgressRecord::PicturePage pictureOf(const StarAnchor& anchor);

// The anchor a new star on `page` of `section` gets: the section's layout, its page count once the build is done (0
// while it runs), and where the page's text starts, by the section's table or the running build. The XPath is left to
// parse().
StarAnchor forPage(const Section& section, int page);

// The part that parses nothing: `section`'s spine's stars counted in another layout whose text offset is known (or,
// for one made while that layout was being built, the table gives, with the pictures before it) move onto the page
// holding it, and bookmarks from older firmware are anchored where they are, their text to be named. `section` must be
// complete: loaded, or built to the end.
enum class Settled : uint8_t {
  None,    // nothing left to do
  Some,    // on the card; of very many, the rest are for the next call
  LookOn,  // none found yet that can move, and the time for one call is up
};
// `from`: the star to go on with; 0 when the chapter, its layout or the bookmarks are not those of the last call.
Settled settleSome(BookmarkStore& store, const Section& section, int spineIndex, size_t& from);
// The same for a caller with time, from the first star on: whether anything changed.
bool settleKnown(BookmarkStore& store, const Section& section, int spineIndex);

// After store.load(): of a text file, every star without a name is owed one, a second time if need be. Many are moved
// there at once (TxtStateMigration), and one that got its page before its name looks like one tried before, in a
// chapter with no text. A text file has none of those.
void oweNames(BookmarkStore& store, const Epub& epub);

// A star that takes one parse of its chapter.
struct Owed {
  BookmarkStore::Star star;
  bool isName;  // a new star, whose text is to be named; else one of the chapter shown whose XPath is to be resolved
};
// The first there is: a star of `spineIndex` counted in another layout than `section` (when given) with only its XPath
// to go by, else a new one. Reads the bookmarks only, so a caller lends memory for a parse only when one is coming.
std::optional<Owed> owed(const BookmarkStore& store, const Section* section, int spineIndex);

// That parse. `store` and `section` are the ones owed() was asked with. False when it is owed as before, after a
// chapter that could not be read or a change the card did not take: not to be tried again right away.
bool parse(BookmarkStore& store, const Owed& owed, const std::shared_ptr<Epub>& epub, const Section* section,
           BuildArena* scratch = nullptr);

enum class Work : uint8_t {
  None,     // nothing owed
  Cheap,    // stars moved from offsets already known: no parse
  Parsed,   // one chapter parsed; more may be owed, for a later call
  Refused,  // parse() said false
};
// settleKnown() when `section` is given, and when it had nothing to do, owed() and parse(). For the tests, and for a
// caller that need not choose where a parse works.
Work step(BookmarkStore& store, const std::shared_ptr<Epub>& epub, const Section* section, int spineIndex,
          BuildArena* scratch = nullptr);

// Where the text of `star`, one of the store's, starts, for a jump to it: what is known, else its XPath resolved (one
// chapter parse; none without an XPath), else its offset of another section format. What it finds is kept with the
// star. nullopt: none of them; the jump then goes by the page number.
std::optional<uint32_t> textOffset(BookmarkStore& store, const BookmarkStore::Star& star,
                                   const std::shared_ptr<Epub>& epub, BuildArena* scratch = nullptr);

}  // namespace StarAnchoring
