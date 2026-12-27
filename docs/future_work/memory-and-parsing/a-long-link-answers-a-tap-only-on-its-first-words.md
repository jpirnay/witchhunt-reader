# A long link answers a tap only on its first words

Part of [Memory and parsing](../memory-and-parsing.md). Planned for: 2.61.

**Open.** On boards with a touch screen, only the words within a link's first 31 bytes react to a tap. That is about 31
Latin letters, 15 Cyrillic or Greek ones, or 10 Chinese characters. A tap on the rest of a longer link counts as a tap
on plain text.

The same search can also find the wrong place. A table that goes on over the page end repeats its header row at the top
of the next page. If a word there reads like the next link of that page, the word is taken for the link (links in tables:
#1439). A tap on it follows the link, and a tap on the link itself does not.

**Why it matters.** Links in a book's own table of contents or in an index are often longer than that, and nothing shows
which part reacts. The link itself works, also from the list of the page's links. Found by reading the code.

**Where.** The page keeps the start of the link's text (`FootnoteEntry::number`, `FOOTNOTE_NUMBER_LEN` in
`FootnoteEntry.h`). The reader looks for that text among the page's words to find where the link stands
(`src/components/LinkMarkerMatch.h`).

**Next step.** Store with each link which words of the page are its own: the first one and how many. That ends the case
of the header row too, as nothing has to be searched for. Changes the section's version, so best together with
[links beyond 64 a page](links-beyond-64-a-page-are-left-out.md), which changes the same record.
