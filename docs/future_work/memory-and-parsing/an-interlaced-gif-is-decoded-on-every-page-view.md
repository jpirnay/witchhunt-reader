# An interlaced GIF is decoded on every page view

Part of [Memory and parsing](../memory-and-parsing.md).

**Accepted.** Interlaced GIFs have not been seen in a real book. The GIF converter writes no pixel cache for an
interlaced GIF, because its rows arrive in four passes and `PixelCache` takes rows top to bottom. Every draw of the
page decodes the GIF again. So does every look-ahead into the page: the image lane finds no cache, reports the page
incomplete and tries once more. Pillow writes interlaced GIFs by default, which is how the test book got one.

**Why it is accepted.** No real book has one yet. Of 179 distinct EPUBs on the maintainer's machine (the test corpus
and a personal library, census of 2026-12-02), 5 hold GIFs, 12 pictures in all, and none of them is interlaced. A
non-interlaced GIF is cached like any other picture.

**What it costs.** Seen on the X3 on 2026-12-02 (image decoder review, follow-up to C8), with a 420x260 interlaced GIF
in a two-chapter test book:

- Each attempt took 130-260 ms from the cache miss to the end of the decode. The book's archive was opened twice
  before the decode began.
- Showing the GIF's page decoded it 7 times.
- Showing the page before it decoded it 4 more times, all in the lane's look-ahead.

A full-page picture would cost several times as much.

**A second defect on the same path.** Each interlaced row is drawn to the one destination row it maps to. When CSS
enlarges the picture (`ChapterHtmlSlimParser.cpp`, "Display size from CSS width"), the destination rows in between
are never drawn, so the picture shows gaps. A non-interlaced GIF covers every destination row its source row spans.

**Where.** `GifToFramebufferConverter.cpp`, in `decodeToFramebuffer`:

- `caching = ... && !st->interlaced` turns the cache off.
- The `if (st->interlaced)` branch in the row callback maps each row to one destination row.

**Next step, if a real book shows one.**

1. Cover every destination row a source row spans, as the non-interlaced branch does.
2. Write each finished row into the cache at its own place. The four passes each run top to bottom, so on the card
   this means rewriting the cache's sectors about four times. That cost is paid once.

PNG's Adam7 answer (#996: draw only the last pass, each row twice) does not suit GIFs. GIFs are often line art, and
at 1:1 it would drop the 1-pixel lines on even rows.
