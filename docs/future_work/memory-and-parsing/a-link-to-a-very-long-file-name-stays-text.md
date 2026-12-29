# A link to a very long file name stays text

Part of [Memory and parsing](../memory-and-parsing.md). Planned for: 2.61.

**Open.** A page keeps 95 bytes of a link's address (`FOOTNOTE_HREF_LEN`, `lib/Epub/Epub/FootnoteEntry.h`). A longer one
is kept with its escapes decoded (`FsHelpers::fitHref`), which makes a Chinese character three bytes instead of nine. One
that is still too long gets no entry: its words stay on the page, underlined, but cannot be tapped and are not in the
list of links. The log says "footnote href length", and the chapter is marked as simplified.

With `../Text/` before the name and `.xhtml#note12` after it, a name of 24 Chinese characters or 37 Cyrillic letters
fits.

**Why it matters.** Little is known. None of the 2,356 links inside a book in the test books and *Through the Brazilian
Wilderness* has 96 bytes or more. Few of those books are in Chinese or Russian, and most are small ones made for a test.

**Next step.** None planned. Two ways were looked at:
- **A longer field.** Every link of a page has one, up to 64 a page, and a page is read into memory with all of them:
  twice the length is 6 KB more for a full page, for all books. No.
- **The chapter's number instead of its name.** It has no limit, but someone must look the name up in the book's list of
  chapters, which is on the card, for each such link while the page is laid out. The contents page of a novel can have
  1,700 of them. Only worth it with an answer that several links share, as
  `FootnotePreviews::Lookup::resolveTargetSpine` keeps for the note file; on a contents page each link names another file.
