# Quotation marks around `<q>` ignore the book's CSS

Part of [Memory and parsing](../memory-and-parsing.md). Planned for: 2.61.

**Open.** Since 2.60 a `<q>` gets its quotation marks from the reader. A book that switches them off in its CSS, or
writes its own, then shows marks it does not want, or two pairs.

**Why it matters.** No book is known to do it. Found while the marks were built.

**Where.** `<q>` in `ChapterHtmlSlimParser.cpp`. `CssParser` reads neither `quotes` nor `content` on `q:before` and
`q:after`.

**Next step.** Read `quotes: none` and an empty `content` there, and leave the marks out.
