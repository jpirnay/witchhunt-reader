# Two files of a book with the same name, or names that differ only in case

Part of [Memory and parsing](../memory-and-parsing.md). Planned for: 2.61.

**Open.** An EPUB is a zip file, and there `ch1.xhtml` and `Ch1.xhtml` are two files. The reader takes the first entry
whose name matches, with or without regard to case, and it starts its search behind the entry found last. Asked three
times for `ch1.xhtml`, it found `Ch1.xhtml`, `ch1.xhtml` and `Ch1.xhtml` again. So a book could show the text or the
picture of the wrong one, and not the same one each time.

The very same name twice in one zip has the same cause: either of the two can be taken. In a copy-protected book the
list of encrypted files knows only the first, so the second would be shown as encrypted bytes. #1440 makes that list
and the chapter sizes agree on the first; a single lookup can still take the second.

**Why it matters.** Very rarely: no real book of either kind is known. The first case was run on a PC with a zip made
for it, the lookup only. The second was found by reading the code. Neither was seen on a reader. Both are older than
2.60.

**Where.** `ZipFile::lookUpOnce()` in `lib/ZipFile/ZipFile.cpp`. `matchEntryName()` tells an exact match
(`NameMatch::Exact`) from one in another case (`NameMatch::IgnoringCase`), but the walk ends at either.

**Next step.** End the walk at an exact match only, and keep the first one in another case for when there is none. The
match without regard to case has to stay: it opens a book whose pages spell a name in another case than the zip does.
Such a book then has its whole directory read for every file with such a name. The chapter sizes, read for all chapters
in one go, would have to ignore case too, or a long book pays that once per chapter. Measure it on a book with some
1,700 chapters, on an X3. A book whose names are right pays nothing. For the same name twice this is not enough: there
the lookup has to decide for the first one, wherever it starts.
