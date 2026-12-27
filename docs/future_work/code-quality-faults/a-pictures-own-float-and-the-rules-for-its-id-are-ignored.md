# A picture's own float and the rules for its id are ignored

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: after 2.60, not picked yet.

**Open.** Two gaps in how a book's style reaches a picture:
- A float on the picture itself (`<img style="float: left">`, or a class that floats it) is ignored. The picture stands
  alone and centred, and the text goes on below it. Only a float on a box around it works.
- A rule that names the picture by its id (`#logo { height: 2em }`) does not size or place it.

Found by reading the code (2026-12-27); not seen on a reader.

**Why it matters.** The layout is lost, never the text. Classes on the picture itself are common in books; rules by id
occur on title pages and for logos.

**Where.** `ChapterHtmlSlimParser::startElement()`, the part for pictures: the float is read only from `floatDepth_`,
and `resolvedImgStyle()` asks the stylesheet without the id. The host test `InlineImageTest` (`float: left` on
`icon.png`) fixes today's behaviour for the float. `docs/feature-comparison.md` says that it floats.

**Next step.** Decide on the float: follow the book, with the same limits on the size, and change the test; or keep it
and correct the document. For the id, use the element's own style, which has been worked out just before, and delete
`resolvedImgStyle()`. Both change the layout, so do them together, with one new `SECTION_FILE_VERSION`.
