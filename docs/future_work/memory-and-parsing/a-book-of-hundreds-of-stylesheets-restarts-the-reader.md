# A book of hundreds of stylesheets restarts the reader

Part of [Memory and parsing](../memory-and-parsing.md). Planned for: 2.61.

**Open.** The paths of all stylesheets of a book are held in memory, for a moment twice, and nothing asks first whether
there is room. On an X3 or X4 enough of them end in a restart, at every try to open the book for the first time.

**Why it matters.** By calculation 300 to 400 long paths. Project Gutenberg's Don Quixote (illustrated) has 264 short
ones, which come to 18 KB of the about 65 KB that are free then (calculated from the file, not run on a reader).

**Where.** `cssFiles` in `ContentOpfParser` and in `Epub` (`Epub.cpp`, "`cssFiles = opfParser.cssFiles`"),
`Epub::parseCssFiles()`.

**Next step.** First hand the list over instead of copying it, which halves the peak. Then write the paths to the card
as the parser finds them and compile one stylesheet after the other from there. No format changes.
