# A picture without a description can vanish without a word

Part of [Memory and parsing](../memory-and-parsing.md). Planned for: 2.61.

**Open.** A picture that the reader cannot show, because its file is missing, damaged or of a kind it does not know, is
replaced by its description: "[Image: ...]". Without a description nothing is drawn, and nobody learns that a picture
belongs there. The same holds for a picture in a table. Found by reading the code.

**Why it matters.** Many books give no descriptions. A drawing or a formula that is missing without a word can make the
text around it hard to follow.

**Where.** `ChapterHtmlSlimParser::startElement()`, `handleImageFallback` ("No alt text, skip."), and `nameTableImage()`
for a table (`lib/Epub/Epub/parsers/ChapterHtmlSlimParser.cpp`).

**Next step.** Draw "[Image]" there, with a host test. Not for `alt=""`: a book marks pure decoration that way, and the
parser has to tell it from a missing `alt` first. It changes the layout, so it needs a new `SECTION_FILE_VERSION`.
