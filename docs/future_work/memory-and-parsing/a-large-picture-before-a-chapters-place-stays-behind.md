# A large picture before a chapter's place stays behind

Part of [Memory and parsing](../memory-and-parsing.md). Planned for: 2.61.

**Open.** Where the place a contents entry names lies in a paragraph that begins with a large picture, the page break
comes after the picture. The jump from the contents then opens on the text, and the chapter's opening picture is on the
page before. Small pictures in the line go along (#1377).

**Why it matters.** Seen on test pages only; no book is known.

**Where.** `ChapterHtmlSlimParser::breakPageBeforeTocAnchor()`.

**Next step.** Take a picture placed since the paragraph began along to the new page. Changes the section's version.
