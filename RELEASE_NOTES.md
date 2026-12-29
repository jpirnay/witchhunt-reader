# Release Notes

User-facing changes only. Full commit history is in git log.

## 2.60 — 2026-12-31

**Our biggest release yet: books open faster, your place and bookmarks are better protected, and EPUB, text and Markdown
share one reader. X4 Pro, X4 Classic, Murphy M3, BOOX Picco and EEGO A4: one Full install brings the full speed.**

Read the upgrade notes at the end of this section before you update.

### Reading Profiles

- **A set of reading settings with a name, shared by as many books as you like** (#1276): one for Chinese books and one
  for English ones, for example, each with its own font, size and line spacing. Change the profile, and all its books
  change. Set up a book the way you like it, then choose **Save to Profile** on the **Settings** tab of the reader menu.
  Up to 8 profiles. See the [guide](docs/user-guide/reading.md#reading-profiles).
- **A profile can be the default** for a file type, a language or both, so its books need no picking. Chinese, Japanese
  and Korean have a second default for books whose pages turn right to left.
- **Applies to** on the Layout tab says where a change goes: to this book, to all books, or to the book's profile.
- **Next Profile** can be set to any button or gesture.

### Text and Markdown files

- **`.txt` and `.md` files open in the EPUB reader** (#1207). They get chapters and a table of contents, the reader font
  and the Layout tab, search, the dictionary, settings for each book and, new for Markdown, bookmarks. Your place and
  the bookmarks of your text files are carried over at the first open.
- **Large text files are ready sooner.** On an X3 a 1 MB text was laid out in the background for 63 s; it now takes 3.4 s,
  and a page turn 0.86 s instead of 1.17. The first page comes 0.2 to 0.5 s later than before.
- **Old text files in another encoding** (GBK, Big5, Shift_JIS, Windows-1250 and others) are converted to UTF-8 by the
  File Manager in the browser, at the upload or on the card. The reader says so when it cannot read one. Files with the
  line ends of an old Mac, or with none, are recognised too (#1330).
- **Text files that a broken download padded with zero bytes** open up to where their text ends (#1310).

### Fonts and layout

- **A change on the Layout tab shows at once.** Only the open page is laid out again, and the bars fold to the row you
  press, so you see the text you are changing. One step takes under 0.8 s on the X3 instead of 6.2 deep in a long chapter,
  and 1.3 s on the EEGO A4 instead of 7.3.
- **Characters your font lacks are drawn in Noto Sans** instead of being dropped or replaced (#1248). For Greek, Hebrew,
  Arabic, Chinese and other scripts, choose a font from the card under **Settings → Reader → Reader Font →
  Backup Font**. See the
  [guide](docs/user-guide/languages-and-fonts.md#backup-font-characters-your-font-lacks).
- **TrueType and OpenType fonts in steps of 1 pt**, from 8 to 26 (#1158).
- **Tables:** columns are as wide as their text needs, cells stand where the book aligns them, and a long word no longer
  runs over the next cell or off the page. Header cells that stand before a table's first row are shown, and a row that
  starts inside an unfinished cell no longer hangs the reader (#1309). A cell's lines follow your line spacing; at 80 and
  90 % they ran over the row below (#1315). A word the book's stylesheet sets in bold is no longer cut in two where its
  column could have the room (#1321). Rows have room for larger words, and a tall row under a repeated header no longer
  runs off the page (#1335).
- **Table headings are bold** (#1470), as in a browser, and a row or cell the book's stylesheet sets in bold or italics
  is too. Bold is wider: in a table that only just fitted, a long heading may now be cut in two.
- **Side notes that the book floats have their frame and shade** (#1470). They stand in the text's column, as before.
- **An indented poem line no longer breaks inside its first word** (#1470). In a narrow column or with a large font the
  indent now gives way.
- **The first line of a page is no longer short** after a page that ended beside a floated picture (#1470).
- **Links in a table can be followed** (#1439), by a tap and from the list of the page's footnotes. Many books have their
  contents in a table, and a tap there did nothing. The dictionary, the outline around a search hit and the page as a QR
  code take in the words of a table too.
- **A table cell keeps the lines the book gives it** (#1439). An address of three lines came out as one sentence. Hidden
  text no longer makes its column wider.
- **A chapter no longer ends at a table** whose rows the book keeps apart with line feeds (`white-space: pre` and its
  like), with text or with a second caption (#1455). Where a page ended behind such a row, the rest of the chapter was
  missing or the chapter lost the book's styles: for good on the readers with a large memory, while the X3 and X4 laid
  it out whole at a second try. Such text now stands between its two rows, not above them, and the line feeds no longer
  leave gaps and empty pages between its rows.
- **A link, a note or a contents entry opens the page its text stands on** (#1443). Where that text began a new page, in
  tables, and after many marks in one place, it opened the page before.
- **A picture that is a link** can be tapped on its own page (#1443). Its link was often on the next page's list instead.
  A picture larger than half the page takes no tap, so that you can still turn the page there; its link is in the list.
- **Links to files with long names** work (#1439), up to about 24 Chinese or 37 Cyrillic characters instead of 8 or 12. A
  folder with `%` or `#` in its name no longer breaks a book's pictures, styles and links, and a book that escapes the
  path of its own package file opens.
- **Text from right to left** that stands straight in a section or a list starts at the right (#1439).
- **Book styles:** `<b>`, `<i>`, `<em>` and their like follow all of the book's CSS; lists count in letters and roman
  numerals; every block of a centred passage is centred; a paragraph below a rule or a table no longer takes the look of
  the heading above it.
- **Text after a heading or a paragraph that has no tag of its own** starts on a new line, in its own style (#1434). It
  ran on in the line above, for example as a part of the heading.
- **The text of a style sheet or a script inside a chapter** no longer appears on the page, and the name shown for a
  picture that cannot be drawn stands on a line of its own (#1443).
- **A picture that the book sets apart from its text** (`float: none`) stands on its own instead of having the text run
  beside it (#1343). With **Reader Line Spacing** on **Book's Style**, text with `line-height: normal` gets the font's
  own spacing.
- **A chapter shows everything it holds** (#1377): every picture in a table cell, a floated picture with no text after
  it, and the quotation marks of `<q>`. A link to a place far down in a long file opens there instead of at its start.
- **A chapter starts where the contents say** (#1377), also behind an ornament or inside a paragraph.
- **The space around tables, rules and pictures is the book's** (#1377). Text stood right below a table, and a large
  space could push a picture onto a page of its own.
- **Numbers in the tables of Chinese and Japanese books stay whole** (#1377) wherever the columns fit on the page. The
  cause was found by notoriouslab.
- **Chapters and pictures with long Cyrillic or Chinese file names** are found (#1411). From about 62 Cyrillic letters
  or 41 Chinese characters on, such a chapter did not open. A picture in a page saved from the web is found behind any
  number of `data-` attributes.
- **A book with obfuscated fonts** opens also when such a font has a percent sign in its name or a very long path (#1415).
- **A book's language is recognised in more cases** (#1333): when it names several, when the tag has a line break in it,
  and with three-letter codes such as "hun". Such books were not hyphenated, or got no font and reading direction of
  their own.
- **Entries in the contents, links and notes open at the right place in more books** (#1333): places that old books mark
  with `<a name>`, several marks before one heading, and rows of a table opened the start of the file. A heading with
  such a mark in it stayed alone at the foot of the page before.
- **Chapters with tags in capitals** (`<P>`, `<BR>`) were one long paragraph or did not open. They read like any other.
- **Accents stored apart from their letter**, as macOS writes them, are joined for all Latin, Greek and Cyrillic letters.
- **Hebrew with vowels and accents:** two marks on the same side of a letter stand side by side instead of on top of each
  other.
- **Vertical Chinese:** ：；！？ stand upright and in their place (#1209), and ornaments above and below a heading stay
  in its column (#1158).
- **Chinese paragraphs are indented by two characters** where the book says nothing, and not twice where the text brings
  its own indent.
- **Pictures in books** have fewer stray dots in light and dark grays.
- **A card font too large for the font area** no longer restarts the reader when a chapter is laid out in one go, behind
  the "Indexing" message (#1306).
- **A card font replaced by another file of the same name** no longer leaves pages empty (#1462). The reader went on with
  its copy of the old file.

### Reading

- **Every press turns a page.** Two quick presses while the reader was busy turned one page.
- **Two quick page turns** with **Page Forward** set to a key of your choice could show a page with the number of the next,
  and restart the reader at the edge of a chapter (#1450).
- **Next and Previous Section** no longer get stuck where several entries of the table of contents share a page.
- **"Mark as read" lasts.** Leaving the book put its old position back.
- **Turning the reader twice in a row keeps your place** (#1316). Turned back while the chapter was still being laid out,
  it landed far ahead and saved that place. Starting or stopping Auto Turn could do the same.
- **A chapter that is still being laid out keeps your place** (#1346). A press of Next during "Indexing", after an update
  or a change of the font, could open the book tens of pages off or in the next chapter. A jump into such a chapter is
  saved too when you leave the book, or the reader goes to sleep, before it is ready.
- **While a chapter is still being laid out**, the status bar names the right chapter and keeps its page count, Next and
  Previous Section work, and messages such as the name of the next profile are shown (#1329).
- **While "Indexing" or a message such as "Empty chapter" stands on the screen**, the links and footnotes of the page
  before no longer work (#1450). A tap could open a link that was not there any more.
- **A KOReader sync right after a change of the text size, or after a jump to a bookmark or a search hit,** sends the
  place you are at, and one that is cancelled or fails no longer moves you (#1328, #1429). While the chapter was still
  being laid out, the page number of the old layout was sent and saved.
- **A KOReader sync right after a jump** to a chapter, a link or a printed page waits until the reader knows the page
  (#1448). It could send the start of the chapter; in a book that is one large file, many chapters back. If you close
  the book or the reader goes to sleep first, the place goes out with the next sync.
- **A place from another device** could open at the first paragraph of the chapter instead of its own, in books whose
  paragraphs are in a block of their own (many Calibre books, #1448).
- **A card error, or a server's answer without a percentage,** no longer makes a sync send or open a wrong place; the sync
  fails with a message instead (#1448).
- **A KOReader sync keeps the place you went back to** (#1347). With **Use furthest**, the reader's own older upload threw
  you forward again. A place from another device that is further on still wins.
- **A synced place that is only a percentage**, as a web reader or a Kobo sends it, opens at that share of the chapter
  (#1349). It could open far from it.
- **The KOReader sync screen shows no page number that does not exist** (#1372). After a jump by percent it said "Page
  6001/10000"; it shows the percentage until the chapter is laid out.
- **A long press on Confirm says why a book cannot be synced** (#1416): it is a text file, or no KOReader account is set
  up. It did nothing. Reported by notoriouslab.
- **A chapter cut off for want of memory** is laid out again at a later opening, instead of staying without its end
  (#1311). The page you left shows first; the better version is made while you read it, and the next page turn goes into
  it (#1441).
- **A chapter with an error in its markup** is shown up to the error (#1340). The last page before it was lost, with the
  rows of a table still open there, and a chapter with the error on its first page did not open. The text after the error
  stays missing.
- **A plain "&" or a character written as `&eacute;` no longer ends anything** (#1397). At "AT&T" the chapter ended, at
  "Q&A" the table of contents, and a book titled "Tom & Jerry" did not open. A picture whose description held such a
  character was missing.
- **Books whose file names are escaped inside the EPUB as well**, such as `das%20Kapitel.xhtml`, open whole (#1440).
  Chapters, the table of contents, styles, pictures and fonts with such names were missing. In some copy-protected books
  a chapter showed scrambled text, because its name was spelled in two ways or stood there twice.
- **A chapter keeps its pages until a better layout is on the card** (#1398). When laying it out again failed, or the
  power went, the pages were gone. A chapter without its book's style for want of memory was laid out anew at every
  entry.
- **A chapter the card does not take** says "SD card error" instead of "Empty chapter" (#1393). On a full card, a
  chapter could be kept without its links and page numbers.
- **A chapter that ends early says why** (#1432): little memory, an error in the book, or more than 10,000 pages. If it is
  the book's last chapter and its text goes on, the book is no longer taken for finished at the cut: the status bar
  stops at 99 %, and the finished-book screen does not come.
- **A book is no longer marked as read when its last chapter could not be opened** (#1453). If the reader said "Not
  enough memory" or "SD card error" there, Next took the book for finished, and your place was lost.
- **Your place is kept when a chapter does not fit into the memory** (#1453). On the X3 and X4 the reader could restart
  to free memory and then open the book at the start of that chapter.
- **A read that the card fails once no longer leaves a gap in a book** (#1420, #1423). A picture, the cover, the styles or
  a chapter's name was then missing for good, and a copy-protected book could show scrambled text.
- **A card error in the list of a book's pictures** no longer hangs the reader (#1437). It did so again each time the
  chapter was laid out.
- **A chapter spread over several files keeps its name** in the status bar, the bookmarks and the search (#1385). Next
  and Previous Section went back or skipped chapters there.
- **A book with thousands of chapters opens with little memory too** (#1387). Where it ran out, the reader restarted at
  every try. The sizes of a book's pictures stay on the card as well: 12 KB less in memory for 1,000 pictures (#1381).
- **Chapters made from a PDF** need less memory, by calculation up to 50 KB on the X3 and X4 (#1413). A chapter that
  runs out of it is cut short.
- **Putting the reader to sleep during a search in a book** no longer freezes it (#1356). No key was answered until a
  reset.
- **Books with long stylesheets** no longer restart the X3 and X4 at their first open (#1324). Where the memory does not
  reach for a book's styles, it opens without them and tries again at the next open. Up to 2.58, turning **Embedded
  Style** off avoided the restart. A stylesheet of about 40 KB or more was never used on these two readers; now it is
  (#1339). One longer than 128 KB was left out on every reader; its styles are read too (#1396).
- **Three causes of restarts while a chapter is laid out** are gone (#1322, #1325). With little memory left, splitting a
  word at the end of a line, Bionic Reading and the cells of a table took more without asking whether there was any. A
  table that had to be shown as paragraphs for want of memory gets another try at a later opening.
- **A page with only a picture stays on the screen** when you change the font or turn the reader, and when you open the
  book again after such a change (#1375). It went to the text after the picture. A bookmark set on a picture stays on it
  too (#1382); one from before the update does so once you set it again. A page that begins with one of several pictures in
  a row keeps that picture when you change the font or turn the reader (#1427).
- **The page counter counts the whole chapter in more books** (#1463, #1467). In a chapter split over several files it
  started again at 1 in the middle when the table of contents names a place in the file. Some books still count
  each file by itself.
- **A chapter without pages** shows no page counter (#1468). The status bar said "1/0"; the percentage of the book stays.
- **Your place is right after a change of the text size** (#1374), also when you switch the reader off at once. Until the
  chapter was laid out again, Home could show 0 % for the book.
- **The list of a page's footnotes** reads its texts from the card as you scroll (#1366). It held them all in memory, up
  to 15 KB on a page with many notes.
- **Footnote texts survive a power cut** while the reader collects them (#1388). The book had lost them until its cache
  was cleared.
- **Note texts in the page** (**Inline Footnote Previews**) come back when the card or the memory failed while the chapter
  was laid out (#1418). It kept its bare markers for good.
- **XTC books list all their chapters** (#1389). The list and Next Section ended at the 200th.
- **XTC books: Next Page and Skip 10 Pages Forward, given to a key or a gesture, reach the end of the book** (#1454), so
  that it can be marked as finished. They stopped at the last page.
- **Go to printed page works in EPUB 2 books too** (#1380), and the status bar shows their printed page numbers. Both
  came from EPUB 3 books only.
- **A printed page's number stands on the page where that page begins** (#1428). It could stand one page early, and **Go
  to printed page** landed there. Marks that some books write in another way are seen now.
- **Back from a link leads to the page you came from** (#1412), also after a change of the text size. From a page with
  only a picture it mostly led to another one.
- **A book in two versions**, such as one with flowing text and one with fixed pages, opens in the first, as the EPUB
  standard asks (#1425). It opened in the last.
- **The screen after a book's last page comes at once** (#1391). In a series it searched the folder for the next volume
  first, by calculation about 9 s for 30 books, and took no key meanwhile.
- **A book that shows its pictures by its own setting**, while **Images** suppresses them for all others, no longer reads
  each picture anew for every chapter (#1371).
- **The reader bars over a picture page** no longer let the picture shine through.
- **A font picked on the Layout tab** is kept when the reader goes to sleep or Home with the bars still open.
- **A bookmark is saved as soon as you set it** (#1348). It went to the card when the book was closed, and a restart, a
  crash or an empty battery before that lost every bookmark of the session.
- **A book can have as many bookmarks as you like** (#1431), up to 65,535 instead of 1,000. They stay on the card; held in
  memory, 600 of them nearly filled that of an X3. With 5,000, setting one takes about 2 s on the Murphy M3. A damaged
  bookmarks file is kept beside the new one, with `.unread` behind its name, and the reader says so.
- **A bookmark set while its chapter is still being laid out** stays with its text (#1404). When you closed the book or
  changed the text size before that was done, it could end up on another page.
- **The list of all bookmarks** has room for any number of books and bookmarks (#1390). From 1,000 books with bookmarks on
  it was empty, and by calculation, closing a book with several hundred bookmarks could restart the X3 and X4.
- **One percentage for the place in a book** (#1405): the sleep screen and the reader menu show the number of the status
  bar. The same page could say 15 % in one and 11 % in the other. 100 % no longer comes before the last page.
- **Bookmarks on Home** are named after their chapter instead of "Section 3".
- **Dictionary:** *dell'acqua*, *un'altra* and *lorsqu'il* find the word after the apostrophe, *they're* the word
  before it.
- **Murphy M3:** the chapter title in the status bar has more room, and the **[-]** and **[+]** buttons of the Layout tab
  take taps on their whole half, on every touch board.

### Faster

- **X3: a book's first open is about 2.4 s shorter** (*Pride and Prejudice*, a chapter of 55 KB, about 7 s before). Most of
  it comes from laying the chapter out while the first page is still being drawn. The X4 shares the part that does not
  depend on the screen.
- **T5 S3, X4 Classic and EEGO A4** lay a chapter out while its first page is drawn too: 4.8 s instead of 6.8, 1.9 instead
  of 3.9, and 2.1 instead of 2.9.
- **X4 Pro, X4 Classic, Murphy M3, BOOX Picco and EEGO A4 read their program memory over four lines instead of two.** That
  makes laying out a chapter 15 to 31 % faster. **It takes one Full install**, see the upgrade notes.
- **Page turns:** LilyGo T5 S3 1.28 s instead of 1.49, X4 Classic 0.81 instead of 0.89. The EEGO A4 goes from a menu to
  the page in 1.88 s instead of 2.15.
- **Waking up:** the BOOX Picco shows Home 0.3 s sooner after a tap of Power, the Murphy M3 almost 0.5 s and the EEGO A4
  0.2 s.
- **Books with many small pictures** no longer slow down while the reader prepares their pages in the background
  (#1465). Since 2.56, on FAT32 cards, it could write to the card dozens of times each time it looked for a picture. On
  an X3, the sixth page of a test book now takes 2.7 s to prepare instead of 19.5.
- **A page key no longer waits for all pictures of the next pages** (#1468). The reader prepares those ahead of time, and
  finished them all before it took the key: up to 5 s where they were many small PNG pictures. It now stops after the one
  it is at. A page whose own pictures are not ready yet still appears only once they are.
- **Taps no longer wait for pictures either** (#1469), on readers with a touch screen. While the reader prepared the
  pictures of the next pages, or covers on Home and in the file list, taps waited for seconds, and after three of them
  the next was lost. The reader now stops that work for a tap. One large PNG can still hold up a key or a tap.
- **Traditional Chinese and other `.cpfont` fonts too large for the font area** no longer show "Loading font" for 10 s at
  every open.

### Screen

- **X3: Thorough full refresh** (#1180). On some units whites darkened and turned mottled from 2.56 on. Menus and screen
  changes clean the screen thoroughly again, as up to 2.55. It takes about 2.2 s instead of 0.7; page turns stay as they
  are. If your X3 never showed this, **Settings → Display → Screen refresh → Thorough full refresh** gives the speed back.
- **X3: one full refresh after heavy use** (#1373). After many screen refreshes in a short time, the reader refreshes the
  whole screen once by itself when it has been left alone for 15 minutes. This needs **Time to Sleep** at more than 15
  minutes, or **Never**, and **Thorough full refresh** on, as it is by default.
- **X3 and X4 with a TrueType font:** pages no longer refresh slowly after a chapter was laid out with little memory,
  and the restart that could follow is gone (#1406).
- **Refresh Screen** in an EPUB works with the first press (#1373).
- **A long printed page label**, such as a whole sentence, ends in "…" (#1403). It ran over the title, the clock and the
  battery in the status bar.
- **The page under a sleep picture keeps its text size** (**Sleep Screen: Page overlay**, #1450). With **Normalize font
  size** on, a book whose text is not at 100 % was laid out once more when the reader went to sleep outside the book, for
  example on Home, and stood there smaller or larger than you read it.
- **Images set to Black & White: very light gray shows** as a few scattered dots (#1466), such as the pale beams of a
  lighthouse in a drawing. It came out white. On a scan whose paper is not white you may now see an even, light pattern.
- **GIF pictures are no longer too dark** with **Images** on Black & White, and in Dark Mode (#1466). Their grays were
  drawn black.
- **A PNG sleep picture is centred** like a BMP (#1468). One that was smaller than the screen, or had another shape, sat in
  the top left corner.
- **EEGO A4:** the warmth slider blends at low brightness too, and a brightness change that fails no longer leaves the
  light brighter than asked.
- **BOOX Picco:** the reading light no longer flashes at start with its slide switch off.
- **X3 and X4: smoothed text comes back in one more case** (#1442). After heavy work, the memory for it could be free and
  still be refused. The reader then went on without smoothed text, or restarted to tidy its memory.

### Power and battery

- **X4 on battery: Auto Turn no longer stops after a few pages** (#1203). The chip could fall asleep in the middle of
  reading the card. This affects other card reads on battery too.
- **X4 Pro: the chip sleeps while you read a page**, with the light on or off. One unit lost 6 % in a night of 9 hours on
  Home.
- **The other S3 boards wait at a lower clock.** How much battery that saves was not measured.
- **X4: the clock keeps time in sleep.** It ran up to 3 minutes fast in a night. After a power loss it shows `--:--`
  until the next sync instead of an old time.
- **X4 Classic: the battery percentage** follows its own battery instead of the X4 Pro's.
- **BOOX Picco: a tap of Power set to Sleep wakes the reader again** (#1157). Units with the AW32001 charger charge, and
  units with the FT6336U touch controller have touch. We have neither kind of unit:
  [tell us](https://github.com/jpirnay/witchhunt-reader/issues) if it does not work.
- **BOOX Picco: a unit with the AW32001 charger no longer stays without charge** (#1459, Free-Ink SDK #322). The
  charger's USB input could stay switched off: the battery kept dropping with the cable in, and no charging sign came
  up. Not tried on such a unit.

### Home, menus and languages

- **Traditional Chinese** (繁體中文) is the 32nd interface language (#1182), translated by a reader from Taiwan.
- **The Chinese interface texts** were read through and corrected by notoriouslab (#1435, #1460).
- **20 Greek and 21 Persian texts are shorter** (#1445), to make room for new ones;
  [tell us](https://github.com/jpirnay/witchhunt-reader/issues) if one reads wrong.
- **Dates in your language's own format**, such as "Do, 24.12.2026" or "2026/12/24(木)", on Home, in Weather and in the
  statistics.
- **Messages that were English in every language** are translated: "5m ago", the memory hint for a chapter, and the errors
  of updates, fonts, OPDS and KOReader Sync.
- **Reading time of every day** (#1188): **Days** in Reading Stats, or a tap on the chart; on the web page too.
- **X3, X4 and X4 Classic: Left and Right switch tabs** in the Settings, the reader menu and the statistics.
- **Sync Time** can be set to any button or gesture (#1142).
- **Lyra Tiles:** the clock opens Reading Stats.
- **Book Info** shows the picture that lies beside a book, as Home does.
- **A long description in Book Info** ends at a whole word after 1,000 letters (#1380). It was cut in the middle of a
  word, in Cyrillic or Chinese after half the text or less.
- **New and Authors** in the Library notice books you copied onto the card on a computer even when the copy kept its old
  file date, as copies on a Mac do. Until now only **Refresh library** found them.
- **Search all folders:** a book moved from the results goes into the folder you pick, also from a subfolder (#1354). It
  stayed where it was, and the message about it was painted over at once. A moved book keeps its row under the new path,
  a deleted one leaves the list, and such messages stay until you press a key.
- **The settings are called Font Family and Font Size** now, since they count for text files too.
- **Both searches in the file browser list every match** (#1395). **Search** ended at 1,024 and **Search all folders** at
  64. **Back** stops a search and shows what it has found so far, with a plus sign after the number.
- **The Library says when a list is not complete** (#1345, #1395): `2000+` for **New** and **Authors** on a card with more
  books, and a plus sign when a folder could not be read. Such a list looked like all there is.
- **More than 128 font families on the card:** the font list says that it is not whole (#1391). By calculation, about
  110 families could restart the X3; the reader now reads them one by one.
- **Paging back in a list shows every row** (#1360). In the Settings, the row before nearly every heading was passed over.
- **The Library's Recent tab lists a book once** (#1449), also when the card failed to read the list for a moment.
- **Sleep pictures of your own** are picked from a folder of any size, **Random** or **Sequential** (#1353). Several
  hundred of them could restart the X3 and X4 at every sleep. **Set Sleep** saves the picture you see, and when that fails
  you keep the one you had. **Sequential** starts once from the first picture after the update.
- **The book's details on the sleep screen** stand in their white, gray or black band on PNG pictures too (#1405). Black
  text lay straight on the picture and could not be read on dark parts.
- **A new cover shows on the sleep screen too** (#1452). After a cover was replaced or removed in the File Manager, the
  sleep screen kept the old one.
- **A cover with extra bytes at its end, or one that is cut short,** no longer keeps Home and the Library's Covers view
  busy (#1452). It and the covers behind it never appeared, and the battery drained while the screen stood open. The
  first kind is shown now; a book with a cut one has no cover picture.
- **"Connecting to saved Wi-Fi" no longer stays in the sleep picture** or on the page after waking (#1408), when a plugin
  uses Wi-Fi as the reader goes to sleep.
- **The statistics say when the card failed** (#1422) instead of "no data", which looked as if your reading times were
  gone. **Download backup** breaks off then (#1438); it saved a file with gaps that looked complete.
- **Weather keeps the last forecast when a new one cannot be fetched** (#1454) and says why in the bottom line. An error
  page took its place.
- **Holding Confirm while the keyboard's cursor is being moved** no longer changes the text, or clears it (#1454).
- **Questions and messages are shown whole** (#1313, #1326), on the small screen of the Murphy M3 and in languages with
  long words. A long title goes down a size before it is cut, and in System Information a value that does not fit beside
  its name stands below it. Held sideways, a question on the Murphy could lose its last answer.
- **Button labels and the Layout tab are readable in every language** (#1331): the four labels at the bottom of the
  screen share its width by need, so "Abbrechen" is whole where it ended in an ellipsis beside two empty boxes. On the
  Murphy M3, a few screens with four long labels still shorten one.
- **List rows, tabs and the buttons in the reader's bars show their whole text** (#1344), in every language and at every
  text size. A long label takes a second line, and a value that does not fit beside it stands below it. A setting you
  change at the foot of the screen stays in view. The longest screen titles are still cut on the Murphy M3 with large
  text.

### Files, Wi-Fi and updates

- **An update that does not start gives way to the version before it**, and the reader says so once. This works from the
  first update made with 2.60 on.
- **Settings and passwords survive a power cut** in the middle of a save.
- **The reader says when the card refuses a save** (#1426), once after each start. A changed setting, your place in a book
  or a bookmark was gone at the next start without a word. One card error no longer takes a book off Recent Books.
- **A power cut or a card error no longer damages other files** (#1363, #1379, #1402). When it came while a file was
  saved, renamed or deleted, another file could lose its content later, or the books behind it in the folder were gone
  from every list. On a full card, a new book could keep neither its place nor its bookmarks, and with exFAT the reader
  could hang at its next save. This does not repair a card that is damaged already: have a computer check it (on Windows
  `chkdsk /f`).
- **A book's place, bookmarks and settings stay** when the power goes or the card fails while the reader tidies that book's
  cache (#1364, #1370). For a copy-protected book, one failed read could delete them all.
- **A book sent again with other capital letters in its name**, such as `Dune.epub` over `dune.epub`, keeps its place,
  bookmarks and settings (#1383). So does one that you rename to `dune.epub.bak` and back.
- **When the card fails to give a file as the reader starts or a book opens**, the reader no longer begins that file anew
  (#1334, #1351). This holds for your settings, your accounts, your place in a book, a book's own settings, bookmarks and
  styles, the recent books and the buttons of your Bluetooth remotes. A file that stays unreadable is kept beside the new
  one, with `.unread` behind its name.
- **The File Manager deletes a folder with everything in it**, after telling you what it holds.
- **The File Manager opens folders with a percent sign in their name**, such as `100%` (#1327).
- **Every book that Optimize or the text converter replaces is kept** (#1327), with `.bak` behind its name, the next one
  with `.bak2` and so on. From the second time on, the replaced book was lost. The copies take room on the card: delete
  the ones you no longer need.
- **A power cut while Optimize or the text converter replaces a book** no longer makes it vanish from the lists (#1409). It
  was on the card only as `.bak`; now the next start gives it its name back.
- **Optimize keeps pictures with unusual names** (#1433), such as `zwei Bild.jpg`, and both of `x.png` and `x.jpg`. They
  were missing from the optimized book. One optimized before is not repaired. In the File Manager, rename it, for example
  to `Book.epub.old`, take `.bak` off the name of the original beside it, and optimize that one again: your place and your
  bookmarks stay. Deleting the book would delete them too. If you optimized it while uploading, the original is on your
  computer.
- **Optimize no longer breaks a book that holds a second package file** (#1447), for example one in two versions or one
  packed on a Mac. Such a book may not open any more: optimize its original again, as above.
- **Optimize keeps every picture of a drawing that holds more than one** (#1447). Only the first was left on the page.
  It also keeps a second picture or text on a cover page.
- **Books packed by some Windows programs**, with backslashes in their file names or in the addresses of their pictures,
  keep their pictures when they are optimized, and their details and fonts are found (#1447).
- **Retry after a dropped folder went up only in part** puts each file into its own subfolder, not all of them into the
  folder on screen (#1447). The other failed files stay listed after the retry of one.
- **An upload never replaces a file without asking** (#1395). When the reader could not list the folder, the web page sent
  the file over the one on the card.
- **A list of files that breaks off** is reported as an error, on the web page and over WebDAV (#1395). It looked complete,
  and a program that syncs could take the missing files for deleted ones.
- **The web page finds the files inside a book as the reader does** (#1414). With a space or a special character in their
  names, the Font Manager missed fonts, and the image picker did not know the cover and mixed up the order.
- **A file with a long name keeps it when you download it** in the File Manager (#1462). From about 62 Cyrillic letters
  or 41 Chinese characters on, it was saved as "download", without its ending.
- **Downloads go on where they broke off** instead of starting over.
- **Before sleep, the reader tries your other saved networks** when the last one is out of range (#1205), and a press of
  Power interrupts it and the KOReader sync.
- **A book downloaded from a catalog no longer replaces another one with the same name** (#1357), and no longer opens at
  that book's place with its bookmarks. It is saved as "Poems (1).epub", for example. A newer copy of the same book still
  takes the old one's place and keeps yours.
- **Find more by this author**, on the screen after a book's last page, no longer restarts the reader (#1362). It did
  with catalogs whose first page the reader had not kept from an earlier visit.
- **Catalogs with long lists open whole** (#1378), such as the author list of calibre-web. They ended after 2,000
  entries and, by calculation, could restart the X3 and X4. **Back** ends a page that is still loading.
- **Search in catalogs that ask for a login on every page** (#1454). It was missing there.
- **Borrowing a library book again** keeps the earlier loan until the new one is unlocked (#1361). After a wrong or
  cancelled passphrase, no loan was left that opened.
- **Phone hotspots on some mobile networks** let the reader through: every connection timed out there.
- **WebDAV:** an upload sent in pieces left an empty book, a `+` in a name became a space, and a folder moved into itself
  was lost.
- **A card without a partition table no longer looks empty after a restart** (X3, X4, T5 S3, EEGO A4 and Sticky, #1465).
  It could, once the reader had added a file to a main folder that already held some hundred files. Few cards are set up
  that way. We found this in a test on a computer; nobody has reported it.
- **USB Transfer** (X3, X4): deleting a book takes its place and bookmarks along, as on the web page. A new book under
  the same name used to open where the old one had been left.
- **USB Transfer lists every book on the card** (X3, X4, #1350). The list stopped at 500 books without saying so, and a
  book with a very long file name stood in it without a name.
- **USB Transfer says when a book was not saved** (X3, X4, #1451). If the card was full at the very end of the transfer,
  the computer was told that all went well, but the book was not on the reader.
- **The USB Drive screen can be left at the first press** (#1452, #1458). While it waited for a computer, Back, Exit and
  the swipe to Home mostly did nothing; it closed by itself after five minutes. A tap on **« Back** and a double press of
  Confirm did nothing at all.
- **A KOReader sync server that answers with a long web page** no longer restarts the X3 and X4 (#1341). A wrong server
  address could do that at every sync; the reader now asks you to check it.
- **A reader on the cable answers again after the computer was on standby** (#1308). Flashing and USB Transfer found it
  silent until you pulled the cable.
- **A rename can change only capital letters**, such as `dune.epub` to `Dune.epub`. If the power fails in the middle of it,
  the file has its old name back at the next start (#1307).
- **A wrong Wi-Fi password** says "Authentication failed", and on touch boards a tap on **[abc]** shows what you typed.
- **The login page of an open network is offered** (#1454), as in a hotel. The reader looked for one only after a typed
  password. Joining such a network takes longer when it has no internet, for example a hotspot used for File Transfer.
- **Wi-Fi:** the reader says when no ninth network fits instead of asking to save it and keeping nothing (#1389). After
  a failed join with a saved password, Back returns to the list (#1367).
- **Sync Time:** Retry works after a failure (#1367).
- **A settings file of more than 50,000 bytes** is kept beside the new one (#1389). The next save wrote the defaults
  over it.
- **An update of a plugin keeps what the plugin has saved** (#1399). You had to sign in again, and a plugin you had
  switched off was on again. When the power goes during the update of a plugin, a font or a language pack, the one from
  before is put back.
- **A plugin's waiting events**, such as reading positions still to be sent, stay when memory is short (#1449). After a
  part of them was sent, the rest could be deleted unsent.
- **A good download is no longer called damaged when the card fails once** (#1444), be it a font, a language or a
  hyphenation pack. A cover beside a book and a font inside one are no longer kept half read.
- **Deleting an XTC, TXT or Markdown book** leaves no folder behind when a plugin sends your reading sessions (#1400).
  Folders left before go with **Settings → System → Clear Reading Cache**.
- **Bluetooth remotes that report only presses** have every press counted (#1369). The reader recognises such a remote
  after two presses of one button and remembers it. We have none here:
  [tell us](https://github.com/jpirnay/witchhunt-reader/issues) if yours misses a press or adds one.
- **Bluetooth keyboards** that send the same byte in every report, such as the Keychron K2 HE, no longer press keys on
  their own.

### Upgrade notes

- **Five devices need one Full install, because their boot loader changed.** Without it everything works, but chapters are
  laid out no faster than the boot loader allowed before. An update over Wi-Fi or from the card replaces the firmware only.

  | Device | Full install for 2.60 | Chapter laid out, before → after |
  | --- | --- | --- |
  | Xteink X4 Pro | **once** | 3.65 → 2.5 s |
  | Murphy M3 | **once** | 3.4 → 2.4 s |
  | BOOX Picco with Witch Reader's partition table | **once** | 2.65 → 1.85 s |
  | EEGO Reader A4 | **once** | 3.8 → 2.9 s |
  | Xteink X4 Classic | **once** | 4.5 → 3.8 s |
  | BOOX Picco with Onyx's partition table (**Update only**) | not needed, Onyx's boot loader does this already | |
  | Xteink X3 and X4, LilyGo T5 S3, Sticky | not needed, their boot loader is the same as in 2.58 | |

  Use the [web flasher](https://jpirnay.github.io/witchhunt-reader/), connect the reader over USB and choose **Full
  install**. Books, settings, Wi-Fi networks and fonts on the card stay. You need to do it only once.
- **Every book is indexed and laid out again once**, when you open it. Your place and your bookmarks stay. On an X3 the
  indexing takes 1.4 s for a book with 1,700 chapters. GIFs, and all pictures with **Images** on Black & White, are drawn
  anew when you come to them; other pictures keep their old dots until you use **Delete Book Cache** on the book.
- **Do not switch the reader off before the first screen** after an update: that brings the old version back. Install it
  again if it happens.
- **Text and Markdown files use the reader's font.** Their own font and size settings are gone.
- **Extra Paragraph Spacing** now also counts below tables and pictures.
- **Bookmarks in text files** keep their places, with one exception: if you cleared the reading cache in 2.58 and have
  not opened the file since, they come out near their old places or at the start of the book. Your place stays right.
- **Going back to 2.58** opens text and Markdown files at the wrong place. Keep a copy of the folder `.crosspoint` if you
  may want to.
- **Going back to 2.58** also loses which profile a book uses, but not the book's own settings. A book whose settings went
  into a profile is shown with the global settings there.
- **Going back to 2.58** with more than 1,000 bookmarks in a book: 2.58 takes that book for one without bookmarks and
  writes over them when you set a new one there.
- **Going back to 2.50 or 2.51** shows the weather descriptions in English once a new language pack is loaded.
- **A book renamed from `.txt` to `.md`** or back starts at its first page.
- **X4 Classic:** the battery percentage may jump once after the update.
- **Languages:** the new texts arrive with the language-pack update **Check for updates** offers; until then they show in
  English, dates included.
- **Which file:** `firmware.bin` (X3, X4) or `firmware-<device>.bin` for the card (`x4pro`, `lilygo`, `murphy`,
  `picco`, `x4c`, `eego_a4`, and the experimental `sticky`), `full-install-<device>.bin` at 0x0.

### With thanks to

- **notoriouslab** (#1182, #1193, #1205, #1207, #1208, #1210, #1216, #1241, #1245, #1246, #1268, #1304, #1435, #1460):
  text files in the EPUB reader and their converter, the Traditional Chinese translation and the corrected Chinese
  texts, large `.cpfont` fonts, the other networks before sleep, the Chinese indent, the bookmark names, and the test of
  2.60 on an X4.
- **sungyachang** (#1180, #1209), who found the mottled X3 screen, tested the fix for days and reported the Chinese
  punctuation.
- **Utsubo-bit** (#1157, #1158), **apizzio** (#1142, #1188), **Alvitr-Hy** (#1203), **ReachBlueDot** (#1248),
  **slickdefault** (#1174) and **hqamen** (#1463) for their reports and ideas.
- **Eszter Schuffert** (matcha-reader), whose fixes led us to a dozen faults of our own, in WebDAV, styles, bookmarks,
  lists and the sync before sleep.
- **kanavnet** (Free-Ink SDK #250, #286, crosspoint-reader #4428): the A4's light, long list values, the queued page turns.
- **Justin Mitchell** (Free-Ink SDK, crosspoint-reader #4531): the Picco's charging and touch, the A4's card, the other
  networks before sleep.
- **Georg Kaindl**, **mark-on** and **Katie Paxton-Fear** (Free-Ink SDK): taps on the Picco, its second touch controller,
  its sleep pictures and line breaks in questions.
- **buftar** (Free-Ink SDK #271) and **Mathias Karstaedt** (Free-Ink SDK #92): saves cut short, and the Keychron keyboard.
- **Doxxxxxx** (crosspoint-reader #3612): phone hotspots. **hooligan333** (crosspoint-reader #3032): the X4 Pro's light
  in sleep.
- **Namderman** (Free-Ink SDK #322), who found why their Picco did not charge.
- **Uri Tauber** (crosspoint-reader #4926, #4954) and **Sichroteph** (YACP): covers, memory, and the idea of an update on
  trial.

Source-level credits remain in the relevant files.

## 2.58 — 2026-12-15

**Old screens no longer show through on an X4 with Sunlight Fading Fix on, the X4's clock is right again after every
Wi-Fi connection, and the X3 and X4 ghost less.** A word inside a dictionary definition can be looked up, large
libraries open in a fraction of the time, OPDS 2 catalogs work, and the interface speaks Greek.

Read the upgrade notes at the end of this section before you update.

### Screen

- **X4, old screens showing through with Sunlight Fading Fix on** (#1115). The setting switches the screen off after
  every refresh, and that made the X4's screen controller compare each new screen with the wrong earlier one, often the
  start screen: menus drew over each other. With the fix, an X4 filmed with the setting on is as clean as with it off.
- **X4, Text Anti-Aliasing on Two-Pass:** a page turn leaves about a quarter less of the previous page behind. The gray
  step ran at a voltage meant for a hot screen.
- **X3, gray bands where a list's selection bar has been:** gone in the Settings, and page turns with Fast anti-aliasing
  leave about a third less of the last page. A quick refresh takes 26 ms longer for it.
- **X3, gray outlines of the covers on Home** after you leave the Library's dark covers: gone. The full refresh takes
  0.81 s instead of 0.69.
- **Leaving a book with Exit in the reader bars, or with a button or gesture set to Go Home**, brings Home up with the
  full refresh Back always gave. With anti-aliasing off, the page's text stayed faintly on Home.
- **X4 Pro and X4 Classic: Fast text anti-aliasing on every panel** (#1144). A text page and its gray edges go out in
  one refresh on units with a UC8279 or an SSD1677 panel too, where they took two. We have neither kind of unit:
  [tell us](https://github.com/jpirnay/witchhunt-reader/issues) if a page looks wrong, and choose **Two-Pass** until
  then. **Settings → System → System Information** names your panel.
- **X3 and X4: more pages keep Fast anti-aliasing.** The first turn after a chapter was laid out, or after a bookmark was
  set, fell back to two refreshes.
- **EEGO A4:** the next screen is drawn while the current one still refreshes. Holding a word to look it up opens the
  dictionary at once instead of after a second.
- **The busy indicator** no longer shows in Dark Mode, where it held up the screen it announced.

### Faster

- **A page turn pressed while the screen refreshes is taken at once** instead of waiting up to 0.3 s. Eight quick turns
  on the EEGO A4 end on the last page after 4.4 s instead of 5.9, on the X4 after 4.3 s instead of 4.9.
- **The Library's Books tab on large folders** (#1123). On an X3, a card with 300 author folders opens in 1.0 s the
  first time instead of 17.4, and at once when you come back to it instead of after 9.4 s; a folder of 300 books in
  0.7 s instead of 3.4. The busy indicator shows while a folder is read for the first time.
- **The Library's New and Authors tabs answer the keys while they index the card.** On a card with 2,000 books a press
  could wait 47 s; it now takes about a second, at most 5.5.
- **The first page after Dark Mode is switched off** prepares the next page again, so the turn after it is as quick as
  any other.

### X4 clock

- **The X4 sets its clock at every Wi-Fi connection again:** File Transfer, Calibre, OPDS, Font Manager, Weather and the
  update check. It had stopped doing that in 1.44, so the dates of files and reading statistics fell further behind with
  every sleep. It adds 0.04 s to a connection, 1 s at most where no time server answers.
- **Sync Time after a sleep that lost the time** no longer teaches the clock a wrong correction.

### Dictionary

- **Look up a word inside a definition** (#1122): **Confirm** selects a word of the definition, with the same keys as on
  a book page, and Confirm again looks it up. **Back** returns to the definition before, up to 16 deep; holding **Back**
  closes them all. Switching to the next dictionary moves from Confirm to **holding Confirm**. On a touch screen, hold a
  word. See the [Dictionary Guide](docs/dictionary.md#looking-up-a-word-in-a-definition).
- **On touch boards, hold a word on the page to look it up, or a link to follow it.** Holding text ran whatever action
  its part of the screen had, such as the previous chapter. **Settings → Controls →
  Gesture actions → Long tap on text** gives it another action, or the old one with **Zone's action**. Without a
  dictionary nothing changes.
- **Word forms find the right word:** "hated" found "hat", "hoping" found "hop" and "notes" found "not" where the
  dictionary has both.

### Footnotes

- **The button set to Footnotes goes all the way round** (#1118): it opens the note, or the list on a page with several
  and then the highlighted note, and closes it again. A double press set to Footnotes works there too.
- **A long note closed with a button set to Next Page** (#1117) stayed on the screen, and the press after it turned the
  page as well.
- **The footnote list labels the keys** that move its selection (#1116).
- **On touch boards, a link that is partly bold or italic, or longer than 31 characters, can be tapped**, and so can the
  links after it on the page. The footnote list shows its text in full words again.

### Reading and menus

- **The reader bars switch tabs in place** (#1123). Another tab closed the bars, and you had to open them again.
- **A swipe up closes the light panel** (#1123), wherever it starts.
- **All books in Reading Statistics has two tabs** (#1143): **Most read**, and **Recent** with the book read last first.
- **One author, one row:** the Library's Authors tab listed "Terry Pratchett" and "Pratchett, Terry" apart.
- **Cards from CrossPoint 1.5 to 2.0:** a book opens on the page it was left at. It could open at the end of the chapter,
  and Home showed a random percentage.

### Power button

- **X4 Pro, X4 Classic, LilyGo T5 S3, Murphy M3, BOOX Picco and EEGO A4: a tap no longer wakes a sleeping reader**
  (#1123), unless you set the tap to **Sleep**. Every press woke it, whatever the settings said. Hold Power for about
  half a second, as long as for sleep.

### OPDS

- **OPDS 2 catalogs**, with their groups, covers, descriptions and search, beside OPDS 1.
- **Relative links in a catalog** are followed from the catalog's own address, not from the server's root.
- **A folder with a search of its own** opens as the folder, not as its search.
- **Passwords of up to 255 characters**, for API tokens; 63 were too few.

### Wi-Fi

- **A restart while connecting**, which CrossPoint users reported after a time server did not answer, is ruled out.

### Languages

- **Greek** is the 31st interface language, with its own keyboard and hyphenation. It is a machine translation:
  corrections are welcome.
- **Better translations in 26 languages**, taken from CrossPoint's native speakers where theirs read better, and every
  new text of this release in all of them.

### Web flasher and user guide

- **The [flasher](https://jpirnay.github.io/witchhunt-reader/) puts language packs on the card**: tick **Install
  language packs over USB afterwards**, and the interface language and its hyphenation need no Wi-Fi.
- **The [User Guide](USER_GUIDE.md) is split into chapters**, with a page that finds a topic or your device at once.

### Upgrade notes

- **Check for updates on 2.51 to 2.57 installs 2.58.** On 2.38 to 2.50, install once by hand, as under 2.51.
- **Your books are not laid out again**, and fonts are kept. A chapter you opened before keeps its old link texts until it
  is laid out again, for example after a change of font size.
- **The Library's author index is made again once**, the first time you open New or Authors: 42 s for a full index of
  2,000 books on the X4 Pro, with the old list on screen meanwhile. No book is read again for it.
- **Confirm in a dictionary definition** now selects a word. Hold it to switch to the next dictionary.
- **On a touch board, holding a word opens the dictionary** where it ran the zone's action. Set **Long tap on text** to
  **Zone's action** to get that back.
- **If you turned Sunlight Fading Fix off because of the ghosting**, you can turn it on again.
- **Languages:** the new texts arrive with the language-pack update **Check for updates** offers; until then they show in
  English.
- **Which file:** `firmware.bin` (X3, X4) or `firmware-<device>.bin` for the card (`x4pro`, `lilygo`, `murphy`,
  `picco`, `x4c`, `eego_a4`, and the experimental `sticky`), `full-install-<device>.bin` at 0x0.

### With thanks to

- **Uri Tauber** (crosspoint-reader #4063): looking up words inside a definition.
- **Justin Mitchell** (crosspoint-reader #3629, #4562 and the Free-Ink SDK): OPDS 2, the Wi-Fi restart, and the
  one-refresh text of the UC8279 panels.
- **Eszter Schuffert** (matcha-reader): the dictionary's word forms and the links with bold or italic text.
- **minicx** (Free-Ink SDK #275): OPDS folders with a search of their own.
- **CrossPoint's translators**, whose wording 26 of our languages now share.
- **hqamen**, who reported the ghosting (#1115), tested build after build until Sunlight Fading Fix turned out to be the
  cause, and asked for the footnote fixes (#1116, #1117, #1118).
- **apizzio** (#1122, #1123, #1143, #1144): the nested lookup, the Library's speed, the tap that woke the X4 Pro, the
  statistics' tabs and Fast anti-aliasing on the UC8279.

Source-level credits remain in the relevant files.

## 2.57 — 2026-12-11

**The X4 Classic and the EEGO A4 are supported boards, TrueType text is fitted to the pixel grid, and an X4 no longer
stacks pages while a chapter is laid out.** Books lay out line breaks, block quotes, `text-transform` and blank scene
breaks as they ask, Greek books are hyphenated, the reading statistics can leave short sessions out, and the reading
position survives a power cut on an exFAT card.

Read the upgrade notes at the end of this section before you update.

### Boards

- **The Xteink X4 Classic and the EEGO Reader A4 are supported boards.** Units are here now, and both have run Home,
  the Library, the settings, reading in all four orientations, pictures, tables and USB Drive. They lose the
  experimental mark in System Information and the web flasher. Not tried yet: updates over Wi-Fi, battery life, and
  sleep and wake on the X4 Classic. See
  [Board Support](docs/contributing/board-support.md#xteink-x4-classic-and-eego-reader-a4).
- **EEGO A4, faster pages:** a text page goes out in one refresh instead of a black-and-white one and a gray one:
  0.69 s from the key press to the finished page instead of 2.2 s. A page with pictures still takes about 2.2 s.
- **EEGO A4, the screen:** an even four-level gray waveform, so pictures get all four grays, and the panel's own VCOM
  voltage instead of the one value the stock firmware sends every panel. The reader measures it on the first three
  sleeps on USB power, which take about 10 s longer each. The panel powers down 0.6 s after every refresh, which
  CrossPoint found keeps it from fuzzing.
- **EEGO A4, the corners:** the case covers the panel's rounded corners, so the header's clock and battery, the
  reader's status bar, the weather footer and the sleep and wake icons now keep clear of them.
- **EEGO A4, deep sleep:** the touch controller is switched off instead of scanning on.
- **X4 Classic:** Fast text anti-aliasing and 16-level sleep pictures on a unit with a UC8179 panel, as on the X4 Pro.
  A page turn settles in 1.15 s instead of 1.69 s.
- **Both:** the button hints are drawn at the keys, as measured on the case. They were drawn nowhere near them.

### Screen

- **X4: pages no longer stay under the next ones while a chapter is laid out** (#1067). On an X4 whose screen
  controller leaves its "RAM ping-pong" off, the pages turned while the next chapter was built stacked on the glass. The
  reader now turns it on at boot, and draws those pages against the page on the screen in any case. On every X4, the
  page shown when a chapter build ended could stay faintly under the page after it, and Book Search could leave an
  earlier list behind in the same way.
- **X3 and X4: a page turned to while a chapter is laid out gets its gray** as soon as the build ends (about 0.4 s
  after it on the X3). It stayed black and white until the next turn. This happens near the end of a chapter when the
  next one is not laid out yet, for example right after you open a book there or jump to it.

### Fonts and text

- **TrueType and OpenType fonts are fitted to the pixel grid.** A stroke whose edges fell inside pixels drew as two
  gray columns, and the same stroke took a different weight in each letter. Now each stem gets one width and a place
  on the grid, and the baseline, x-height and cap height fall on whole pixels. Chinese, Japanese and Korean strokes
  gain most. Devanagari and Bengali are fitted to their headline, Arabic to its baseline and Myanmar to its top line.
  On the X4 Pro's panel the fitted text measures as FreeType's auto-hinter draws it, for 8 KB of flash where the
  auto-hinter would take 62 KB. It is always on, up to 48 px per em. A letter takes about 1.3 to 1.5 times as long
  to draw the first time on the X3, and nothing more once it is in the font's store.
- **Greek books are hyphenated** with the new **Hyphenation-Greek** pack in the Font Manager (2 KB), for monotonic
  and polytonic spelling. Ancient Greek (`grc`) is not hyphenated. Greek letters now count as the letters of a word,
  so soft hyphens break Greek words and Bionic Reading works on them.
- **German hyphenation with a TrueType font on the X3 and X4:** a book could be laid out without hyphenation, because
  the font's glyph store left too little room to map the German patterns. The store now leaves room for the largest
  hyphenation pack on the card. Should it still run short, the book reads the patterns from the card; its chapters
  then lay out about five times slower.
- **Dictionary definitions in a script the dictionary font lacks** (Burmese, for example) are drawn in your reading
  font when it has the letters, and a plain-text definition in an Indic, Myanmar or Arabic script is shaped. The 26
  script fonts in the Font Manager now carry the phonetic alphabet, so a pronunciation keeps all its letters. The
  Font Manager offers them as updates, 16 to 22 KB larger each.
- **Dictionary markers:** ❍ ❏ ❐ ❑ draw as • and ⧼ ⧽ as ‹ ›, in any font that lacks them, instead of a box. An
  English–Burmese dictionary marks its examples with them, and the Oxford Dictionary of English heads its sections
  ⧼PHRASES⧽ and ⧼DERIVATIVES⧽.

### Reading

- **A line break (`<br>`) takes no paragraph spacing.** With Extra Paragraph Spacing on, which is the default, each
  line of verse or of an address got the gap meant for the end of a paragraph.
- **A block quote is indented** by one em on each side, less on a narrow column, when the book gives it no margin of
  its own.
- **CSS `text-transform` works:** uppercase, lowercase and capitalize. Turkish and Azerbaijani keep their dotted and
  dotless i, and Greek capitals drop their accents. ß stays ß in capitals.
- **A scene break drawn as an invisible `<hr>`** keeps the space the book gives it: its height, padding and margins.
  The paragraphs around it sat directly on top of each other (#1081).
- **In the reader bars, Left and Right go round the ends of a row**, as in every other menu: Left on Navigation goes
  to More.

### Reading statistics

- **Minimum Session Time** (Settings → System, under Reading Stats: Off, 10 s, **30 s**, 1 min, 2 min). A session
  shorter than this is not recorded: no time, pages, progress, streak day or "last read". It covers the book the
  reader reopens at start-up that you leave a few seconds later.
- **Idle Time Threshold** (30 s, 1 min, **90 s**, 2 min, 5 min, 10 min): the most time one page counts. It was a fixed
  90 s, which stays the default.
- Both are on the web settings page too.

### Keeping your place

- **The reading position survives a power cut during a save.** On an exFAT card, a reset or power cut at the wrong
  moment left the position file empty, and the book reopened at its start. Each save now writes over the old record.
- **A newer copy of a book keeps its place.** A book replaced at the same path, from a computer, the web page,
  WebDAV, Calibre or OPDS, opened at page one with no bookmarks. It now keeps its position, bookmarks and per-book
  settings. Deleting a book on the reader or over the web still clears them, and so does the web page's Optimize when
  it splits chapters. A different book saved under an old one's name opens at the old one's position, or at its start
  if that lies past its end; **Delete Book Cache** resets it.
- **A book index cut short by a full card is no longer used.** A first open on a card that filled up left a
  `book.bin` with records missing, and every later open used it. Such a file already on the card is built again, and
  a book whose index does not fit on the card now does not open, where it opened with chapters missing.

### Pictures

- **A true-colour BMP's palette is ignored:** it is a hint for screens with a palette. A BMP with black and white in
  it drew banded instead of dithered, and one with more than 256 entries did not open.
- BMPs are read from the card up to 8 KB at a time instead of a row at a time.

### Web page

- **Uploads work behind an HTTPS proxy.** The browser refused the page's `ws://` connection there, and the File
  Manager did not fall back to uploading over HTTP.
- The user guide no longer names hotspot mode as the safe choice on an untrusted network: the hotspot has no password.

### System Information

- **Battery capacity:** on the boards with a BQ27220 battery gauge (X3, LilyGo T5 S3, Sticky), the Battery section
  shows the remaining, full-charge and design capacity in mAh (**Left / full / design**).

### Languages

- **Board support** and **Experimental** are translated in all 29 languages. Russian now shows the overall
  percentage in KOReader sync's page line, Turkish and Vietnamese say "Last finished" where English does, and the
  Reading Stats row that counts finished books reads "Finished". Seven Ukrainian strings are reworded.

### Upgrade notes

- **Check for updates on 2.51 to 2.56 installs 2.57.** On 2.38 to 2.50, install once by hand, as under 2.51.
- **Books are laid out again.** Each EPUB reads its CSS and lays out its chapters again the first time you open it,
  for the line breaks, block quotes, `text-transform`, scene breaks and Greek. TXT and Markdown indexes are kept.
- **TrueType and OpenType reading fonts install again once**, at their first load after the update, for the stem
  fitter. On the X3 and X4 with a large hyphenation pack on the card (German, for example), the font's store now
  leaves room for the patterns and holds fewer letters: about 2,600 fewer beside German on the X4.
- **Minimum Session Time starts at 30 s**, so a session shorter than that is no longer counted. Choose **Off** to
  count every session.
- **Greek hyphenation:** 2.56 already lists the Greek pack in the Font Manager and can install it, but only 2.57 uses
  it.
- **Languages:** the battery capacity row, Minimum Session Time and Idle Time Threshold exist in every language and
  arrive with the language-pack update **Check for updates** offers; until then they show in English. They are
  machine-translated, and corrections are welcome.
- **Which file:** `firmware.bin` (X3, X4) or `firmware-<device>.bin` for the card (`x4pro`, `lilygo`, `murphy`,
  `picco`, `x4c`, `eego_a4`, and the experimental `sticky`), `full-install-<device>.bin` at 0x0.

### With thanks to

- **Justin Mitchell**, whose Free-Ink changes give the EEGO A4 its even grays and its own VCOM voltage, and whose
  CrossPoint work its corners follow (crosspoint-reader #3986); with **Uri Tauber**, `text-transform`
  (crosspoint-reader #4712).
- **Julia Nguyen** (CrossInk): the session minimum and Idle Time Threshold of the reading statistics, the line break
  and block quote fixes, and the checks that keep a cut-short `book.bin` or a cut save from losing your place.
- **Eszter Schuffert** (matcha-reader #925 and #825, the latter inspired by **cappuccino8080**'s fork): a reading
  position that survives a cut save, and a replaced book that keeps its place.
- **Uri Tauber** (crosspoint-reader #4580, true-colour BMPs), **Jesse Vincent** (crosspoint-reader #4653, #4654) and
  **gkaindl** with Uri Tauber (crosspoint-reader #4575): the BMP and picture work.
- **kanavnet** (crosspoint-reader #4684, uploads behind HTTPS) and **KymAndriy** (crosspoint-reader #4624, Ukrainian).
- **Dimitrios Filippou**, whose Greek hyphenation patterns (hyph-utf8) the Greek pack is made from, by way of Typst's
  hypher.
- **anoniemuz-beep**, who reported the X4's stacked pages (#1067) and tested the fix builds on their X4; **YiN189**
  (#1080, the Burmese dictionary), **jose-centeno** (#1081, scene breaks), **apizzio** (#1084) and **WaRoarr** (#84),
  who asked for the reading statistics settings, and **IliaYusov** (#1064), whose battery report led to the gauge's
  capacity row.

Source-level credits remain in the relevant files.

## 2.56 — 2026-12-07

**A Bluetooth page-turn remote on every board, pictures that draw right, and a quicker reader.** A Bluetooth LE remote
turns pages on the X3 and X4 as well as on the boards with PSRAM. A review of the picture decoders fixed pictures that
were drawn wrong or not at all and made them faster. A book you come back to opens in less than half the time, after
a wake or a restart too, and a long TXT file shows its first page while its index builds.

Read the upgrade notes at the end of this section before you update.

### Bluetooth remote

- **A Bluetooth LE page-turn remote** (Settings → Controls → **Bluetooth Remote**). A remote in keyboard mode (arrows,
  Page Up and Down, Space, Enter or the volume keys) turns pages as **Page Forward** and **Page Back** do, so your
  button remapping and button actions apply to it, its long press included. **Pair a Remote** searches for 15 s,
  **Paired Remotes** forgets one, and **Swap Remote Keys** is for a remote that turns the wrong way. See
  [Controls](docs/user-guide/controls-and-touch.md).
- **Remote Keys** teaches the linked remote which of its keys presses Next Page, Previous Page, either of them held,
  Confirm or Back: for a remote whose keys the reader does not know. The keys are kept per remote.
- **Toggle Bluetooth Remote**, a new button and gesture action. Switched on with no remote paired, it opens the search.
- **On the X4 Pro, LilyGo T5 S3, Murphy M3 and BOOX Picco** the remote keeps working while the book syncs with KOReader
  in the background; on the T5 S3 it is away for the few seconds of each sync. A Wi-Fi screen switches it off.
- **On the X3 and X4** it works in a book and on its own screen: its memory is the screen's second buffer, which Home
  and the other screens need. When a chapter is laid out for the first time, the remote is away until the chapter is
  ready and a few seconds more (about 9 s from the key press on the X3, for a chapter of 80 pages); keys pressed
  meanwhile are lost. While it is on, text is drawn without its grey edges, and it is off whenever Wi-Fi is on.
- A remote that speaks Bluetooth Classic only cannot link: these boards have Bluetooth LE alone. Tested with a Free2 on
  its Kobo/PC firmware; [tell us](https://github.com/jpirnay/witchhunt-reader/issues) how yours does.

### Pictures in books

- **Pictures that were drawn wrong or not at all now draw:** grayscale JPEGs that declare an unusual sampling (a
  chapter divider showed as an empty frame), JPEGs that pick their code tables differently or define one twice, wide
  PNGs, JPEGs that end without their end marker, and interlaced PNGs, which left empty space (they now draw with half
  their vertical detail).
- **A picture taller than the page**, drawn in slices, could draw its top in each slice's place and the rest over the
  text below it.
- **Black & White pictures keep their grays as dots.** On the X3, a picture whose dither did not fit in memory fell
  back to a pattern that drew about 85 % of a gray ramp black.
- **Thin lines in scaled-down PNGs stay:** each dot is the average of the pixels under it, not the nearest one, which
  lost about a third of one-pixel lines at 70 %.
- **A PNG or GIF that cannot be decoded gets a frame**, as a JPEG does, and is not decoded again on every pass over
  the page.
- **The first page of a chapter laid out under the "Indexing" message** has its anti-aliasing.
- **Damaged or crafted JPEG, PNG and compressed data** can no longer write past the decoder's memory.
- **Faster:** JPEGs decode about a quarter faster, and the X3 and X4 keep 3 KB more memory free. Scaling a JPEG down
  takes half as long, palette and 1-bit PNGs decode up to a third faster, and a picture's cache is written in 14 ms
  instead of 127 on the X3. Everything compressed inflates faster: an EPUB's chapters lay out about 6 % sooner.

### Faster

- **A book you come back to opens in less than half the time**, from Home and on a wake or a restart into it, which
  opens it the same way: its first page shows after about 1.0 s instead of 2.2 on an X3 whose card holds 250 book
  folders (a 2.3 MB book, with a picture on that page). Each file in the book's own folder is found in 2 ms instead of
  22, the book no longer reads its whole archive directory, and the last book and the recent books are written after
  the first page is up.
- **Left and Right turn the page as you let go.** Their double press (by default ten pages the way the single press
  turns one) no longer makes them wait a third of a second for a second press: a second press inside that time skips
  the other nine pages. The same holds for any key whose double press is the ten-page skip in its own direction.
- **A wake into a book shows the page you left first** and opens the book while it shows: readable after about 2.0 s
  instead of 3.3 s on the X3 with the cover sleep screen, 2.5 s instead of 3.1 on the X4. On the Murphy M3 and the
  LilyGo T5 S3 the page is no longer refreshed a second time. A wake by the Power button no longer waits a further
  250 ms on a dark screen.
- **TXT and Markdown:** a 114 KB file with long paragraphs built its page index in 6.8 s instead of 86.8 on the X3.
  The index is now built in steps: page 1 shows after the first one (1.75 s instead of 11.6 for a 168 KB file), the
  total shows with a "~" until the index is complete, and page turns, Back, Home and sleep work meanwhile. A Markdown
  book's headings are kept with its index, so its contents open at once.
- **More memory:** the X3 and X4 firmware leaves out network and encryption code it never uses (about 145 KB of flash
  and 9 KB of memory, which the Bluetooth remote takes back: see the upgrade notes), and the boards with USB Drive and
  PSRAM gain about 25 KB of internal memory.
- **Smaller firmware on every board:** it is now built with link-time optimisation, which lets the compiler work
  across all of its code at once: about 310 KB smaller on the X3 and X4 and about 260 KB on the other boards, with page
  turns and free memory as before.

### Screen refresh

- **Text Anti-Aliasing is one setting with three choices** (Settings → Reader → Reader Font). **Fast**, the new default,
  puts a text page and its grey edges up in one refresh, as One-Pass Anti-Aliasing did, with one grey level;
  **Two-Pass** shows the page and adds its grey in a second refresh, with two; **Off** draws text in black and white.
  Fast is offered on the X3, an X4 with an SSD1677 panel, an X4 Pro with a UC8179 panel, the Murphy M3 and the BOOX
  Picco; the other boards keep On and Off. A book's own setting in the reader menu and Quick Overrides offers the same
  choices.
- **Refresh Frequency now counts the menus too.** Each screen counts by how much of the screen it changed, and the
  full refresh that clears ghosting comes at the next change of screen or tab once the count reaches the setting,
  never while you move through a list. Every board follows this rule: the Murphy M3 and LilyGo T5 S3 no longer clean
  on every screen change, and the others now clean their menus too. **0** means never, menus included.
- **Leaving a screen with covers or pictures** (Home to Settings, for example) gets a full refresh, so no faint copy
  of the cover stays behind. **Refresh After Image Pages** turns it off.
- **On the X3 a full refresh takes 0.7 s instead of 2.2** when you open Settings or turn the first page of a book;
  sleep screens and Screen Repair keep the deeper one.
- **The Contrast and Inverted sleep-cover filters** dither the picture to black and white instead of drawing its
  grays black, and sleep PNGs follow both filters.
- **On the BOOX Picco** a sleep picture comes in with one flash fewer, about 0.4 s sooner, and keeps its dark tones
  darker; a page turn starts powering the screen up at once and no longer waits for it to power down.
- **An X4 whose screen has an UltraChip controller** drives it at 20 MHz, the most its datasheet allows, instead of 40.
  **Boot Diagnostics** shows the screen controller's revision bytes on a line of their own.
- **On the Murphy M3** a book without a cover shows its icon inside Home's small cover box.
- Fix: a screen opened by a key or gesture (Quick Overrides on a double press, for example) could stay on the screen
  after Back.

### Reading

- **A book left on its last page shows 100 %** (and Finished) on Home, in the Library and on the sleep screen; the
  pages just before the end of a long book, TXT, Markdown and XTC books too, no longer round up to 100 %.
- **A finished book's cover has a black band across its bottom** in the Library's Covers view, with a tick and
  **Finished**, where a book you are reading has its bar; the small covers of Home's Also reading row show the tick
  alone. It replaces the folded corner, which hardly showed on dark covers.
- **CSS `vw`, `vh`, `vmin` and `vmax`** are shares of the page: a full-page cover or picture styled `height: 100vh`
  fills the page instead of being 100 px tall.
- **Chapter titles** no longer show stray hyphens from soft hyphens in the book's table of contents.
- Fix: a footnote near the top of a page was listed on the page before it, after words earlier in its paragraph had
  been hyphenated or split by Bionic Reading.
- Fix: with the side keys set to turn pages the other way, the footnote sheet and the dictionary paged opposite to the
  book. They now page as the keys turn the book.
- Fix: on the X3 and X4, a press of Power while the reader sent plugin events on its way to sleep was lost ("Power
  works every second time"). It now wakes the reader, even in the middle of a download or of setting up a secure
  connection, which it stops; only looking up the server and connecting to it run to their end first.
- Fix: a TrueType or OpenType font that kerns each script on its own kerned Latin text with its Cyrillic, Greek or
  Hebrew pairs as well. Latin text now takes the font's Latin kerning.
- Fix: a save cut short by a power cut or a reset could send the reader to Home instead of your book on the next start.
  It now keeps a copy of its state, written first.

### Wi-Fi and the web page

- **An OPDS catalog's login goes only to the catalog's own server**, not to other hosts its feeds link to. A web edit
  that moves a catalog to another server drops its stored password.
- **Changing the KOReader sync server, or renaming a saved Wi-Fi network**, from the web page drops the stored password
  instead of offering it to the new server or network, and the page says so while you type.
- **The EPUB optimizer shows a book's file names as text**, so a crafted name can no longer put code into the page.
- **Plugins that go online as the reader sleeps:** away from your Wi-Fi network, a sleep gives up on it after about
  7 s instead of waiting 10 (the X3 is asleep 13 s after you put it to sleep, instead of about 15), while a weak
  network that Wi-Fi misses once or twice still joins. After 3 such sleeps in a row the reader tells you once, naming
  the network, and sleeps try once an hour (every 10th sleep when the reader cannot tell the time across a sleep) until
  the reader is online again. A plugin's sleep events for the same book are merged, so the next good connection fetches
  a wallpaper once, not once for every sleep it missed. That notice, like every popup, now wraps onto up to three lines
  instead of being cut off.
- **Wi-Fi Networks no longer waits 15 s for a last network that is not there.** It gives up on it after about 6 s and
  tries your other saved networks: on the X3, away from the last network, it had a link after about 12 s instead of 21.
  A network you pick from the list still gets its 15 s.
- **A KOReader sync in the background** (X4 Pro, LilyGo T5 S3, Murphy M3, BOOX Picco) gives up the same way on a
  network that is not there, after about 7 s instead of keeping Wi-Fi on for 10.

### Boards

- **X4 Pro units with the newer BOE screens**, which Xteink has shipped since late November, start with a picture.
- **BOOX Picco:** charging shows on units with the other charger chip (AW32001).

### Upgrade notes

- **Check for updates on 2.51 to 2.55 installs 2.56.** On 2.38 to 2.50, install once by hand, as under 2.51.
- **Books are laid out again.** Each EPUB chapter is laid out again the first time you open it, because `vw` and `vh`
  change the layout, and each EPUB reads its table of contents again on its first open, for the soft-hyphen fix.
  Markdown books build their index again. TXT indexes are kept.
- **Picture caches are kept**, so a picture the old decoders got wrong and cached keeps its old look. **Delete Book
  Cache** (the Library's options or the reader menu) draws that book's pictures again with the fixes.
- **Refresh Frequency** now applies to menus too. If menus clean more or less often than you like, change it.
- **Text Anti-Aliasing that was on becomes Fast**, whatever One-Pass Anti-Aliasing was set to, and so does a book set to
  On in the reader menu: on the boards that offer Fast, a text page now comes up in one refresh with one grey level.
  Choose **Two-Pass** for the two steps you had. Anti-aliasing that was off stays off.
- **The Bluetooth remote's cost on the X3 and X4:** it is built in whether you use it or not, and takes about 9 KB
  of memory and 400 KB of flash. Counting the code this release leaves out and its smaller build (see **More
  memory** and **Smaller firmware**), the X3 and X4 firmware keeps about 6 KB more memory for itself than 2.55 and is
  about 20 KB smaller, 92 % of its partition.
- **Languages:** the Bluetooth screen's labels, Text Anti-Aliasing's Fast and Two-Pass, and the sleep's Wi-Fi notice
  exist in every language and arrive with the language-pack update **Check for updates** offers; until then they show
  in English. Where crosspoint-reader's translators had worded the same label, theirs is used; the rest is
  machine-translated, and corrections are welcome.
- **Which file:** `firmware.bin` (X3, X4) or `firmware-<device>.bin` for the card (`x4pro`, `lilygo`, `murphy`,
  `picco`, and the experimental `x4c`, `sticky`, `eego_a4`), `full-install-<device>.bin` at 0x0.

### With thanks to

- **Tuan Q. Nguyen** and **Justin Mitchell**, whose Bluetooth page turner for CrossPoint (crosspoint-reader #3785,
  #4074) this remote builds on: its memory settings, the X3's flash-only Bluetooth controller, the screen's shape and
  the idea of teaching a remote's keys. Justin also wrote Free-Ink's Bluetooth keyboard host, and **Uri Tauber** the
  settings screen this one follows (#4187).
- **Arthur Tazhitdinov** and **Uri Tauber** (crosspoint-reader #4212, #3857), whose trimmed Arduino core gives the X3
  and X4 their 145 KB, and **Sung-jin Brian Hong** (crosspoint-reader #3488), whose USB build gives the S3 boards
  their 25 KB.
- **hqamen**, who reported the footnote list and paging bugs (#1006, #1007).
- **eszter007** (crosspoint-reader #4552, the last page at 100 %), **kanavnet** (crosspoint-reader #4659, soft hyphens
  in chapter titles) and **Julia Nguyen** (CrossInk: `vh` and `vw` for pictures, and escaping an EPUB's names), whose
  ideas these fixes follow.
- **Sichroteph**, whose YACP reader the speed work in this release was measured against.
- From the Free-Ink changes this release takes in: **Justin Mitchell** (the X4 Pro's BOE screens, the Picco's other
  charger chip), with **Aryeh95**, **Uri Tauber**, **trungtypo** and **Julia Nguyen**, most of whose changes serve
  the Metalio E-Ink4 Plus.

Source-level credits remain in the relevant files.

## 2.55 — 2026-11-27

**Three new boards to try, fewer restarts after Wi-Fi, and touch that takes fewer taps.** Builds for the Xteink X4
Classic, the Seeed reTerminal Sticky and the EEGO Reader A4 come with this release, marked experimental. On the boards
with PSRAM, leaving a Wi-Fi screen no longer restarts the reader, and on every touch board one tap opens a list row and
a swipe in from the left edge goes back.

Read the upgrade notes at the end of this section before you update.

### Experimental boards

- **Xteink X4 Classic, Seeed reTerminal Sticky and EEGO Reader A4.** Every release now has a build for each:
  `firmware-x4c.bin`, `firmware-sticky.bin` and `firmware-eego_a4.bin`, and a `full-install-…` image of each. They
  are built from the board descriptions Witch Reader shares with CrossPoint, and **the developers have not run them on
  the hardware**: a build may not start, sleep or wake properly. Back up the whole flash before the first install, and
  [tell us](https://github.com/jpirnay/witchhunt-reader/issues) what works. See
  [Experimental boards](docs/user-guide/getting-started.md#experimental-boards).
- **The web flasher lists the X4 Classic and the EEGO A4**, with a warning when you pick one. The Sticky's USB port is
  a serial bridge the flasher cannot see: the README gives the esptool commands.
- **System Information** says **Board support: Experimental** on these boards, and their update check offers the next
  release's build.
- **On the EEGO A4** the reader reads the Power key the right way round (it is the only board whose key reads high
  when pressed), switches the panel off between screens, as its own firmware does to keep the glass clean, and keeps
  Wi-Fi to the 15 dBm its own firmware uses.

### Touch

- **One tap opens a list row** on a touch board set up from new: **Tap Action** now starts at **Activate
  immediately**. A reader that saved a choice keeps it.
- **A swipe in from the left edge goes back**, outside a book, on every touch board: most useful on the X4 Pro and
  the BOOX Picco, which have no Back key, and on the LilyGo T5 S3, where Back is a hold of the Home key.
- **Tap Zones + Swipe** (Settings → Controls → Touch Page Turn): taps on the outer thirds and horizontal swipes both
  turn pages, one page per touch.
- **A light button in the reader bars** (the sun beside the star) opens the light panel from a book, on the X4 Pro,
  the LilyGo T5 S3 and the BOOX Picco.
- Fix: a gesture bound to an action, such as a swipe to Go Home, fired while you moved the light panel's sliders.

### Reading

- **Line Spacing 80% and 85%**, two tighter steps.
- **The reader menu's Sync tab is there before KOReader sync is set up** (X4 Pro, LilyGo T5 S3, Murphy M3, BOOX
  Picco): its row opens the KOReader settings over the book, and with an account entered the tab offers pull, push and
  compare.
- **Text draws faster**: glyphs go onto the page eight rows at a time. On the BOOX Picco a text page's black-and-white
  frame took 47 ms instead of 93.
- **With the Sunlight Fading Fix on**, the X3 and X4 power the screen up while the page is drawn and no longer wait
  for it to power down after a turn: on the X3 a page's upload took 105–117 ms instead of 183.
- **On the BOOX Picco** the first page after it starts or wakes clears the screen first, so the sleep picture leaves
  no trace (one refresh more), and the darker gray in a book's pictures is a shade lighter.
- Fix: the BOOX Picco's touch screen could take no taps or swipes after a start.
- Fix: as the BOOX Picco woke, its power latch and the card's power could dip for a moment.

### Settings and Wi-Fi

- **No restart after Wi-Fi on the X4 Pro, LilyGo T5 S3, Murphy M3 and BOOX Picco.** Leaving File Transfer, Calibre
  Wireless, the OPDS Browser, the Font Manager, Check for Updates, KOReader sync, Weather, Sync Time or the other
  Wi-Fi settings turns Wi-Fi off and goes straight on while enough memory is free, and restarts as before only when it
  is not. A language pack, theme or time zone sent from the web page is in use as soon as you leave. The X3 and X4
  restart as before. See [Leaving a Wi-Fi screen](docs/user-guide/transfer-and-sync.md#leaving-a-wi-fi-screen).
- **A new UI Theme or UI Font Size shows at once** on those four boards, while you are still in Settings.
- **A message such as "Touch Lock: On" goes away after 2 s**, and the reading light, Dark Mode and Bionic Reading show
  none: you see the change itself.
- **Weather without a place set** says so and offers Weather Settings, instead of an error, and its Wi-Fi picker opens
  upright.
- **The LilyGo T5 S3's battery gauge is given its 1500 mAh cell**, which the gauge forgets when the battery runs flat,
  so the percentage stays right afterwards.
- **USB Drive checks every write the computer makes to the card**, and finishes the transfers in progress before the
  reader takes the card back.
- Fix: Sync Time and Detect Timezone could take Wi-Fi away from a KOReader sync running in the background, and opening
  Wi-Fi Networks cut such a sync off. They now wait for it.
- Fix: switching Settings tabs on the LilyGo T5 S3 left outlines of the old tab's labels.

### Upgrade notes

- **Check for updates on 2.51 to 2.54 installs 2.55.** On 2.38 to 2.50, install once by hand, as under 2.51.
- **Books are not indexed again.** Only a book set to one of the new line spacings lays its chapters out again.
- **Line Spacing is kept**: 2.55 numbers the steps anew and converts your setting and each book's own on the first
  load. If you go back to 2.54, check Line Spacing.
- **Tap Action** keeps a saved choice; only a touch board without saved settings starts on one tap.
- **Languages:** the experimental boards' **Board support** row shows in English.
- **Which file:** `firmware.bin` (X3, X4) or `firmware-<device>.bin` for the card (`x4pro`, `lilygo`, `murphy`,
  `picco`, and the experimental `x4c`, `sticky`, `eego_a4`), `full-install-<device>.bin` at 0x0.

### With thanks to

- **trungtypo**, whose Metalio E-Ink4 Plus port (#855) brought nine of these changes: the reader bars' light button,
  the Sync tab before an account, KOReader sync without a restart, the live UI Theme and UI Font Size, the left-edge
  Back swipe, Tap Zones + Swipe, one-tap lists, quiet gestures over the light panel and the weather screen's fixes.
- **Justin Mitchell** and **Uri Tauber**, who brought the X4 Classic, the Sticky and the EEGO A4 to CrossPoint
  (crosspoint-reader #3279, #2481, #3887). Justin also wrote the Wi-Fi power cap (#3993) and found that the EEGO A4's
  panel has to be powered down between screens (#4362).
- From the 53 Free-Ink changes this release takes in: **Justin Mitchell** (the BOOX Picco's clean first page and its
  lighter dark gray), **Julia Nguyen** (USB Drive's write checks, the Picco's touch after a start), **Roman Fordinal**
  (the T5 S3 Pro's 1500 mAh cell) and **Eszter Schuffert** (the Picco's power on waking), with kanavnet, Uri Tauber,
  Marco Rojas, Josh-writes, Jadehawk, Vladislav Zbrodov and Aaron Splady.
- **mirwena** (the message that stayed, #930) and **razlack** (tighter line spacing, #931).

Source-level credits remain in the relevant files.

## 2.54 — 2026-11-25

**A Home screen you arrange yourself, footnotes over the page, and library loans.** Lyra Tiles, the new default theme,
puts the book you read in front, with ready-made layouts and a web page to build your own from widgets and pictures.
Footnotes open in a sheet over the page, the dictionary suggests words after a miss, and books with Adobe DRM open
through a plugin.

Read the upgrade notes at the end of this section before you update.

### Home screen

- **Lyra Tiles**, the theme a new reader starts with: a large card for the book you read last (cover, title, author,
  series, reading history, progress and time left), big labelled tiles for the places you open most, and **More** for
  the rest. Swipe across Home, or press Left and Right on the card, to bring another recent book onto it.
- **Layouts** (Settings → Display → Home screen → Layout): **Reader**, **Dashboard** (a clock, a picture and your
  week's reading), **Gallery** (a picture across the top) and **Custom**.
- **The web interface's new Home Screen page** builds the Custom layout from up to six rows of widgets: the book card,
  Also reading, shortcuts, a clock, a month calendar shaded by your reading time, this week's reading, the weather and
  pictures. A preview shows Home as your reader lays it out, and one button saves it and switches the reader to it.
  See [Home Screen](docs/webserver.md#7-home-screen).
- **Pictures on Home** come from the card's `/home` folder (a different one each start), from a picture you upload on
  the page, or from the web: a random photo, a month calendar with your country's holidays, the Sun or the Earth now,
  a note, a QR code, or an address of your own. A picture from the web that changes is fetched again each time the
  reader goes to sleep.
- **First Day of Week** (Settings → System → Clock Settings): Monday, Sunday or Saturday, for the week's reading.
- The Reading Stats icon stands upright, and Lyra Carousel's menus are drawn like Lyra's.

### Reading

- **Footnotes open in a sheet over the page**, in the book's font, so the sentence that calls the note stays in view.
  The page keys page through a long note and move on to the page's next note; **Go to note** shows it where it stands
  in the book.
- **"Did you mean?"** When the dictionary has no entry for a word, it offers up to eight close headwords: `recieve`
  finds *receive*, `fished` finds *fish*.
- **A heading that a converter left alone in its own file** shows at the top of its chapter's first page, not on a
  page by itself.
- **Each chapter is styled only by the stylesheets it links**, so one part of an omnibus no longer takes another part's
  styles.
- **Tables inside tables** show their text and pictures; they were left out.
- **A `<br>` adds a blank line only where its line is empty**, so a contents list that ends each entry with `<br/>` is
  single-spaced.
- **Links and footnotes to a word inside a paragraph** open the page that holds the word, not the paragraph's first
  page.
- **A rule drawn under a heading as an empty bordered block** shows again with Extra Paragraph Spacing on.
- **Screenshots taken in a book** go into a folder named after it, with the chapter, page and progress in the name,
  and every screenshot is saved the way you hold the reader: one taken in landscape is no longer sideways.
- **Less memory while a chapter is laid out**, and a chapter that runs out of memory now stops where it got to instead
  of restarting the reader: deeply nested markup, large tables, pages with very many elements and one-file books with
  long contents lists.
- **On the X4, a chapter is laid out while you read**, the next one as you turn the pages before it, and a book's
  first page shows sooner. On every board, the page that shows while a chapter is laid out gets its gray sooner.
- A progressive JPEG is shrunk faster for a small picture, a picture that cannot be decoded draws its placeholder
  instead of a blank, and the Indexing message no longer holds up the work it announces.
- Fix: an interrupted chapter build could write into a file already deleted from the card.
- Fix: a list inside a table cell put its bullets or numbers outside the cell.

### Controls

- **New actions for keys and gestures** (Settings → Controls): **Toggle Dark Mode**, **Toggle Auto Page Turn**,
  **Take screenshot** (on every screen), **Toggle Touch Lock** and, on a device with a light, **Open Light Panel**.
- **Touch Lock** (Settings → Controls, touch devices): touch off everywhere, books included, for reading by the keys
  alone with a hand on the glass. On the BOOX Picco the slide switch can work it (**Slide Switch** → **Touch**).
- **In the light drawer, Up and Down change the brightness** on every device with a light, held to keep stepping.
- **A key or gesture that switches something on or off says so** in a short message: Dark Mode, Bionic Reading,
  Auto Page Turn, Touch Navigation, Touch Lock and the reading light.
- Fix: the BOOX Picco forgot, at every start, the keys and gestures given a light action, and the light's
  brightness, warmth and Restore on Wake.
- Fix: on the BOOX Picco, touch could stay dead after a restart.

### Pictures, sleep and power

- **X4 Pro:** book covers and BMP pictures on the sleep screen in 16 shades of gray (PNG pictures keep 4).
- **BOOX Picco:** its 16 gray levels spread evenly, measured against a reference card. **Refresh After Image Pages**
  is off by default there: its refresh takes the page through black, so an illustrated book flashed on every turn.
  A Picco set up before keeps its choice; turn it off under Settings → Display if pages with pictures flash.
- **X3, X4 and Murphy M3:** sleep pictures and the picture viewer dither with each panel's own measured gray levels.
- **Picco and Murphy M3:** a chapter opened for the first time is laid out sooner, as the reader works on while the
  panel refreshes: *The Odyssey*'s Book IV in 2.3 s instead of 3.4 s on the Picco, 4.7 s instead of 6.2 s on the
  Murphy.
- **Murphy M3:** much less battery used while it sits on a screen. A Murphy left on Home with its light off had lost
  about 40 % in 10 hours. Fix: it could restart after a long idle spell.
- **X3:** the panel's booster switches off after two idle minutes, and each page turn sends less to the panel.
- Fix: a PNG sleep picture replaced by another of the same size at the same place kept showing the old one.
- Fix: a long download, such as a book from an OPDS catalog, sent the reader to sleep the moment it ended.
- Fix: the X4's clock lost a fraction of a second at every sleep and correction, and slowly fell behind.
- Fix: the LilyGo T5 S3 Pro showed about 60 % with a full battery.

### Plugins and library loans

- **Books with Adobe DRM** (most library loans, such as Onleihe or Libby, and shops' "Adobe DRM" titles) open once the
  community plugin **Protected Content** has stored their key on the reader. A loan stops opening when it ends. When a
  book does not open, the reader says why. What the reader keeps of such a book on the card is enciphered with a key
  of this reader's own. The book's key and licence go with it however you move it: on the reader, over USB, WebDAV
  or the web File Manager. See [Protected books](docs/user-guide/reading.md#protected-books).
- **The Plugins page** lists CrossPoint's community plugins, each marked by how much of it runs here, and opens a
  plugin's own catalog to browse, search, sign in to, and download to the card from.
- **The reader asks before a plugin reaches a new site.** The sites you allowed are listed with each plugin, and
  removing a plugin removes them.
- **Plugins that act while you read** can send your progress when a book opens or closes, or fetch a picture as the
  reader goes to sleep. At sleep the reader joins your last Wi-Fi network for them (not under 20 % battery). They
  reach only the sites their files name, listed under **Reaches** on the Plugins page, and the ones you allowed, and
  never read the reader's saved passwords. When a plugin's event was turned away from a site, its card on the
  Plugins page names the site with **Allow** and **Dismiss**.

### Updates and the web interface

- **Check for updates refuses an update whose release lists no checksum**, with a message saying so.
- **The [flasher](https://jpirnay.github.io/witchhunt-reader/)** offers the last five releases, to go back to one,
  and newer pre-releases.
- The web File Manager lists a hidden folder you type the path of, and the EPUB optimizer keeps a picture's name when
  it cannot convert it.
- **Renaming a file in the web File Manager** selects the name without its extension, so typing keeps `.epub`.
- **A dictionary folder may have a name up to 127 bytes long**; a longer name copied to the card by hand no longer
  stops the dictionary opening.

### Upgrade notes

- **Check for updates on 2.51 to 2.53 installs 2.54.** On 2.38 to 2.50, install once by hand, as under 2.51.
- **Each book's chapters are laid out once more** on first open; books are not indexed again. Your place, bookmarks and
  settings are kept.
- **Your theme is kept**, except **Lyra Extended**, which is gone: a reader set to it opens Lyra Tiles. A reader that
  never saved its settings starts on Lyra Tiles.
- **Button and gesture actions are now saved by name.** Your assignments carry over. **Going back to 2.53 or older
  resets them** to the defaults.
- **The weather is fetched once more**: the old forecast is not read. Your places are kept. PNG sleep pictures are
  converted once more the first time each shows.
- **A plugin that sends to a site taken from its own settings**, such as the community Weather plugin, stops until
  you press **Allow** for that site on the Plugins page.
- **The web interface installs its pages again** on your first visit; for hotspot mode, have `web-….bin` ready.
- **Languages:** the new labels exist in every language and arrive with the language-pack update Check for updates
  offers; until then they show in English.
- **Which file:** `firmware.bin` (X3, X4) or `firmware-<device>.bin` for the card, `full-install-<device>.bin` at 0x0.

### With thanks to

- **Justin Mitchell** (plugin device events, on-device crypto and book keys; the sleep picture cache,
  crosspoint-reader #4542; display guards, Free-Ink #212), **Arthur Tazhitdinov** and
  **Jadehawk** (plugin events and catalogs), **franssjz** (dictionary suggestions, book keys, the optimizer fix),
  **Jon Stieglitz** (screenshot names, crosspoint-reader #1589), **zuyan9** (the X3's idle power-off, Free-Ink #220),
  **InsiderPhD** (the Picco's calibrated gray levels, Free-Ink #223) and **Mikalai Kryvusha** (ids inside a paragraph,
  crosspoint-reader #4328).
- **John Stader** (sleep after a long download, crosspoint-reader #4538), **kanavnet** (long dictionary folder
  names, #4507), **Uri Tauber** (renaming in the web File Manager, #4547; landscape screenshots, #4457), **Julia
  Nguyen** (the Picco's touch after a restart, Free-Ink) and **Roman Fordinal** (the T5 S3 Pro's battery, Free-Ink
  #227).
- **Marcin Marczyk**, whose Month Wallpaper server draws the month calendar for Home.
- **aurimasrim** (Lithuanian, crosspoint-reader #4579), **KymAndriy** (Ukrainian, #4501), **winst0niuss** (Russian,
  #4427) and **Phạm Bình An** (Vietnamese, #4582), whose revised wording we took.

Source-level credits remain in the relevant files.

## 2.53 — 2026-11-16

**Faster book opens, Auto-Rotate and forward/back tilt.** A short release before the plugin work begins: books
you have not opened before show their first page much sooner, the X3 and the BOOX Picco turn the page to the way you
hold them, and the Picco and the T5 S3 show when they charge from a wall charger.

### Reading

- **A book or chapter opened for the first time shows its page sooner.** Measured with *The Odyssey*, opened at
  Book IV with nothing prepared: on the X3 the page shows after 3.8 s instead of 6.2 s, on the X4 Pro after 3.6 s
  instead of 9.2–9.6 s. A page of text is no longer drawn a second time when the rest of the chapter is ready; its
  page count keeps the `~` of an estimate until you turn the page. Page turns, opens and memory against CrossPoint,
  measured on the X3, the X4, the X4 Pro and the BOOX Picco:
  [Feature comparison](docs/feature-comparison.md#measured-speed-and-memory).
- **Normalize Font Size no longer reads the book twice on its first open** (about 2 s of *The Odyssey*'s, on the X3
  and the X4 Pro). The size of the book's running text is measured while its chapters are laid out. A book whose text
  is set smaller or larger than usual is laid out once more at that moment, keeping your place.
- **The reader starts faster when the card holds many fonts**, and has more memory to spare. On an X3 with 23 font
  families on the card: Home after 4.7 s instead of 5.4 s, with about 11 KB more free. The font list is now read when
  a screen first needs it, so the font picker, and the first font list after a start, take up to a second longer to
  open.
- Fix: a Hebrew or Arabic line laid out with little memory left could restart the reader.

### Auto-Rotate and tilt (X3 and BOOX Picco)

<img src="docs/images/motion/orientation-tab.png" width="220" align="right" alt="The reader bars' Orientation tab on an X3: Portrait, Landscape CW, Inverted, Landscape CCW and Auto-Rotate: On.">

- **Auto-Rotate** (Settings → Reader, and the reader bars' **Orientation** tab) turns the page to the way you hold
  the device: a quarter turn either way, or upside down, held for a moment. Lying flat or a quick flick changes
  nothing, and an orientation you pick by hand stays until you hold the device a new way. Off by default.
- **Tilt Direction** for **Tilt Page Turn** (Settings → Controls): **Forward / Back** turns pages by tipping the top
  edge away from you or toward you, beside the **Left / Right** twist there was before.

<br clear="right">

### Charging and touch

- Fix: on the BOOX Picco and the LilyGo T5 S3, a wall charger now shows the charging bolt, and "Charging" in System
  Information. Only a computer's USB port did before.
- Fix: on the BOOX Picco, pinch and rotate gestures you assigned were forgotten at the next start.
- Fix: a TrueType or OpenType font uploaded over another of the same file size, while the device's clock was not set,
  went on drawing the old one.

### Upgrade notes

- **Check for updates on 2.51 or 2.52 installs 2.53.** On 2.38 to 2.50, install once by hand, as under 2.51.
- **Books are not indexed again.** Your place, bookmarks and settings are kept.
- **TrueType and OpenType fonts install once more**, a few seconds the first time each is used, and books drawn in
  them are laid out again.
- **Languages:** the new labels (Auto-Rotate, Tilt Direction) exist in every language and arrive with the
  language-pack update Check for updates offers; until then they show in English.
- **Which file:** `firmware.bin` (X3, X4) or `firmware-<device>.bin` for the card, `full-install-<device>.bin` at 0x0.

### With thanks to

- **Justin Mitchell** (the motion-sensor driver, crosspoint-reader #2481) and **Julia Nguyen** (CrossInk's forward
  and back tilt).
- The reviewers of **SSafayet**'s crosspoint-reader #3787, whose comments led to the font and right-to-left fixes.

Source-level credits remain in the relevant files.

## 2.52 — 2026-11-15

**A sixth device, reader bars, search, Dark Mode and a new Weather screen.** The Onyx BOOX Picco joins the list, books
get reader bars with live layout settings and a full-text search, bookmarks stay on their text, and the recent list
holds 100 books.

Read the upgrade notes at the end of this section before you update.

### New device: Onyx BOOX Picco

- **Witch Reader runs on the BOOX Picco.** Power is Confirm, a double press is Back; the slide switch works the light
  or Dark Mode.
- **To install**, hold Power and Up (+) for 10 s, then use the [flasher](https://jpirnay.github.io/witchhunt-reader/).
  **Back up the whole flash first**: it is the only way back to Onyx's firmware. **Full install** lets Witch Reader
  update itself; **Update only** keeps Onyx's table, and every later update comes from the flasher again.

### Emergency mode and the flasher

- **An X3 or X4 that kept another firmware's partition table now says it runs in emergency mode**, where some features
  are slower or missing. Check for updates and SD-card updates keep that table. The interface language and
  hyphenation now work there too, read from the card.
- **A Full install with the [flasher](https://jpirnay.github.io/witchhunt-reader/) fixes it.** The SD card keeps
  everything: books, progress, bookmarks, settings, Wi-Fi networks, fonts.
- The flasher can back up a device's whole flash and write it back.

### Reading

- **Reader bars:** Confirm or a tap in the middle opens navigation, progress (with KOReader Pull and Push), layout,
  orientation and the reader menu.
- **Layout settings re-lay the page under the bars**, for this book only or for all books.
- **Search the book**, with whole-word matching, from the bars or the reader menu.
- **Bookmarks stay on their text after a font or layout change.** What the menus called starred pages is now called
  bookmarks everywhere.
- A book's own settings no longer vanish after you open ten other books.
- Chapters build and pages turn faster. Headings are no longer hyphenated.
- Fix: links to a chapter whose file name occurs in two folders, TrueType italics set as body text, pointed Hebrew and
  Arabic dictionary lookups.
- Fix: a chapter with many links could restart the X3; a picture dropped for lack of memory could upset the styles after
  it.

### Display and sleep

- **Dark Mode** (Settings → Display), with a schedule on boards with a light and a clock, and a moon button in the
  light drawer.
- **Weather, redesigned**, and each fetch saved as a picture for the Custom sleep screen.
- **X4 Pro:** faster page turns with One-Pass Anti-Aliasing. **LilyGo T5 S3:** no trace of the last screen.
- Fix: Crop sleep images that stayed blank or sat in a corner, the Home cover in Dark Mode, and sleep from a Dark Mode
  page.
- Fix: the Murphy's light drawer had no brightness slider; the empty "no open book" card was always in English.

### Library, File Transfer and sync

- **The recent list holds 100 books**, not 10. The Library no longer lists the firmware's own files.
- Fix: while File Transfer ran, a device on the same network could read the saved Wi-Fi, KOReader sync and OPDS
  passwords through the card's short folder name. If you used File Transfer on a shared network (hotel, office, café),
  consider changing those passwords.
- Fix: read-only books can be removed, and a failed delete keeps the book's position.
- Fix: a book copied over another with WebDAV, or a TXT deleted and added again, kept the old position.
- Fix: saved Wi-Fi networks and settings files are no longer cut short when memory is low.
- Fix: KOReader sync with BookLore or grimmory servers, and on an X4 whose clock is behind (#766).
- Backing out of joining a network returns to the screen you came from, not Home.
- Fix: an empty crash report after a restart without a crash.

### Upgrade notes

- **Check for updates on 2.51 installs 2.52.** On 2.38 to 2.50, install once by hand, as under 2.51.
- **Each book is indexed and laid out once more** on first open. Progress, bookmarks and settings are kept.
- **Confirm opens the reader bars**, not the menu. For the old way, bind Reader Menu under Controls → Button Actions.
- **Bookmarks** use a new file format; older files load, and older bookmarks are anchored to their text the first
  time their chapter is opened.
- **Delete Book Cache** with Reset now also resets the book's own settings.
- **Going back to 2.51** empties the recent list, ignores books' own settings and hides bookmarks changed on 2.52.
- **The web interface installs its pages again** on your first visit; for hotspot mode, have `web-….bin` ready.
- **Languages:** the new labels exist in every language and arrive with the language-pack update Check for updates
  offers; until then they show in English.
- **Which file:** `firmware.bin` (X3, X4) or `firmware-<device>.bin` for the card, `full-install-<device>.bin` at 0x0.

### With thanks to

- **Justin Mitchell** (crosspoint-reader #2705, #3947, #4472; Free-Ink #212, Picco display work #213), **Uri Tauber**
  (#3947, #4234, #4396), **Julia Nguyen** (#2968, CrossInk cd40105b), **Georg Kaindl** (#4325, #4373, #4471),
  **Eszter Schuffert** (matcha-reader #315, #508, #783, #802), **kanavnet** (#4442), **Mikalai Kryvusha** (#4329,
  #4330), **John Stader** (#4263), **Dr. Foulad** (Free-Ink #65), **Arthur Tazhitdinov** (#4216).
- **thegravityplan3-lab** (#212), **vntraam** (#221), **mirwena** (#750), **AMiniLegend** (#766) and
  **Plastic-armyman** (#736), for their reports.

Source-level credits remain in the relevant files.

## 2.51 — 2026-11-11

> **On 2.38 to 2.50, install 2.51 once by hand.** On those versions **Check for updates** finds 2.51 but cannot
> download it: GitHub answers a release download with a header line longer than 4 KB, which they refuse. Copy the
> release's `firmware.bin` (X3, X4), `firmware-x4pro.bin`, `firmware-lilygo.bin` or `firmware-murphy.bin` to the card
> and use **Settings > System > System Update > SD Card Firmware Update**, or flash it over USB, for example with the
> [Witch Reader flasher](https://jpirnay.github.io/witchhunt-reader/) (**Update only**, or **Full install** where the
> page asks for it). 2.51 reads such headers, so from 2.51 on **Check for updates** works again.

**More of the book's layout, a flasher in the browser, and updates over the air again.** Line spacing from 90 to 175 %, a
Paragraph Indent setting and separate margins. Code that keeps its indentation, CSS drop caps, boxed text and small
pictures inside a line. Black & White images on every board, grey pictures and visible grey text edges on the LilyGo
T5 S3, and an X4 Pro whose interface stayed in English gets its language back.

Read the upgrade notes at the end of this section before you update.

### Updates and installation

- **Check for updates downloads firmware again.** GitHub's download redirect now sends a header line of more than
  4 KB. The reader gave up at 4,096 bytes, so on every board the download failed after the update was found. Such a
  line is now skipped, unless it is one the download depends on. The web interface's setup page downloads its pages
  from a release the same way, and works again too. Versions 2.38 to 2.50 keep the old limit: see the note above.
- **The Witch Reader flasher** installs from the browser over USB, without a toolchain:
  [jpirnay.github.io/witchhunt-reader](https://jpirnay.github.io/witchhunt-reader/), in a Chromium-based browser or a
  Firefox newer than 151. Pick the device, connect it, and choose what to write:
  - **Full install**: boot loader, partition table and firmware. For a device coming from its original firmware or
    from CrossPoint, or whose partition table is not Witch Reader's. It gives an X4 Pro from the factory the flash area
    its interface language needs, and an X3 or X4 the faster-waking boot loader, which only a PlatformIO upload
    brought before.
  - **Update only**: the firmware alone, for a device that already has Witch Reader's partition table.
  - **Custom file**: a test build from a pull request.

  Everything on the SD card stays: books, progress, settings, Wi-Fi networks, fonts. After the firmware the flasher
  installs the web interface's pages over the cable, so they work without Wi-Fi. A locked device is sent to the
  SD-card update instead.
- **Full-install images on the release page:** `full-install-x3x4.bin`, `full-install-x4pro.bin`,
  `full-install-lilygo.bin` and `full-install-murphy.bin` hold boot loader, partition table and firmware, written from
  address 0x0 by any flashing tool. **SD Card Firmware Update** and Check for updates take the `firmware*.bin` files,
  as before.
- **The README links the flasher and CrossPoint's flash tools.** On an X4 Pro, CrossPoint's tools write the firmware
  only and keep the device's partition table, so an X4 Pro that still has its original table needs the flasher's
  **Full install**.

### Reading and layout

- **Line Spacing from 90 % to 175 %** (Settings → Reader): nine steps named by their percentage of normal spacing, and
  **Book's Style**. 95 % to 130 % are the former Tight, Normal, Wide, Extra Wide and Widest at the same spacing, so
  your choice and your pages stay as they were. In Chinese, Japanese and Korean books the steps are fixed distances,
  1.4 to 3 times the text size.
- **Paragraph Indent** (Settings → Reader): None, 0.5, 1, 1.5 or 2 em, or **Book's Style** (default, as before). A fixed
  step replaces the book's own first-line indent on running text, with **Extra Paragraph Spacing** on or off. Headings,
  table cells, centred text and hanging indents keep the book's, and Chinese and Japanese text indents by whole
  characters.
- **Top & Bottom Margin** and **Left & Right Margin** replace Screen Margin: 5 to 40 px each, in EPUB, TXT and
  Markdown. The update gives both the value Screen Margin had.
- **Black & White** for **Images** (Settings → Reader, the reader menu and the quick overrides). Pictures are drawn as
  black-and-white dots without the grey step, so a page with pictures turns like a text page: no extra refresh after
  it, and with **One-Pass Anti-Aliasing** a single refresh. Text keeps its anti-aliasing, and switching between Display
  and Black & White does not lay the book out again.
- **Code keeps its indentation.** Every `<pre>` block, and text the book sets with CSS `white-space` (`pre`,
  `pre-wrap`, `break-spaces`, `pre-line`), keeps its runs of spaces, its tabs (to stops of four) and its line breaks.
  Before, every run of spaces collapsed to one. A line too long for the screen wraps at a space, and a word wider
  than the screen is cut at the edge without a hyphen.
- Fix: each line of a `<pre>` block repeated the block's top margin (40 px between 24 px lines) and took a first-line
  indent of its own, which shifted every line of a code block.
- **Drop caps from CSS `initial-letter`**, on a paragraph's first element or its `::first-letter`, also inside
  `@supports (initial-letter: …)`. The cap spans as many lines as the book asks, at most six, and fewer where it would
  take more than half the column. Raised and sunken caps stand where the book puts them, and `::first-letter` rules
  match with the same selectors as any other rule.
- **Boxed text.** A block the book draws with a border or a background colour (a sidebar, a note, a letter, an
  epigraph, a code box) is framed on the page: solid, double, dotted or dashed borders up to 3 px, and a light grey
  shade behind black text. A box cut by a page break stays open at the break, and boxes nest. It needs **Embedded
  Style**; borders and shading in table cells and on words within a line are not drawn.
- **Small pictures inside a line of text.** An image at most two lines tall within a paragraph (an icon, a letter the
  font lacks, a small formula, an emoji, Japanese gaiji) is set in its line like a word, instead of splitting the
  paragraph around a centred picture. It sits on the baseline and follows `vertical-align`, `<sup>` and `<sub>`; in
  vertical text it stands upright as one character. A link around such a picture into the book is listed under
  Footnotes, and on a touch screen the picture is its tap target.
- **A picture the book shows at two sizes is decoded once for each**, instead of again every time it changes size, and a
  small PNG asks only for the memory it needs. On the X3 the icons on a chapter's first page are now drawn while the
  rest of the chapter is laid out.
- **Chapters with tables need about 11 KB less memory** while they are laid out. On the X3 the lowest free memory in a
  table-heavy appendix rose from 15.9 KB to 27.0 KB.
- Fix: a table cell that found no memory restarted the reader. The chapter now stops there, as at any other
  low-memory stop.

### Fonts

- **Kerning skips what the font tells it to skip**, as HarfBuzz does. A font's kerning table can leave out marks,
  ligatures or base letters, and the reader kerned those pairs anyway: Caecilia LT asks for none of its letter pairs
  to be kerned, and they were moved by 1–2 px. Among the Font Manager's families, the Grantha, Javanese, Lepcha, Tamil
  and Telugu fonts use such rules.
- **The web interface's Font Manager:**
  - **Upload a font** takes `.ttf` and `.otf` files as they are, a `.woff` is unpacked in the browser first, and
    `.cpfont` works as before. Replacing a font of the same name asks first.
  - **Language packs** have a panel of their own under **Languages**, in three groups (interface, CJK titles,
    hyphenation), with their status, the number of updates, **Update all packs** and **Delete**. Deleting the pack of
    the interface language says that the menus turn English.
  - Font lists are sent one family at a time, so a long list no longer needs memory for all of it at once. On the X3
    the catalog left 4.5 KB of memory free; it now leaves 68 KB.

### Interface languages

- **X4 Pro: the interface language is back.** An X4 Pro installed over its original firmware stayed in English since
  2.41, with its language pack on the card. SD-card and over-the-air updates keep the partition table a device came
  with, and the factory table has a flash area of 80 KB, or none, too small for the 128 KB an interface language
  takes since 2.41. Such a device now keeps that area, with the interface language and the font cache, in its PSRAM
  and saves it to the card as `/.crosspoint/flash-area.img` (3.4 MB) before it sleeps or restarts and when a book
  closes. A **Full install** with the flasher gives the device its own flash area instead.
- **System Information** has a **Flash area** row (where that area is, with the partition table's `spiffs` partition
  below it), and its **Language** row says why a language is not in use: `no pack`, `bad pack`, `no flash area`,
  `area too small` and so on. Please quote both rows when you report an interface that stays in English.
- **The Greek keyboard has a colon:** hold ; on the capital letters, as on a Greek keyboard, instead of going to the
  symbols page.
- The new labels (Black & White, Paragraph Indent, the two margins, Flash area) are translated in every language.

### Display on the LilyGo T5 S3

- **Pictures in grey.** With **Images** on Display, a page with JPEG or PNG pictures goes out in shades of grey
  instead of black-and-white dots, with one full refresh, so it flashes once. Each picture's grey version is kept in
  the book's cache on the card and made ahead of the page: a page with a large progressive JPEG comes up in 3.7 s once
  its grey version is on the card, against 9.0 s while it has to be decoded. Text pages, GIF pictures and **Black &
  White** are unchanged.
- **Text anti-aliasing shows its greys.** Both grey levels came out nearly black; they now come out as a dark and a
  light grey. A page turn takes 13 fewer panel frames: 1.0 s instead of 1.4 s (median of 12 turns). If you set **Text
  Darkness** lighter to make up for the dark edges, try Normal again.

### Network

- Fix: a secure connection went ahead without its host-name check when there was no memory to set the check up, and
  would then have accepted a valid certificate for any host. It is now refused.

### Upgrade notes

- **From 2.38 to 2.50, install 2.51 once by hand** (SD card or USB, see the note at the top of this section). Check for
  updates works again from 2.51 on.
- **Every chapter is laid out again the first time you open it**, and each book's stylesheet is compiled again,
  because both formats changed. Your place, bookmarks and reading progress are kept. Pictures are decoded once more as
  well, since their cached copies are now kept per drawn size.
- **Settings carry over.** Line Spacing keeps your choice in its new numbering, and Top & Bottom and Left & Right Margin
  both take your Screen Margin. Going back to 2.50 or older shifts Line Spacing, also a book's own (100 % comes back as
  Wide), and resets Screen Margin to its default, until you set them again. Black & White images show as Display
  there.
- **A TrueType family whose kerning depends on the new rule is installed again once**, the first time it is loaded: among
  the Font Manager's families, the Grantha, Javanese, Lepcha, Tamil and Telugu fonts. Every other family keeps what it
  installed. A `.cpfont` font keeps its kerning pairs until it is converted again.
- **X4 Pro installed over its original firmware:** the first start writes `/.crosspoint/flash-area.img` (3.4 MB) to the
  card, about 2.4 s once, and rebuilds the interface language from its pack. Leave the file on the card: deleting it
  costs that rebuild again, and your TrueType fonts are installed again. After a **Full install** the reader uses its
  own flash area, and the file can go.
- **Language packs:** the new labels show in English until **Check for updates** has updated your language's pack,
  which it offers once 2.51 is installed.
- **The web interface installs its pages again on your first visit**, because they changed. On your Wi-Fi network this
  happens by itself. For hotspot mode, have the release's `web-….bin` ready, or let the flasher install the pages over
  USB.
- **Which file to flash:** the flasher brings its own. For an SD-card update: `firmware.bin` for the X3 and X4,
  `firmware-x4pro.bin` for the X4 Pro, `firmware-lilygo.bin` for the LilyGo T5 S3 and `firmware-murphy.bin` for the
  Murphy M3. For another flashing tool, written from 0x0: `full-install-x3x4.bin`, `full-install-x4pro.bin`,
  `full-install-lilygo.bin` or `full-install-murphy.bin`.
- **Translations:** the strings new in this release were machine-translated in every language, except Black & White in
  Catalan, Spanish, Italian, Vietnamese, Swedish and Hebrew, which use the wording of CrossPoint's translators.
  Corrections are welcome.

### With thanks to

- **vita5656**: the report and the patient answers behind the X4 Pro's interface language (#733).
- **Georg Kaindl**: kerning that honours the font's lookup rules (Free-Ink/freeink-sdk #197).
- **Justin Mitchell**, with **Uri Tauber** and **Sung-jin Brian Hong**: boxed text, and the layout work of
  crosspoint-reader #3891 that CSS `white-space` and `initial-letter` follow. **Sung-jin Brian Hong** also: the
  frame under the line above a box, and the 90–175 % line spacing range (crosspoint-reader #4174).
- **Julia Nguyen** (CrossInk): small pictures inside a line of text, the shading and the fieldset outline of boxes,
  and the separate margins.
- **eunchurn**: the Black & White image mode in CrossPoint (crosspoint-reader #4160), whose setting this one matches.
- **Leopoldo Pla Sempere**, **Matteo Scopel**, **Phạm Bình An**, **Stefan Blixten Karlsson** and **Uri Tauber**, whose
  CrossPoint translations of Black & White six languages use (crosspoint-reader #4208, #4217, #4229, #4232).

Source-level credits remain in the relevant files.

## 2.50 — 2026-11-10

> **Known issue: Check for updates cannot download firmware (2.38 to 2.50).** GitHub now answers a release download with
> a header line longer than 4 KB, which these versions refuse, so the download fails after the update was found. To get
> the next release, update once from the SD card: copy the release's `firmware.bin` (X3, X4) or `firmware-x4pro.bin`,
> `firmware-lilygo.bin`, `firmware-murphy.bin` to the card and use **Settings > System > System Update > SD Card
> Firmware Update**, or flash it over USB. The release after 2.50 fixes this, and updates over the air work again from
> there.

**Faster. More fonts. More layouts. More languages.** Everything since 2.40, including the 2.41 release candidate, and the X3 and X4 get all of it.

- **Faster:**
  - **One-Pass Anti-Aliasing** puts a page and its grey edges up in one refresh.
  - Flipping no longer waits for the grey.
  - Very large books open in seconds instead of minutes.
- **More fonts:**
  - TrueType and OpenType fonts on every device.
  - **Publisher Fonts** reads a book in the fonts it brings.
  - **Serif**, made from Source Serif 4, replaces Bookerly.
- **More layouts:**
  - Vertical Chinese, Japanese and Korean.
  - Right-to-left Hebrew, Arabic, Persian and Urdu.
  - Ten shaped Indic scripts, and Burmese.
  - Closer support for the book's CSS.
  - **Avoid Widows & Orphans**.
  - **Normalize Font Size** for books that shrink all their text.
- **More languages:**
  - The interface in 30 languages, and hyphenation in 32.
  - Every language but English comes as a small pack on the SD card, offered when needed.
- **One more device:** the Murphy M3.

Read the upgrade notes at the end of this section before you update.

### Languages and scripts

- **Chinese, Japanese and Korean books** are laid out by CJK rules once a CJK font is installed. Lines break between characters, and no line starts with a closing mark or ends with an opening one (kinsoku). Punctuation takes the widths CJK layout gives it, justified lines end flush, characters sit on a whole-em grid, and a line one character too long first squeezes its punctuation before it breaks earlier. A small gap separates CJK and Latin text. Korean words split between syllables at a line end. **Line Spacing** steps for a CJK book are fixed distances, 1.5 to 2.2 times the text size, as the CJK layout guides recommend.
- **Ruby (furigana) is drawn above its base** at half size. It used to follow its base in brackets: 吾輩（わがはい）. **Emphasis dots** (傍点) that a book sets with `text-emphasis` sit above their characters.
- **Vertical text.** A Japanese, Chinese or Korean book that asks for vertical writing is set in columns, read top to bottom, with the columns running right to left and the pages turning right to left. **Vertical Text** (Settings → Reader → Layout) decides: "Automatic" (default) follows the book. On a vertical page, 、 and 。 sit in the top-right corner of their cell, small kana are nudged into place, Traditional Chinese marks are centred, numbers the book marks `text-combine-upright` stand upright across the column (tate-chu-yoko), and a lone picture is centred.
- **A CJK book draws in a CJK font.** With a Noto CJK family as the reader font, the book's language picks the regional sibling (Japanese, Simplified or Traditional Chinese, Korean) when it is installed. A book tagged `cn` is now laid out as Chinese.
- **Hebrew books** read right to left, with Latin words and numbers inside them left to right, and the niqqud on its letter. Lists and tables start on the right, and the book's `dir`, `<bdi>` and `<bdo>` take effect. The Font Manager offers **NotoSansHebrew** and **NotoSerifHebrew**; a Hebrew, Yiddish or Ladino book uses one by itself when your reader font has no Hebrew letters.
- **Arabic, Persian and Urdu books** join their letters, place their vowel marks and run right to left. The end-of-ayah sign (۝) and the other Arabic number signs are drawn around the digits after them, as a Quran shows its verse numbers. The Font Manager offers **NotoNaskhArabic** and **NotoSansArabic**.
- **Books that turn their pages right to left** (vertical books, and Hebrew and Arabic-script books) do so, and links are read in reading order. **Page Turn Buttons** (Settings → Reader) decides what Left and Right do in them: "Follow Book" (default) makes Left show the next page, "Fixed" keeps your buttons as they are. On a touch screen the page swipes mirror too.
- **Ten Indic scripts are shaped.** Hindi, Marathi, Nepali, Sanskrit, Bengali, Assamese, Punjabi, Gujarati, Odia, Tamil, Telugu, Kannada, Malayalam and Sinhala books get their conjuncts formed and their vowel signs, reph and nukta placed. The Font Manager offers Noto Sans and Noto Serif for each of the ten scripts. A chapter in these scripts takes longer to prepare the first time you open it: on the X3, 6.9 s for a 2,593-word Hindi chapter against 2.6 s for a Latin one of the same length.
- **Burmese books** (and Mon, Shan and S'gaw Karen) are shaped in **NotoSansMyanmar** or **NotoSerifMyanmar**, and their lines break between syllables, since Burmese puts spaces only between phrases. The text must be Unicode: a book in the older Zawgyi encoding is not converted.
- **A book offers the font it needs.** A book in a script your reader font lacks, with no Noto family of that script on the card, used to draw boxes with no hint why. Opening it now asks whether to download the family it would use (Noto Sans when your reader font's name contains "Sans", otherwise Noto Serif), in the same question as a missing hyphenation pack. **No** is remembered for that script.
- **Titles in every script, outside a book too.** The menu fonts now carry Hebrew and Greek, and Arabic, Persian and Urdu titles join in them without a download. Hebrew and Arabic titles are drawn right to left instead of mirrored. Indic titles show their vowel signs in visual order and are shaped in the last book's font, as are Burmese ones. Chinese, Japanese and Korean titles are drawn whole with an interface pack (**ChineseUI**, **ChineseTradUI**, **JapaneseUI** or **KoreanUI**) from the Font Manager, instead of with boxes.
- **Hebrew, Arabic and Greek keyboards**, and an entry field that handles right-to-left text.
- Fix: a link of several CJK characters could not be tapped.
- Fix: a Burmese word between two Hebrew or Arabic words was drawn reversed.

### Interface languages and packs

- **The interface comes in 30 languages.** New are Simplified Chinese, Japanese and Korean, with menu fonts that carry their characters, and Hebrew, Arabic (Modern Standard Arabic) and Persian, whose text runs right to left while the screens keep their layout.
- **Every interface language but English is a pack on the SD card**, 10–15 KB each, listed in the Font Manager as **Language-German** and so on. Picking a language under **Language** (Settings → System) whose pack is missing asks whether to download it, in one question with the language's hyphenation pack (or, for Chinese, Japanese and Korean, its interface pack) when that is missing too. The firmware is 179 KB smaller on every board, and a translation fix no longer needs a firmware release. Without Wi-Fi, copy the pack (`de.cplang` for German) to `/.crosspoint/lang/` and restart.
- **Hyphenation for 32 languages, 22 of them new:** Dutch, Czech, Danish, Slovenian, Lithuanian, Catalan, Belarusian, Finnish, Turkish and Hungarian, and Hindi, Marathi, Sanskrit, Bengali, Assamese, Punjabi, Gujarati, Odia, Tamil, Telugu, Kannada and Malayalam, which break a line between two syllables without a hyphen. English is built in; the other 31 are downloadable packs, in the format CrossPoint and CrossInk use, and packs CrossInk put on the card are used as they are. Taking hyphenation out of the firmware made the X3 and X4 image 312 KB smaller.
- **A book offers its language's hyphenation pack** when it opens, with **Hyphenation** on, before its first page is laid out. **No** is remembered for that language. Home asks once after a start for the interface language's pack, and the web interface's Fonts page lists the packs too.
- **Check for updates also looks for newer language and hyphenation packs** once the firmware is up to date, or its update declined, and offers to update them: "Language and hyphenation pack updates: N". Fonts are not part of it.
- The seven labels every language lacked (Vertical Text, Automatic, Page Turn Buttons, Follow Book, Fixed, Extra Wide, Widest) are translated.

### Fonts

- **TrueType and OpenType fonts on every board, the X3 and X4 included.** Copy a family's `.ttf` or `.otf` files into `/.crosspoint/fonts/<Name>/`, or download one in the Font Manager. Each character is drawn from its outline the first time it is used and kept in flash, so later pages and later starts read it from there.
  - Kerning, and the fi, fl, ff, ffi and ffl ligatures, as the font's own tables say.
  - Headings, CSS font sizes and drop caps are drawn at their own pixel size, so a drop cap is as sharp as the body text.
  - OpenType fonts with CFF outlines (`.otf`) are drawn exactly as FreeType draws them.
  - A family without a bold file draws bold text emboldened, and one without an italic file draws italic text slanted.
  - A font too large for the flash reads its outlines from the card, only for characters it has not drawn before.
  - When the font memory fills, as a CJK font soon does, it keeps the characters you use and drops the rest, instead of being wiped at the next book.
- **Publisher Fonts** (Settings → Reader, default **Off**) reads a book in the fonts it embeds. **Body Text** uses the book's body font, **Accents** keeps your font for the body and draws the book's other fonts where it uses them (a heading, a quotation, an emphasised word), and **All Text** does both. Up to three of the book's other fonts are drawn, word by word, found across the whole book and ranked by how much text they set. It needs **Embedded Style**; the fonts are copied out of the book under its first "Indexing" popup, and WOFF, WOFF2, font collections and encrypted fonts are not used.
- **Publisher Fonts for one book:** the reader menu has a row (Default, Off, Body Text, Accents, All Text) that overrides the setting for the open book.
- **Serif replaces Bookerly** as the built-in reading font. It is made from Adobe's Source Serif 4 (Caption) under the SIL Open Font License, while Bookerly is Amazon's proprietary font. It covers every major Cyrillic language, including Bashkir, Tajik and Chuvash, and a Noto Sans fill-in carries the characters Bookerly had and Source Serif lacks. Pages come out about the same: chapter 5 of *Pride and Prejudice* at 14 pt takes 73 pages on the X3, against Bookerly's 74. The firmware is 70 KB smaller.
- **Font Manager:** Chinese, Japanese and Korean as eight OpenType families (each language as sans serif and serif, 1.6–7.0 MB), the twenty Indic families, and the Hebrew, Arabic and Myanmar ones. These 34 script families are left out of **Download All**: install your language's from its own row.
- **20 pt is the 18 pt face enlarged**, as 22, 24 and 26 pt already were. The flash that freed (506 KB) made room for the TrueType work.
- **Text drawn smaller than its font** (notes, captions, superscripts, small capitals) is shrunk with anti-aliased edges, as enlarged text already was, instead of losing rows of pixels.
- **Body text in Calibre-converted books is drawn at the size you chose.** A paragraph that undoes the book's root font size was drawn at 89 %, shrunk from the font with jagged stems.
- Fix: the downloadable `.cpfont` families lacked €, ™, № and the minus sign, and some kerned pairs took the wrong value. They were rebuilt.
- Fix: a TrueType font without a replacement character draws its own missing-character box, where the character used to vanish, and a damaged `.cpfont` record draws as a box instead of being read past its end.
- Box-drawing characters (Markdown tables, tree listings in code) are drawn as `-`, `|` and `+` instead of replacement diamonds.
- Fix: a font upload through the web interface that failed could cut short or delete the installed font. Retry after a failed font list now fetches the list again.

### Reading and layout

- **Normalize Font Size reads a book at its running text's size.** A book that sets all its text smaller or larger was read at that size: *Die Bücherdiebin* sets every paragraph `small`, so at 14 pt it looked like 10 or 11 pt. The size of a book's running text is now measured once, under the first "Indexing" popup, and taken as your font size, with headings and small print in proportion. On the X3, chapter 12 of that book at 14 pt now takes 19 pages with **Embedded Style** on, as it does with it off, instead of 13. A book whose text is already at your size is laid out as before. The CSS size keywords now follow the CSS Fonts 4 scale (`small` is 8/9 of the body, not 0.8).
- **Avoid Widows & Orphans** (Settings → Reader, default **ON**). A page ends early rather than leave a paragraph's first line alone at its foot, or its last line alone at the top of the next page, and a heading moves to the next page unless it fits with two lines of its text. With a large font a page can end up to two lines short; turn it off to fill every page.
- **A font, size or margin change keeps you at the same text**, not the same page number, also when the book is opened again.
- **The book's stylesheet is followed more closely:**
  - a block's bold or italic reaches the blocks inside it;
  - `page-break-before` and `page-break-after` act;
  - rules apply by specificity, then by stylesheet order;
  - compound (`.a.b`), descendant (`blockquote p`) and child (`div.poem > p`) selectors match;
  - `inherit` keeps the parent's weight, style and alignment;
  - class and id names match case-sensitively, as Kindle and ADE match them;
  - small capitals no longer turn Ł into ŀ, shrink ł, ń, ž, ÿ, Greek and Cyrillic letters too, and draw "fi" as two letters.
- **More HTML is laid out as blocks:** `dl`, `dt`, `dd`, `figure`, `figcaption`, `center`, `address`, `header`, `footer`, `nav`, `details` and the like used to run inline. `<center>` centres everything inside it.
- **Paragraph Alignment sets the running text only.** What the book centres, or sets to the far side, stays there. An `<hr>` the book hides is not drawn: *Project Hail Mary*'s 86 section breaks showed a half-width line.
- **Dashes and spaces:** a line may end after a dash, and a dash takes no stretched gap. A Unicode space or hyphen the font lacks no longer draws a box, and the space takes its proper width.
- Fix: with Hyphenation off, the default, every line of an indented paragraph was laid out one indent short and justified looser. Only the first line is indented now.
- **Contents and covers:**
  - an EPUB 3 contents list with few entries gives way to the NCX, which lists every chapter (Amazon-converted books showed almost no chapters);
  - contents entries that name their chapter by file name alone open it;
  - a cover named as an SVG wrapper shows the picture inside it;
  - a book that names no cover finds its cover picture, not a title banner.
- **Chapter fixes:**
  - sub-chapter titles land on the right pages right after a chapter is laid out;
  - text declared too small to read (watermark spans) is left out;
  - pictures with a missing or wrong file extension are shown;
  - a footnote link to a `<span>` opens the note's page;
  - a note's Return link takes you back instead of one detour deeper.
- **Back after following a link lands on the page you followed it from.** It landed about four pages earlier.
- **The status bar's chapter page count firms up.** The reader now lays out the rest of a chapter in the background, so its "~" estimate becomes a count.
- **The chapter list wraps long titles** onto a second line instead of cutting them.
- **The reader menu names the current chapter**, and **Auto Turn** takes any interval from 5 to 120 seconds.
- **Markdown:** pipe tables are drawn as a grid with their column alignment, inline code sits in a thin frame, and a wrapped line of a code block hangs indented.
- Fix: XTC books made by xtctool failed on every page with "Page load error".
- Fix: a book whose XML names carry prefixes (`ns0:package`) did not open.

### Display and refresh

- **One-Pass Anti-Aliasing** (Settings → Reader, default **Off**; X3, X4 with an SSD1677 panel, X4 Pro with a UC8179 panel, Murphy M3). A text page and its grey edges arrive in one refresh, so there is no second flicker when the grey lands, and the edges stay while you flip quickly. The edges use one grey level instead of two, and pages with pictures keep the two steps.
- **Flipping through pages no longer waits for the grey pass.** A press cancels it, and it starts 400 ms after the black-and-white page, so a reader who stays on the page still gets the greys. The picture on the page you are looking at is decoded before the rest of its chapter is laid out.
- **A book opened from the Library, All Files or the bookmark list starts on a clean refresh**, as one opened from Home did: the list or cover grid no longer ghosts into the first page. On the X3 that costs about 0.1 s.
- **Fast AA (X3 only) is gone.** It had done nothing since the display driver changed.
- Fix (X3): now and then the page on screen was drawn again about a second after a turn, which made the turn take 2.2–6 s and lost its anti-aliasing.
- Fix (X3): a sleep cover shown straight from the reader let the last page show through its light grey.
- Fix (T5 S3): the reading light drawer is drawn over the page.
- Fix: from the first press on Home, every menu entry showed twice (X4, X3 and X4 Pro, with Lyra and Lyra Carousel).
- **Smaller layout fixes:** on Lyra's Home card a long title or author steps down a size before it is cut, and the menu icons sit level with their labels. Screen content starts below the header and clear of the hint boxes, so the OPDS book page no longer draws over the header, and progress screens show the percentage once.

### Library, Home and settings

- **Clear Reading Cache asks whether to keep bookmarks and reading progress.** **Keep** leaves each book's reading position, bookmarks and link Back history.
- **A long touch on a library row or cover opens its options** on a touch screen, in every library view but the folder picker. It used to open the book.
- **The first Library visit after a start is quick on a large card:** 2.4 s instead of 42 s on a card with 1,790 folders in one folder.
- **The font settings sit together** under the **Reader Font** heading in Settings → Reader: Reader Font, TXT/MD Font, Font Manager and Publisher Fonts.
- Fix: setting a picture as the sleep image took effect on one press; it now asks first.
- Fix: a password field opened on a stored password showed its last character, and each Delete uncovered the one before. It now shows only a character you have just typed, and the whole character, not one byte of an `ú`.
- Fix: on a touch board, a start where the touch probe missed reset the touch settings.
- **Percent jumps** find their chapter in about 11 reads instead of one per chapter, and **Reading Stats** files reading past midnight under both days.

### Dictionary

- **Lookups on Chinese and Japanese text** take the longest dictionary word that starts at the cursor, show every entry, and draw them in the reader's font.
- **The dictionary works on vertical pages.** Before, its row was hidden there.
- **A word the dictionary lists twice shows every entry**, a synonym of several headwords shows them all, and entries that name their own types are read.
- **The right headword:** the exact-case headword wins over capitalised variants, a capitalised word with accents finds its lowercase headword, and guillemets, ¿, ¡ and CJK punctuation are taken off a word's edges.
- A styled definition is hyphenated by the open book's language, not by the last book laid out.
- With Power set to turn pages, it turns a definition's pages too.
- Fix (X3): a compressed (`.dict.dz`) dictionary failed on a CJK page with "Not enough memory".
- Fix: a large definition needed a second copy of itself and could restart the reader.

### Devices

- **The Murphy M3 is supported**: an ESP32-S3 board with a 240 × 416 panel, three keys and touch, built on the hardware notes of mr-tbot's Crosspoint-Murphy-M3.
  - text, sleep covers and pictures in four levels of grey;
  - its reading light;
  - its clock chip is used, so a file written before the first time sync is no longer dated 1980;
  - USB Drive at 712 KB/s;
  - short taps register, and a tap on a hint box is a tap, not a long press;
  - less ghosting on black-and-white screens, for 0.1 s more per quick refresh;
  - **Refresh Frequency** above 9 takes effect.
- **The X3 and X4 run all of it**: TrueType fonts, every script with its shaping, vertical text, the packs and Publisher Fonts.
- **Files are dated right from the start.** The clock and its time zone are restored before the first file is written; files written early in a start used to get UTC after a restart, or 1980 after a cold start.
- On a board with a clock chip, the clock no longer loses about a second at every sleep.
- **The SD card runs at 40 MHz on boards with a native SD bus**, as was always intended: an X4 Pro read a 564 KB font in 185 ms instead of 303 ms.

### Sync, network and web

- **KOReader sync:**
  - a progress record that holds only a percentage (Calibre-Web NextGen's web reader, Kobo) is read; it used to count as no record, and smart sync uploaded over it;
  - **Authenticate** in Settings has the memory a secure connection needs;
  - a book opened with a sync on open is the one the sync reopens;
  - the page on screen survives a sync, leaving the book, and a restart to recover memory;
  - a document id that failed to compute is not kept.
- **OPDS catalogs:**
  - "Previous page" links written as `rel="prev"`, covers and downloads without a type, and books in formats the reader cannot open (listed as "Format not supported") all work;
  - a refused login says "Authentication failed";
  - Project Gutenberg's catalog and its search work;
  - a catalog without a login continues past a certificate the reader cannot check.
- **Passwords:** OPDS and KOReader passwords survive a card that comes from another reader.
- **Connections:**
  - login details are no longer sent along a redirect to another server;
  - secure connections are seeded from the hardware random number generator;
  - addresses are escaped before they go out;
  - a host name that does not resolve fails at once.
- **Web interface:**
  - names uploaded from a Mac are stored so Finder can see them;
  - a dialog survives a text selection dragged out of it;
  - plugins install again, and in-place Optimize works;
  - a browser that stops reading no longer holds the server;
  - very long file names are listed;
  - the hotspot's login page opens on phones;
  - an upload that breaks off keeps the file it would replace.
- **The web interface stays installed across firmware updates that leave its pages unchanged.** Every new firmware used to ask for it again.
- Fix: in 2.41RC, **Download** on the web interface's setup page failed on every board. It now fetches the pages from the release's own tag.

### Speed

- **Very large books open quickly.** A book of 1,732 chapters kept the "Indexing" popup up for 431 s on the X3; the popup now takes 4.9 s, and the first page shows at 7.6 s.
- **Arabic and Hindi chapters are laid out 21–24 % faster on the X3.** On the S3 boards a larger word cache saves a further 10 % (Arabic) to 20 % (Hindi), measured on the Murphy M3.
- **A chapter opened for the first time shows its first page 0.17–0.30 s sooner on the X3**, because it is laid out while the "Indexing" popup is drawn.
- **The X3 prepares the next page again with book fonts.** With a book's fonts loaded (Publisher Fonts' Accents or All Text, a TrueType reader font with a book's accent fonts, or a CJK font read from the card), it prepared none.

### Stability fixes

- Fix: a damaged bookmark file made the reader restart in a loop. It now keeps what comes before the damage.
- Fix: corrupt files no longer crash the reader: an EPUB entry that claims to be 4 GB, a PNG with a bit depth its colour type does not allow, or an SD read that fails.
- Fix: a folder of many books, and very long chapters, no longer run the reader out of memory.
- **Replacing or moving a file never loses it**, whether it is an upload, a download or a WebDAV move. A finished book moved to `/COMPLETED` keeps its progress and bookmarks, and a WebDAV move between two spellings of one file keeps it.
- Fix: an upload the memory had no room for restarted the reader; it is now refused.
- Fix: the list of recent books could restart the reader when memory was short.
- Fix: a picture extracted from a book in error could be kept for good.
- **Pages with pictures and several fonts** free font memory before they give up on a picture, which used to leave a blank area.

### Upgrade notes

- **Every book is indexed and laid out once more the first time you open it**, because the book index, the compiled stylesheets and the chapter layouts all changed. Your place, bookmarks and reading progress are kept.
- **Your interface language stays.** On the first start after updating from 2.40 or 2.41RC, the reader writes the language it kept to the card as its pack, with no download. Chinese, Japanese and Korean, which only 2.41RC had, are downloaded once. Removing a language's pack in the Font Manager makes the interface English from the next start.
- **Hyphenation for any language but English needs its pack.** 2.40 had German, French, Spanish, Italian, Portuguese, Polish, Swedish, Russian and Ukrainian built in. Their books are laid out without hyphenation until the pack is installed; a book offers it when it opens, and Home asks for your interface language's pack. On the X3 and X4 a pack is copied into the reader's flash once, about a second for German.
- **Bookerly is gone.** If you read in Bookerly, you now read in Serif, with no setting to change.
- **CJK fonts:** 2.41RC's three bitmap CJK families are no longer offered. The Font Manager offers eight OpenType families instead.
- **Fast AA (X3 only)** is gone from the settings.
- **The web interface installs its pages again on your first visit**, because they changed. On your Wi-Fi network this happens by itself. For hotspot mode, have the `web-….bin` file from the release page ready.
- **Which file to flash:** `firmware.bin` for the X3 and X4, `firmware-x4pro.bin` for the X4 Pro, `firmware-lilygo.bin` for the LilyGo T5 S3 and `firmware-murphy.bin` for the Murphy M3.
- **Translations:** the Chinese, Japanese and Korean interfaces are machine translations that no native speaker has reviewed yet. Hebrew, Arabic and Persian take about 300 strings each from crosspoint-reader's translators, and the rest are machine translations. The strings new in this release were machine-translated in every language. Corrections are welcome.

### With thanks to

- **Justin Mitchell**: the one-pass anti-aliasing core from Free-Ink, the ideas behind Publisher Fonts (crosspoint-reader #3934) and the layout fixes of #3891, and escaped addresses.
- **Uri Tauber**, **Husam Younis** and **Amin Alaee**, crosspoint-reader's Hebrew, Arabic and Persian translators, whose wording the new interfaces use. Uri Tauber also designed the hyphenation pack format and fixed dictionary and justification bugs; Husam Younis placed the Hebrew and Arabic marks on their letters; Amin Alaee made Power turn a definition's pages.
- **Lef** and **Somnius** (CrossInk-Indic): Burmese shaping and line breaks.
- **SSafayet**: the Indic shaper tables (crosspoint-reader #3787).
- **Sung-jin Brian Hong**: CJK line-break rules and Korean syllable breaks from crosspoint-reader, and upload names from a Mac. With **Bob Vincent**, **Zach Nelson** and **Husam Younis**: the bidi library from crosspoint-reader.
- **Phạm Bình An**: ruby, dictionary and missing-character fixes, and line ends after a dash.
- **Julia Nguyen** (CrossInk): damaged bookmark files, prefixed XML, dash breaks, reading past midnight in the statistics, the X4's battery percentage and quicker percentage jumps.
- **syfq91** (witchling-reader): the cover fallbacks, OPDS catalog fixes, a stylesheet fix, the keyboard's distance from the side hints, and the reports behind Avoid Widows & Orphans, the chapter page count and the 2.41RC web setup.
- **Arthur Tazhitdinov**: the web interface and network fixes (stalled browsers, long file names, the hotspot login page, host names, escaped addresses).
- **Leopoldo Pla Sempere**: the font list's Retry, whole characters in password fields, the Home cover's edge and `inherit` in stylesheets.
- **Tuan Q. Nguyen**: touch settings after a missed probe, Wi-Fi names cut by width, and the SD card's free-space search.
- **phucisstupid**, **sabraman**, **Sidney San Martín** and **Adrian Ratiu**: corrupt files, failed reads, uploads and WebDAV moves that keep their file, long chapters and large folders.
- **Waqas Razzaq**: the SD card at 40 MHz. **Laurenz Mädje**: the Hungarian hyphenation pack, from NAGY Bence's Huhyphn patterns. **Sylve**: finished books that keep their place.
- **Micah Halter**, **Daviex** and **Dr. Foulad**: KOReader sync records, document ids and login details kept off redirects. **Rory Chatterton**: secure connections seeded from the hardware.
- **Ryan Jarvis**, **Hoang Manh Linh**, **OSAKANA TARO**, **artwen**, **Maciej** and **Ruslan Sukharev**: contents lists, covers, pictures, watermark spans and footnote links.
- **Lennon Anderson**, **PrashikshitSaini**, **Anton Lijcklama à Nijeholt** and **Esben Sorig**: dictionary headword fixes.
- **Stefan VanBuren** and **Eszter Schuffert**: converted-font characters, kerning and damaged font records. **Daniil Pankov**: XTC books from xtctool. **Crestwave**: dialogs in the web interface. **DarkStarDS9** and **Phillip Suh**: log and serial fixes.
- **mr-tbot**, for the Murphy M3 hardware notes, and **roman910dev** and **a1exb0nd** for the reports behind the Markdown tables and code, the chapter list and the footnote Back fixes.

Source-level credits remain in the relevant files.

## 2.40 — 2026-10-13

Everything since 2.37. Your books have one Library screen, with tabs for Recent, New and Authors and a view of their covers, and an SD-card font offers the sizes it was made in. KOReader sync lands on the exact page, the lists move with one set of buttons, and fonts and firmware updates download from GitHub again. The web interface has a new design and many new pages, and lives on the SD card: the first time you open it after updating, it installs itself (see the [Web Interface Guide](docs/webserver.md)). Every language is now translated in full.

### Library

- **One Library screen, with four tabs: Books, Recent, New and Authors.** Browse Files and Recent Books are now its first two tabs, and Home has a single **Library** entry, which opens on the tab you left. Hold **Up** or **Down** to change tab (their hints read "Up / Tab" and "Down / Tab"), or tap a tab on a touch screen. Each tab keeps your place while the Library is open, and closing a book returns to the tab, the folder or author, and the row you opened it from.
- **New lists the ten books added to the card most recently, and Authors everyone who wrote a book on it.** Authors are listed surname first ("Pratchett, Terry"), each with the number of their books; open one to see their books by series and then title. The author comes from an `.opf` metadata file beside the book if there is one, and its sort name decides where the author is filed; without one, the last word of the name comes first. Both tabs read an index of the card's books that is kept on the card and brought up to date when the card changes: books added or removed on the device, through the web interface, Calibre, an OPDS catalogue or USB Drive are noticed by themselves, and **Refresh library** in the options menu picks up anything copied in a computer's card reader that the Library missed. A book that has never been opened is read once for its author, so the first visit takes a while on a large card; the header shows **Indexing** while it runs. Up to 2,000 books are indexed.
- **Three ways to show books: Filenames, Details and Covers**, chosen with **Book view** in the options menu, separately for each tab. **Details** shows each book's title, with the author and series under it ("Thomas Mann · Werke #3") and how far you have read: a percentage, or **Finished**. **Covers** shows a grid of whole covers with the title and author under each, a bar along the bottom of a book you are reading and a folded corner on one you have finished. A folder is drawn as a folder, with the number of books in it and in the folders below it. In the grid, Up/Down move a row and Left/Right one cover, wrapping round at the ends; hold **Right** for the options menu. A cover not made yet shows a card with the title first; the covers on screen are then made one at a time, and a button press pauses the work. The Books tab starts on Filenames, Recent and New on Covers, and Authors on Details.
- **Covers are shown whole**, scaled to fit, in the cover grids and on the finished-book screen. The Recent Books grid and the finished-book screen used to crop them to fill the tile, which cut off a third of a typical cover.
- **The cover grid fills the T5 S3's taller screen with three rows of three**, instead of two rows of two and a fifth of the screen left blank. The X3 and X4 keep two rows of two.
- **The Books tab lists books and nothing else**: EPUB, XTC, TXT and Markdown. A cover image or `.opf` file saved beside a book is no longer listed as a file of its own, so a book downloaded from an OPDS catalogue shows up once. A folder with no book anywhere in it is left out too, and so are the reader's own `.crosspoint` folder and the card's system folders, even with **Show Hidden Files** on. **Move to folder** and **Remove** take the book's cover and `.opf` file with it, and **New Folder** opens the folder it made. Every file on the card, images included, is in the new **Settings → System → All Files**, which is also where an image's **Set Sleep** now lives.
- **Recent works like the Books tab.** It has the same three views (your old grid or list choice carries over as Covers or Details), the same buttons, and an options menu with **Remove from recents**, which takes a book off the list but not off the card, and **Go to folder**, which opens the Books tab where the book is. The old screen's long presses (Up for the view, Left to remove, Right for Info) are now in that menu.
- **An `.opf` metadata file names XTC, TXT and Markdown books too**, not just EPUBs, and Details and Covers show an XTC book's title and author from the book itself instead of its filename. The metadata editor plugin lists every book format and has a new **Sort author as** field, the name the author is filed under in Authors; it follows the author until you change it yourself.
- **Folder book counts are remembered until the device sleeps**, so going back to a folder no longer shows "..." while it counts again. Moving, removing or uploading a book counts the folders it changes again.
- **Covers draw about three and a half times faster**: a grid cover takes 12 ms instead of 40 ms on the X3, and a page of the Recent Books grid 79 ms instead of 168 ms.
- **Fix: a book could be marked as having no cover for good.** When the Home carousel or the Recent Books grid moved from one book to the next, the next book's cover was read from where the previous book's cover sat in its file, which failed, and the book was recorded as coverless. A cover that fails for want of memory, or because a button was pressed, is also tried again later instead of being given up.
- **Fix: a moved or renamed book started over.** Moving a book with **Move to folder**, or moving or renaming it, or its folder, in the web interface or over WebDAV, lost its reading position, bookmarks and place in Recent, and a rename also lost its reading stats. They now go with the book.

### Fonts

- **An SD-card font offers the sizes it was made in** (#395), such as 6, 7 or 8 pt, not only 10 to 26 pt. Above its largest size it also offers the standard sizes, drawn from its largest file enlarged; it never offers a size made by shrinking a larger file. Bookerly and Noto Sans keep 10 to 26 pt. If you switch to a font that does not offer your size, the nearest size it does offer is shown and used, and your own size comes back when you switch back. The same applies to the font size of a single book and to the TXT and Markdown font.
- **The web interface's settings page can change the font and its size in one save.** A size picked from the list is saved as picked, and the list follows a change of font.
- **The font picker makes its previews without running the X3 short of memory.** It now works in the screen's second frame buffer instead of the shared memory: the lowest free memory while it makes previews went from about 10 KB to 26 KB, and making them no longer stops halfway for lack of memory.
- Fix: the font picker made its previews again on every visit for a font drawn enlarged, such as 22 pt from an 18 pt file.
- **Fix: an SD-card font with 255 kerning classes froze the reader**, and one whose kerning tables name a class the font does not have could crash it. Such entries are now treated as unkerned.
- **The largest sizes of an SD-card font load from the flash font cache too.** Mapping a font size took the cache's whole start up to that size, so on the X3 and X4 the top one or two sizes of most catalog families did not fit and were read from the card instead, with their tables taking memory.

### Reading

- **Background pictures set by a book's stylesheet are shown.** They were never drawn: Gutenberg's illustrated *Alice* draws its rabbit hole as the background of a table, so chapter 2 showed only the text around it. Text cannot be drawn over a picture here, so the picture now follows the text of the box it belongs to. Small ornaments (under 96 pixels a side), repeating textures, list bullets and whole-page backgrounds are still left out.
- **A long paragraph keeps the space the book puts above it.** A paragraph of more than 96 words lost its top margin and padding, and with them the blank line of a scene break before it, or the space of an empty box.
- **A poem's indented lines keep their shape on a narrow screen.** In *Alice*'s "Mouse's Tale", each line of the tail is indented a step further, and on the X3 the deepest lines wrapped back to the left edge and broke the tail apart. The indent now gives way first, so a line whose words fit the column stays on one line.
- **Back after following a link survives sleep and closing the book.** Back still returns to where you followed the link (a footnote, say) after the device has slept or you closed the book there. After more than three links in a row, Back forgets the oldest instead of the newest, so it always returns to the page you just left.
- **Turning onto a page with pictures is quicker.** The reader prepares the next page while you read, but it used to skip every page with a picture. A page whose pictures have already been decoded is now prepared like a text page: on the X3, turning onto one took 677 ms and now takes 499 ms. This does not apply on the T5 S3. Drawing a page whose pictures are already decoded also no longer looks into the book first, which saved about 30 ms on the X4.
- **Fix: the screen flashed every minute on a page with pictures.** While such a page was open, each clock or battery update of the status bar was drawn with the slower full refresh instead of the quick one. The full refresh owed to a picture page now waits for the next page turn.
- Fix: after turning away from a page with a "Large image — press Confirm to load" placeholder, the first Confirm on the next page did nothing instead of opening the reader menu.
- **"Indexing" shows up less often on the X3.** The reader prepares the next chapter in the background, but on the X3 it seldom had the memory to start. It now leaves about 13 KB more free while you read (a median of 47.7 KB instead of 33.9 KB in one book), starts the work with less, and in the last three pages of a chapter carries on through page turns instead of waiting for a pause. Those few pages are drawn without anti-aliasing while it runs.
- **Very large books open on a device that has been in use.** A book of 2,956 chapters took 75 seconds and then failed, or opened without its table of contents, unless the device had just been restarted. It now opens in about 10 seconds. A table of contents lost to a memory shortage is tried again the next time the book is opened, up to three times; it used to stay lost until the book's cache was cleared.
- **Fix: a page after a very tall table row could be unreadable.** When a table cell taller than the screen was laid out as paragraphs instead, the next page could be saved damaged, and showed as an empty chapter on every visit (page 4 of chapter 2 of the illustrated *Alice*).
- **Fix: running short of memory while opening or drawing a page no longer restarts the device.** A page's footnotes, a chapter's page table, its contents entries and printed page numbers, and the font warm-up asked for memory in a way that restarts the device when it is refused. The page now does without them: its footnote links are not tappable, or the printed page number is left out.

### Touch

- **Fix: a swipe on Bookmarks, Starred pages, Wi-Fi or the OPDS catalog no longer acts on the selected row.** A vertical swipe over these lists was passed on as a Left/Right press. Swiping up on Bookmarks or Starred pages deleted the highlighted entry, and on Wi-Fi it started a rescan. On Bookmarks, Starred pages and Wi-Fi a swipe now does nothing, while the OPDS catalog pages (see OPDS below). On other lists it still pages.
- **File Transfer, its hotspot, Calibre Wireless and USB Drive have an Exit button on a touch screen**, below their status. It does what **Back** does. USB Drive shows it only until a computer has the card, as it does Back.
- **Fix: tapping Back at the bottom of File Transfer and the hotspot did nothing.** On a reader without a Back key, such as the T5 S3 or the X4 Pro, a held home key was the only way out.

### OPDS

- **OPDS catalogs can be paged, and their buttons do what the hints say** (#374). Hold **Left** / **Right**, or swipe, to page through a catalog; **Up** / **Down** move one row, and two quick taps jump a page. A short **Left** is **Search** and a short **Right** is **Info** for a book. Where those do not apply, the hint shows only « or », instead of "Up" / "Down" labels on buttons that did nothing. Holding **Back** returns to the Home screen, and holding **Up** / **Down** jumps to the first / last entry. A long catalog in landscape no longer runs off the bottom of the screen. The side Up/Down hints also appear when choosing a download format, so the T5 S3 can move up there.
- **The OPDS Browser moved from Home into File Transfer**, beside Calibre Wireless, since it too downloads books onto the card. It is listed while at least one OPDS server is set up, and **Back** from it returns to File Transfer. A finished book's "Find more by this author" still opens it directly.
- **Fix: downloading a book again no longer deletes the copy you have if the download fails.** A download now goes to a temporary file and replaces the old one only once it is complete, so a cancelled or broken download leaves the book on the card as it was. This applies to font downloads too.
- **Fix: a book with several authors in a catalog shows its first author**, not the translator or illustrator listed after it. The name also goes into the downloaded file's name.

### Buttons

- **Every question is answered the same way.** Check for Updates, Clear Cache, Screen Repair, Wi-Fi's "Save password for next time?" and KOReader sync's "Upload current position?" each drew their question their own way and were answered with **Back** and **Confirm**. Like every other question, they now show two on-screen buttons and are answered with the two front buttons their hints name: Cancel (or No) first, then the answer that goes ahead (**Update**, **Clear**, **Start**, **Yes**, **Upload**). **Back** answers Cancel on every question, including the ones that ignored it, such as removing a book; on the X4 Pro and the T5 S3, so does holding the Home key.
- **Wi-Fi's saved-network options are a question like the others.** The **Cancel / Reset info / Forget** choice, offered from **Options** on a saved network or after one fails to connect, was drawn as text with a bracketed selection, and on a touch screen tapping an answer did nothing. It now shows three on-screen buttons, one above the other, and explains both actions at once. **Back** answers Cancel, and the two front buttons answer **Reset info** and **Forget**, as their hints say; you no longer move a selection and press Confirm.
- **Removing a folder that isn't empty says what it takes with it:** "Delete this folder and everything in it?" instead of "Delete?". **Switch to USB Drive** asks with a **Restart** button, and no longer tells you to press a Confirm key that doesn't answer it. Every question now carries its own question mark in each language, so French and Spanish punctuate it their own way ("Supprimer ?", "¿Borrar?").
- **Lists that wait for a double press no longer lag behind Left and Right.** Outside a book, the file browser, the pickers and the chapter lists waited 0.3 s after every Left/Right press to see whether a double press would follow, because the double press is bound to a reading action by default. Two quick presses then moved nothing at all in the file browser. The wait now happens only in the reader, where the double press means something.
- **Button hints fit their labels.** The hints along the bottom and beside the side keys were fixed-width boxes, so longer labels, in Russian or Ukrainian for example ("Вправо / Вкладка"), were cut off or ran over the next box. Each box now grows as far as its label needs and the screen allows.
- **Fix (X4 Pro): the side Up/Down hints sit on the edges the keys are on**, Up on the left and Down on the right, as on the X3, instead of both on the right.

### Lists

- **Settings, the reader menu, the pickers and the menus move the same way as the OPDS catalog.** Up/Down and Left/Right move one row; hold Left/Right to page a screenful (Left/Right used to page at once under "Up" / "Down" labels in the menus); hold Up/Down to jump to the first / last row, or in Settings and the reader menu to switch tabs; tap Up or Down twice quickly to jump a page. A page jump keeps the selection on the same line of the screen. A swipe now moves the selection with the page. The side Up/Down hints appear on all of these lists, so the T5 S3 can always move up.
- **Holding Up / Down to switch tabs in Settings and the reader menu opens each tab where you left it**, rather than at the top.
- **Holding Back on these lists returns to the Home screen** (it used to act like a short press), without losing changes: Settings saves first, and the reader menu closes the book as its **Go Home** item does. Inside a book, lists opened over the reader menu and quick overrides, and a file's options menu, still treat a held Back as a press.
- **More screens move the same way:** File Transfer's mode choice, the OPDS servers and their settings, Customise Status Bar, the font manager, Reading Stats' book list, the weather city search results and the finished-book screen. They show the side Up/Down hints, page with a hold of Left/Right or a swipe, and keep the selection's line when they do.
- **On/off settings on Customise Status Bar and the finished-book screen are switches** instead of "Show"/"Hide" and "On"/"Off" words.
- **A weather city search with no matches now says so** instead of returning to the settings without a word.

### KOReader sync

- **Send Document Metadata also sends the book's ISBN, Amazon ASIN, series and number in the series**, when the book gives them, beside its file name, title and authors, for self-hosted servers that use them. They go under the same names crosspoint-reader uses (`isbn`, `asin`, `series`, `series_index`). The setting is still off by default, and KOReader's own server ignores the extra details.

### Updates

- **Check for Updates shows what a new release brings.** Before you choose **Update**, the dialog now shows the release's title and the first few lines of its release notes under the version numbers, instead of the version numbers alone.

### Reader menu

- **Sync tab: Compare is a visible entry.** Next to Pull and Push, the Sync tab now offers "Compare progress with other devices", the same compare-then-choose flow a long Confirm press starts in the reader.

### Home and sleep screen

- **Fix: a book's details no longer run out of its card on the Home screen** (#375). On Lyra, a long title with several authors and a series ran over the selection highlight at both ends. When the card is short of room, the parts now give way one at a time: the reading-history line first (to its short form, then entirely), then the series, then the author, then the title, each cut with "…". Classic had the same fault at the Large UI font size and is fixed the same way.
- **Fix: a custom PNG sleep image is shown when the device sleeps straight from a book** (#377). It gave way to the default sleep screen, because memory the book had used was still taken. An image that cannot be shown also no longer sends you to the default screen: the next one is tried, up to three in all.
- **The sleep screen's info overlay counts pages as the status bar does.** In a book that splits a chapter into several files, it started again at page 1 in each file. It now shows the chapter page and total, and the printed page number, that the status bar showed when you closed the book.

### Keyboard

- **The tips under the text field stay still while you type.** The first letter typed added the "Hold DEL to clear all text" line and moved every tip half a line; that line's place is now kept free while the field is empty. "Hold UP to edit entry" is always shown, instead of appearing for a few seconds after two presses of Delete. Where the tips do not fit between the field and the keys, as in landscape, they are left out instead of drawn over both.

### Wi-Fi and the web interface

- **A new look for the web interface.** Every page now shares one design, with the same menu along the top and a button that switches between automatic, light and dark colours. The Settings page has a menu of categories and a search box, and changes are saved together with **Save changes**. Reading Stats, Diagnostics, the Font Manager, Dictionaries and Plugins fit a phone's screen without scrolling sideways. The new [Web Interface Guide](docs/webserver.md) shows every page.
- **Correct a book's details from the File Manager.** The new **Details** button beside every book edits its title, author, how the author is sorted, language, series and description, and sets its cover from a file, a pasted image or a search of Open Library, Goodreads or Google Books. It works for EPUB, XTC, TXT and Markdown books, and writes files beside the book without changing the book itself. It was the Metadata Editor plugin; a copy installed as a plugin keeps working until you remove it.
- **A text book shows the title its details give it.** On Home and in Recent, a TXT or Markdown book with a metadata file beside it is listed under that file's title and author instead of its file name, and edits to an XTC, TXT or Markdown book's details show there too, not only an EPUB's.
- **A new cover shows everywhere at once.** Saving a cover from the web interface makes the reader draw its thumbnails again, which on a reader without a set clock, and in some Home themes, kept the old cover until the book's cache was cleared.
- **A Plugins page in the web interface.** Plugins add tools to the File Manager and Settings pages, such as finding duplicate books or sorting books into a folder per author. The new **Plugins** page lists the installed ones, switches each off or on and removes it, installs new ones from this project's catalog (the browser needs internet for that) or from a `.zip` file, and shows which internet sites each plugin may contact through the reader. Before, a plugin had to be copied onto the card by hand, and nothing in the interface said plugins existed.
- **The web interface's pages are kept on the SD card, which makes the firmware 68 KB smaller.** The first time you open the reader's address, and after an update that changed the pages, a setup page installs them. On your Wi-Fi network it downloads them from the release by itself, in a few seconds. In hotspot mode the reader has no internet connection: choose the `web-….bin` file from the release page, or copy it to the top folder of the card. The setup page can upload books on its own as well, so a missing web interface never stops you adding books. It stays available at `/setup`.
- **Fix: anyone on the network could download your saved Wi-Fi passwords while File Transfer was running.** The web interface checked only the last part of a file's path, so the files in `/.crosspoint` holding the Wi-Fi, OPDS and KOReader passwords could be fetched by name, and the plugins' write requests could overwrite anything in that folder. Every part of a path is now checked. The three password files, and anything in the card's system folders, can never be downloaded or changed. Folders whose names start with a dot, such as `/.crosspoint`, can be opened only when **Show Hidden Files** is on, as the file list already showed them, and a folder or file whose own name starts with a dot can never be downloaded, overwritten, renamed, moved or deleted. Over WebDAV, nothing inside a dot folder can be downloaded or changed, whatever that setting.
- **Back leaves File Transfer during a slow upload.** A font upload, or a book the Files page sent the slower way (its fallback when the quick connection fails), kept the screen from responding to Back until the upload finished, which on a slow connection could take minutes. Back now cancels such an upload and deletes the part that arrived.
- **Fix: a refused font upload deleted the font installed before it.** An upload rejected at the start, for a bad file or family name, removed the file of the previous upload.
- **Install dictionaries from the web interface.** The new **Dictionaries** page takes the StarDict dictionary you downloaded, as a `.zip`, `.tar.gz` or `.tar.bz2` archive or as its loose files, and does what used to need a computer: it unpacks the compressed index the reader cannot use, offers to unpack the definitions too (lookups then need less memory), checks that the dictionary is one the reader supports, and puts it in a folder of its own under `/dictionaries`. An archive with several dictionaries becomes one folder each. The page also lists the installed dictionaries, says what is wrong with any the reader cannot use, and removes them. You still choose the dictionary on the device, under **Settings → Reader → Dictionary**.
- **A Diagnostics page for bug reports.** It shows how the reader last slept and started, the history from **Settings → System → Boot Diagnostics**, in plain words, and **Download report** saves it with the firmware version and device status as one file to attach to an issue, instead of a photo of the screen. The report leaves out the reader's IP and MAC address. Every page links to it, and so does System Info.
- **The File Manager asks before an upload replaces a file of the same name**: **Replace**, **Keep both** (the upload is saved as "name (2)"), or **Skip**, for that file or for every file of the upload. Re-sending a book from Calibre or a script still replaces it, as before.
- **The EPUB optimizer splits long chapters.** **Optimize EPUB** in the upload dialog now cuts a chapter of more than 8,000 words or 32 KB into several files, at a heading or scene break where it can, and points every link and table-of-contents entry at the right part. Long chapters are what make a chapter slow to open and run the reader short of memory while it is laid out. It also removes empty chapter stubs, comments and invisible characters, refuses books with DRM instead of breaking them, can keep the cover in colour, and can remember its options. Ported from CrossInk by Julia Nguyen.
- **Optimize books that are already on the card.** Select them in the File Manager and click **Optimize**: each is downloaded, optimized in the browser and put back, with the original kept beside it as `name.epub.bak`. A book whose chapters did not need splitting keeps its reading position and bookmarks.
- **Convert your own fonts in the Font Manager.** Choose a font family's TrueType or OpenType files, and the browser makes the reader's `.cpfont` files and installs them, without internet. The conversion is the one the catalog's fonts are made with, so a converted font looks the same as one from the catalog; the page used to send you to an outside website for this. It can also take the fonts a book embeds: **Details** in the File Manager has **Convert its fonts** for an EPUB.
- **The optimizer sizes pictures for every reader.** **Auto** used to know only the X3 and X4 and fell back to the X4's screen for the others; it now uses the screen of the reader you are connected to.
- **Fix: one click on Move, Rename or Delete in the File Manager could open its dialog several times**, once for every time the list had been sorted or refreshed.
- **Fixes for web-interface plugins:**
  - A plugin's requests through the reader now follow a redirect only to a site the plugin is allowed to reach.
  - A file a plugin saves is no longer cut short at the first zero byte.
  - A plugin that needs something this firmware lacks is refused with a message instead of failing.
- **A saved Wi-Fi password that stopped working is asked for again.** When the network turns the saved password down (it was changed on the router, say), the reader used to report only a timeout. Now the keyboard opens headed **Saved password may be wrong**, and a password that works can be saved over the old one. On the automatic connect, the reader first tries your other saved networks in range.
- **Fix: after a failed connect, the reader kept trying in the background.** It went on retrying the network with the error already on screen.
- **Saved Wi-Fi passwords work after the card moves to another reader.** Passwords are stored scrambled with the reader's own key, so on another reader, or from a copied `wifi.json`, they came out wrong and the network turned them down. They are now read with the key of the reader that saved them, and stored again under the new reader's key. A card that an older firmware has already opened on the other reader cannot be recovered this way: type those passwords once more.
- **On a mesh network the reader moves to a nearer access point.** When it joins a network with several access points, it sometimes joined a distant one and stayed there, with slow and failing uploads. After a connection with a weak signal it now listens for the network's other access points and moves to one at least 10 dB stronger, and only once it has heard that one twice. If the move fails, it reconnects as before.
- **Fix: a lost Wi-Fi link no longer freezes File Transfer.** The screen stopped responding until the reader was switched off. The link now gets 30 seconds to come back, with **Back** working throughout; if it doesn't, the reader leaves File Transfer. Calibre Wireless shows "WiFi lost, reconnecting..." meanwhile.
- **Calibre Wireless transfers faster.** Redrawing the progress after every change kept the SD card waiting for the screen most of the time; the progress is now redrawn every 4 seconds. **Back** also leaves Calibre Wireless during a slow transfer now.
- **Fix: a failed upload left a book cut short on the card.** When the card filled up partway through an upload, the part that had arrived stayed on the card and showed up in the Library. It is now deleted.

### Languages

- **Every language is complete.** Catalan, Czech, Danish, Finnish, Hungarian, Kazakh, Lithuanian and Romanian each gain about 500 strings that were shown in English, and Turkish and Vietnamese about 150. Where crosspoint-reader's translators had already translated a string, their wording is used, and each language follows their terms (in Catalan, for example, the informal address and "font"). About 740 strings we had translated before take their newer wording too, which also fixes missing spaces before a network name or after a label, typos, and keyboard tips that named the buttons in English. In Catalan, Czech, Finnish, Kazakh and Turkish the EPUB font size setting was labelled as the menu font size; in Swedish "None" read "No open book". The strings only this firmware has (the Library, Diagnostics, plugins and others) were machine-translated and have not been reviewed by native speakers yet: corrections are welcome.
- **The Library is translated.** Its tabs, views, book counts and menu entries, the **Compare progress** entry, the TXT/MD font settings and the slider hint now appear in every language the reader offers, instead of in English. In Belarusian, Dutch, French, German, Italian, Polish, Portuguese, Russian, Slovenian, Spanish, Swedish and Ukrainian the menus are fully translated again.

### Fixes

- **Fix: a chapter number and title that the book sets on separate lines no longer run together** (#388). Some publishers, St. Martin's Press among them, put the chapter number and title in one heading and use the book's style sheet to give each its own line. The reader ignored that and showed "10 The Tempest" on one line. It now shows the number centred above the title, with the spacing the book asks for. Every line of a heading the book splits this way also stays centred and at heading size, not just the first.
- **Fix: a KOReader sync from the start of a chapter now opens at the start of that chapter** (#268). It sometimes opened a dozen or so pages in. The reader replaced the exact position KOReader sent with an estimate from KOReader's percentage whenever the two disagreed by more than 1% of the book, and they often do, because KOReader counts rendered pages and the reader counts text. An exact position is now always used. The log also shows how each synced position was placed, so a wrong landing can be diagnosed from a user's log.
- **Fix: KOReader sync now decides which side is further by chapter and paragraph, not by percentage.** Smart sync, the sync on closing a book, the sync on waking, and the choice between the two ways of identifying a book all compared KOReader's percentage with the reader's. The two count differently (KOReader counts pages, the reader counts text) and often disagree by a chapter's worth, so a position at the start of a chapter could count as behind the end of the previous one: the reader then uploaded over a further position, or skipped the upload after reading on. The chapter now decides first, then the paragraph on the page, and the percentage only when neither can. The sync on waking also no longer scans the chapter just to compare; it does so only if it then uploads.
- **KOReader sync now lands on the exact page, in both directions, for every page that starts in text**, for every book, including those converted by Calibre. The reader records where each page starts in the chapter's text and syncs that: a position pushed from the reader names the text at the top of the page to the character, and a position pulled from KOReader opens on the page that text is on. Before, both directions estimated the page from how far into the chapter's text the position was, which on chapters with headings could land a page ahead (skipping text) and on dense ones a page or two behind, and books converted by Calibre could not be pinned to a page at all. A page that starts with an image lands on the text after the image. Chapters are laid out again once after the update. Pushing is also quicker: the reader no longer writes the chapter to the card and reads it back twice.
- **Fix: no more empty "( )" after a link with inline footnotes on.** When a link's target held nothing but spacing, the reader showed that spacing as the footnote, in brackets. In *The Sea Captain's Wife* it followed the number and title of chapters 1–9, whose contents entries pad the number with typographic spaces.
- **Fix: the Font Manager no longer runs out of memory reading the font list**, and neither does the fonts page of the web interface (where running out of memory restarted the device). The list is now read a piece at a time instead of all at once.
- **The font list now takes about half the memory it did**, and it is given back in one piece before a download starts. This makes room for downloads; it does not change the download itself.
- **Fix: GitHub downloads pass the certificate check again.** GitHub's download servers moved to a new Let's Encrypt certificate chain whose root key is 4096-bit RSA, which the reader's TLS library could not verify. The font list, font files and firmware updates (which never skip the check) failed with a certificate error; the font manager only worked with **Skip HTTPS validation** switched on.
- **Font downloads fetch each file in small pieces when memory is tight**, so the X3 no longer runs out of memory on GitHub's large secure-connection records partway through a font file (the X4 uses the same method). On those readers a file is now requested in pieces of 1 to 6 KB, sized to the memory that is free, over the same connection; a dropped connection picks up where it stopped. Book downloads from OPDS catalogs use the same method; a server that does not support it sends the whole file as before. The T5 S3 and X4 Pro, with more memory, download as before.
- **Firmware updates download in small pieces too, and are checked before they install.** On the X3 and X4 the update now fetches the firmware the same way as font files. Before the reader switches to the new firmware, it compares the download with the SHA-256 checksum GitHub lists for the release, and refuses an incomplete or corrupted download ("Download corrupted (checksum mismatch)") instead of installing it.
- **The font manager and the firmware update free more memory before they download**: the settings lists behind them, a loaded SD-card font, the bookmark list and cached scaled glyphs. Both restart the reader when you leave, as before, which loads everything again.
- **Fix: opening Settings could restart the device** when memory was fragmented, as seen on an X3. Every settings row was built into one 11.5 KB block at once, by the settings screen, every settings save and load, and the web interface's settings page; the rows are now built one at a time. A save made when memory was short could also write a cut-off settings file, which brought back every default on the next start. Such a save now keeps the old file.
- **Fix: a screen could take several seconds to draw.** When the processor slowed down to save power at the moment a screen began to draw, the whole screen was drawn at the slow speed: a frame of 0.2 s took over 3 s.
- **Fix: custom sleep images saved by GIMP or ImageMagick show in black and white.** These programs write a longer BMP header, and its extra fields were read as the image's colours, so black and white came out as two greys and grey images lost their darkest shades.
- **Fix: a wrong KOReader sync address could restart the reader.** A server address that answers with a large web page instead of the sync service filled the memory with it. Only the start of a reply is kept now, enough to tell that it is not a sync server.
- **Fix: Boot Diagnostics no longer shows crashes that never happened.** A wake that was refused (a power button released too early, say) was drawn in the history as a boot, with its reason read as "panic" or "int-wdt".
- **Fix (X3): the battery gauge is given the battery's real capacity.** A fuel gauge that lost power came back assuming a 3,000 mAh battery, four and a half times the X3's 650 mAh, and learned its readings against that, so the battery percentage could be off. When the reader finds the gauge in that state, it now loads 650 mAh into it, in the first seconds after start-up.

### More memory to work with

- **Leaving a book gives back the memory its glyph caches used**, 7 to 12 KB that every screen after a book used to run without, until the device slept or used Wi-Fi.
- **The list of recent books is loaded only while it is used**, on Home and in the Library, instead of from start-up on. That alone kept 4.5 KB and split the largest free block before a book was even opened.

### With thanks to

Where the code here is someone else's, it is credited in the source file it lives in. Where the idea is theirs and the code is ours, the source says that too.

- **Sung-jin Brian Hong** (@serialx): the SD-card font kerning fixes (crosspoint-reader #3838); a separate cache for the card's allocation table, and the cache fix after a failed read (#3685); log lines no longer lost at the low-power clock (#3737); and finding the memory churn in list navigation (#3698, #3848) and the reader's unlocked chapter reads (#3652).
- **Julia Nguyen** (@uxjulia, CrossInk): the EPUB optimizer's chapter splitting and clean-up, and the fixes behind the BMP palettes, failed uploads, OPDS downloads and authors, and the KOReader reply limit (CrossInk e092f81da, 7d49b69fa, 99712ef66, 1d954ae34, 234675e5c, 56a29f618).
- **Tuan Q. Nguyen** (@martinqnguyen): loading the X3's battery capacity into its fuel gauge (crosspoint-reader #3730, Free-Ink/freeink-sdk #132), and leaving File Transfer with Back during a slow upload (#3732, with **Uri Tauber**).
- **Uri Tauber** (@Uri-Tauber): the keyboard tips that stay still (crosspoint-reader #3863), the idea of storing font sizes in points (#2720), and giving the build's version only to the files that use it (#3860).
- **Justin Mitchell** (@itsthisjustin): closing the password files to the web interface (crosspoint-reader #3824), and the smaller secure-connection records and resumable downloads in the `freeink-sdk` that the chunked downloads build on.
- **suhsoohong** (@suhsoohong): keeping Back after a link across a reopen (crosspoint-reader #3764).
- **Phạm Bình An** (@brianhuster): finding why a long paragraph lost its top spacing (crosspoint-reader #3875).
- **The crosspoint-reader translators whose wording this release uses**, collected there by **Uri Tauber** (@Uri-Tauber, crosspoint-reader #2740, #2946, #3396):
  - Belarusian: **Dexif** (@dexif)
  - Catalan and Spanish: **Leopoldo Pla** (@lpla); Spanish also **mvidelatraduc**
  - Czech: **Jan Kaláb** (@Pitel) and **Bastian** (@dasrecht)
  - French: **Spigaw**
  - German: **BlueDragon** (@BlueDragon333), **Bastian** (@dasrecht) and **Wilhelm Schuster** (@wlhlm)
  - Hungarian: **Poc031205**
  - Italian: **Matteo Scopel** (@matteoscopel) and **luca** (@alan0ford)
  - Kazakh: **fsocietyipa**
  - Lithuanian: **nieko-nera**
  - Polish: **th0m4sek**
  - Portuguese (Brazil): **Rodrigo Matsuura** (@Rodrigo-Matsuura) and **Rodrigo Lanes** (@rodrigolanes)
  - Portuguese (Portugal): **CookieCaptainD** and **Tiago** (@tiagofilipenunes)
  - Russian: **winst0niuss** and **muhas**
  - Slovenian: **Andrej Kralj** (@thehijacker)
  - Swedish: **Stefan Blixten Karlsson** (@steka)
  - Turkish: **metoli86** and **Barış Albayrak** (@barbarhan)
  - Ukrainian: **KymAndriy**, **Mirus** (@mirus-ua) and **winst0niuss**
  - Vietnamese: **Hoang Manh Linh** (@jetaudio) and **Phạm Bình An** (@brianhuster)
  - A few strings come from crosspoint-reader feature PRs, translated by their authors (Nick Perez, Justinian, Oscar Nogueira Neto, Arthur Tazhitdinov, Julia Nguyen, WuTofu, HgGamer).

  All of them are listed in [docs/translators.md](docs/translators.md).
- The crosspoint-reader developers, whose list screens File Transfer's mode choice, the OPDS server list and editor, Customise Status Bar and the font manager's list are adapted from.
- The reports behind the fixes and features above: **PiperKev** for the KOReader sync landing (#268) and the chapter headings (#388); **syfq91** for the OPDS buttons (#374) and the Home card overflow (#375); **trungtypo-png** for the custom sleep image, with the fix they proposed (#377); and **WaRoarr** for the request to offer an SD-card font's own sizes (#395).

### Upgrade notes

- **The web interface installs its pages on your first visit after updating.** On your Wi-Fi network this happens by itself. For hotspot mode, have the `web-….bin` file from the release page ready (see Wi-Fi and the web interface).
- **KOReader sync and optimized books.** Optimizing a book in the web interface splits its long chapters, so its chapters are numbered differently from the original file. If you sync with KOReader, read the same optimized file on every device, or turn off **Split Long Chapters** in the upload dialog's options. See the [Web Interface Guide](docs/webserver.md#optimizing-epubs).
- **Every chapter is laid out once more the first time you open it**, because headings, long paragraphs, poems and pictures are laid out differently and each page now records where its text starts for KOReader sync. Each book's stylesheet is also compiled again once. Your place in every book is kept.
- **Each book is read once more for its details** the first time Details, Covers or Authors shows it, because the details now include the author's sort name. A book shows its filename for a moment while that happens.
- **The cover grid's thumbnails are made once more**, now whole instead of cropped, the first time a cover grid or the finished-book screen shows them. On the T5 S3 they are made at the new three-by-three size, and again whenever you change the UI font size.
- **The first visit to New or Authors builds the library index.** A book that has never been opened takes about a third of a second to read, so on a large card of unopened books this takes a while. It is kept from then on.
- **Home's Browse files and Recent books switches become one Library switch**, on if either of them was on, and Home's OPDS Browser entry moves into File Transfer.
- **Font sizes are now stored in points.** Your sizes are converted on the first start and kept. If you go back to an older firmware, it resets a size of 9 pt or more to the default, and reads a smaller one as a different size.
- **Catalan, Spanish and Vietnamese gained a few labels** from crosspoint-reader before the full translation, and German's message for a chapter with no content now reads "Leeres Kapitel" instead of "Kapitelende" ("end of chapter").

## 2.37 — 2026-09-29

Everything since 2.35, including the 2.36 pre-release. The on-screen keyboard now types Cyrillic, French, German and Spanish, and reading statistics no longer slow down leaving a book. The page counter counts the whole chapter, and a book whose layout changed reopens at the paragraph you were reading.

### Reading

- **The page counter counts the whole chapter** (#325). Some books split a chapter into several files. J-Novel Club light novels, for example, start a new file at every illustration. The counter used to start again at 1 in each file while the title still named the same chapter, so every picture showed as "1/1". The counter and the Chapter progress bar now run across all of the chapter's files. A file that has not been laid out yet is estimated from its size, and the total shows a `~` until the rest of the chapter has been prepared in the background. The status bar then updates without waiting for a page turn.
- **A book whose layout changed reopens at the paragraph you were reading.** Your place used to be kept as a page number and scaled by the chapter's new page count, which could land several pages away in a chapter with pictures, tables or headings. This happened after changing a setting outside the book, and after every update that re-indexes books. The reader now also saves the paragraph when you leave a book, and uses it whenever the chapter's page count has changed. If nothing changed, you return to exactly the same page, even one that starts mid-paragraph.
- **Chapters open faster in books with a great many files.** Every chapter's caches used to sit in one folder, and the card searches a folder from the start every time it opens a file in it. For a book with 1,732 files, that meant reading about 540 blocks of the card to open one chapter. The caches are now split into folders of 32 chapters, and the same open reads about 14. The sleep screen also finds the printed page number for late chapters of such books, which it used to miss.
- **The reader menu's tabs are plain text**, like the tabs in Settings, and while the tab bar is selected, the Confirm hint names the tab it switches to.
- **Fix: a double press or long press to jump pages left the old page on screen** (#351). The position moved, but the screen did not, and the next press then jumped one page past where it should have. This happened within a chapter, on the X3 and X4.
- **Fix (X4): Left and Right in the reader menu worked only every second or third press.** Screens opened from the reader (the menu, the contents, the printed-page dialog) were treated as the reader itself when a press was released. A press was held back to see whether it would become a double press, and was then lost. The same mistake swallowed reader shortcuts on those screens, such as the double press (±10) in the printed-page dialog in landscape, and touch gestures bound to reader actions.
- Fix: **Refresh Screen** now refreshes the screen you are looking at. Over the reader menu and the other screens opened from a book, it did nothing. The TXT, Markdown and XTC readers ignored it. On other screens it briefly showed the previous screen.

### Reading statistics

- **Remove a single book from your reading statistics**, without wiping the rest. The book's screen in Reading Stats has **Remove**, behind a confirmation, and each book on the web dashboard's statistics page has a remove button. The book's time, sessions and days come back out of the totals, as if it had never been read. Your longest streak is kept. Deleting a book from the card still leaves its history alone.
- **Leaving a book is instant again.** The statistics were kept in a single file that was rewritten in full at the end of every reading session. With a hundred books in it, that took 2.7 seconds on the X3 every time you left a book or the device went to sleep from one. They now live in a file with a fixed slot per book, and only the book you read and a small index are written: about 30 ms. A power cut during a save loses at most that one update, never the history.
- **Fix: a reading session could be lost** once about 25–30 books had statistics. The end of a session loaded the whole history into memory, and past that size the load failed and the session was not recorded.
- Fix: the web dashboard's statistics page and the statistics export could fail for a long history, because they also loaded all of it at once. Both now read it from the card as they go.

### Keyboard

- **Keyboard layouts for your language**: ЙЦУКЕН for Russian, Ukrainian, Belarusian and Kazakh, AZERTY for French, QWERTZ with ä, ö, ü and ß for German, and Spanish with ñ. Ukrainian ґ and the extra Kazakh letters are on a long press, since there is no room for more keys. Choose which layouts you use in **Settings → System → Keyboard Layouts**. Once two or more are on, a globe key switches between them. One Latin layout always stays on, because web addresses and passwords need one.
- The cursor and Delete now move by whole characters. Before, editing a title with accented letters could cut a letter in half.
- The keyboard comes from the `freeink-sdk` this firmware is built on, and works a little differently: Shift applies to one letter only, `-`, `=`, `.` and `,` moved to the symbols page, the keys look different, and on the T5 S3 tapping the text field places the cursor there.

### Home, settings and navigation

- **The home screen picks up changed book details.** A metadata file next to a book (`Some Book.opf`, as written by the metadata editor plugin) sets its title and author. The home screen and Recent Books only read it when the book was opened, so a change made later, over USB or from the plugin, did not show until then. They now notice the change and pick it up. Removing the file brings back the book's own details.
- **System Information is split into pages** now that it no longer fits one screen. The page buttons move between pages and the header shows "1 / 2". Pages follow the orientation.
- Fix: in **SD Firmware Update**, the button that opens the Options menu had no label (#329). The menu also offered things that do not belong there: Flash firmware (which Confirm already does), Move to folder, New folder and deleting folders. It now offers sorting, search and Remove on a firmware file, so an old firmware file can still be deleted on the device.
- Fix: in **System Update**, the front Up button did not wrap from the first item to the last (#333).
- Fix: in landscape counter-clockwise, the side button labels ("« Page", "Page »") were upside down (#336).
- **Fix: a city found by the weather location search could not be selected** (#342). The result list moved the cursor through invisible rows. The cause also made every list move one row by itself when you came back from a screen opened from it, for example after cancelling an entry in Weather Settings.

### The screen and fonts

- **Fix: a gap before the letter "i" in the menus.** In the 12 pt menu font, every "i" had a gap before it and none after it. When the fonts were made, the hinting that sharpens letter stems also nudged about one letter in ten sideways, by up to a pixel. The built-in UI fonts, Bookerly and Noto Sans have been regenerated, so letters sit evenly between their neighbours. The width of each letter is unchanged, so books do not re-paginate.
- **Fix (X4): entering Settings from Home could leave parts of the Home screen showing through.** The fast refresh compared the new screen with an older screen instead of Home, and skipped the pixels the two had in common. The same fix went into two other places with the same gap: the first chapter indexing of a newly opened book, and serial file transfer when memory runs low.

### With thanks to

Where the code here is someone else's, it is credited in the source file it lives in. Where the idea is theirs and the code is ours, the source says that too.

- **Justin Mitchell** (@itsthisjustin): the keyboard built on the SDK (crosspoint-reader #2481, with **Julia Nguyen**).
- **winst0niuss**: the set of language layouts and the key that switches them (#2858, with **Uri Tauber**), and moving the cursor by whole characters (#3094, #3095).
- **Julia Nguyen** (@uxjulia): the look of the keys (#3755).
- **Ankit**: Shift in web-address fields (#2357).
- **@thiagokokada**: sending Refresh Screen to the screen on top (#2683).
- The bug reports and requests behind the fixes above: **syfq91** for the chapter page counter (#325), the firmware picker (#329), System Update (#333) and the upside-down side labels (#336); **a1exb0nd** for the weather city search (#342); and **biggy-spoon** for the page jump (#351).
- The German and French letters and the smaller keyboard tables have been offered back to the `freeink-sdk` (Free-Ink/freeink-sdk #127, #128).

### Upgrade notes

- **Every book re-indexes each chapter once, the first time you open it**, because the chapter caches have moved to new folders. Your place in every book is kept. The old caches stay on the card and take up space until the book's cache is cleared. **Settings → System → Clear Reading Cache** removes them all at once, and also re-indexes every book.
- **Your reading statistics are converted once**, the first time they are used. That takes under a second, even for a hundred books. The old file is kept as `reading-stats.json.imported`. If you go back to an older firmware, it starts with empty statistics. Renaming that file back to `reading-stats.json`, or importing the statistics export from the web dashboard, restores them.
- Reopening at the paragraph works for books you leave after updating. A place saved by an older version still uses the scaled page number once.
- **Keyboard layouts start as your interface language's layout plus English.** In English and the languages without their own layout, the keyboard is English only, with no globe key, until you turn on more in **Settings → System → Keyboard Layouts**.
- The new labels are translated in German, French, Spanish, Italian, Dutch, Portuguese (PT and BR), Polish, Russian, Ukrainian, Belarusian, Slovenian and Swedish. "Keyboard Layouts" is translated in every language. Otherwise Turkish, Vietnamese and the eight partly-translated languages show the new labels in English until a native speaker fills them in.

## 2.35 — 2026-09-27

Everything since 2.31. You can organise and search the library on the device itself, pictures are decoded at their full resolution, and lists and headings are laid out the way the book's stylesheet asks. Underneath all of it, building a chapter takes far less memory than it did.

### Library and home screen

- **New Folder, Move to folder, and deleting a folder**, all from the file browser's options menu. Until now, a card with a few hundred books could only be tidied on a computer. Move opens a folder picker. It moves the file into the folder you are *browsing*, which the header names in full (`Move to folder: /Books/Tolkien`), and you can make a new folder from inside the picker, so a book can go somewhere that does not exist yet. A move is instant whatever the size of the book, since nothing is copied. It never overwrites anything: if a file with that name is already there, the move is refused and the reason shown on screen.
- **Search**, also in the options menu. **Search** narrows the current folder to names containing what you type. **Search all folders** looks in every folder below this one and lists the matches with their paths, and **Go to folder** opens the folder a result lives in, with that file selected. Back ends a search. The card is searched when you ask rather than indexed in advance: the card cannot report when its contents changed, so an index would go out of date after every USB copy.
- **Choose what sits on the home screen** (Settings → Display → Home screen). There is one switch each for Browse files, Recent books, Reading stats, Bookmarks, OPDS browser, File transfer and Weather. Anything you switch off moves behind a **More** row above Settings, so nothing becomes unreachable. Everything is on by default. Settings itself has no switch, because it is where you undo the choice.
- **Reading Stats is on the home menu.** Time per book, streaks and the day-by-day record used to sit three levels down in Settings, where the people they were built for never found them.
- **Each book's reading history is shown under its cover**, for example "Read 3h 18m over 5 days · last 6m ago". It counts the days a book was opened on rather than the number of times it was opened, since a ten-second glance is not a reading session. Each theme shows as much as it has room for. On the carousel, the line would run into the icon row on the X3's shorter panel or at the Large UI font size, so there a short form goes into the cover's badge instead. If the device's clock has never been set, the day count is left out rather than shown as zero.
- The History card in Reading Stats now says **Last finished** rather than "Finished". A book you finished and then started again no longer shows "Finished 3d ago" next to "52%".
- **Loading covers no longer gets in the way** (Lyra Carousel). If you press a button while a cover is being decoded, the decode pauses and later resumes where it stopped, instead of starting again from the beginning. Moving the selection while covers load now redraws in a few milliseconds instead of about a third of a second. Each cover is decoded once for both carousel sizes rather than twice; a 1.3 MB cover used to take two decodes of four and a half seconds each.
- Fix: on the Classic theme, with all seven home entries showing, the cover showed "Loading..." forever. The layout shrinks the cover tile to make room for the menu, but the tile still asked for a thumbnail at full height, a file that was never written.
- Fix (X4 Pro): the file browser's menu (Delete, Info, Mark as read, Set as sleep cover and the sort options) could not be opened at all, because it needed a long press of a key the X4 Pro does not have. On devices without a Confirm key, Confirm now opens the menu, and folders get an **Open** row.
- Fix: the first time you opened a book, the "Indexing" notice could appear over an older screen, such as the boot screen or Settings, instead of over Home.

### Pictures

- **Progressive JPEGs are decoded in full.** Until now they were shown from their first pass only, at an eighth of the resolution enlarged back to size, which is why they looked soft. In one illustrated novel, 77 of the 78 pictures are progressive JPEGs, and the text inside its diagrams could not be read. They are now decoded completely, one band at a time, so a large picture never has to fit in memory at once. The same applies to home-screen thumbnails and sleep covers made from a progressive cover: a 221×324 cover used to become a 27×40 smear stretched to fill the tile.
- **Percentage widths no longer shrink pictures below their real size.** Publishers wrap figures in boxes such as `width: 60%`, sized for a tablet screen, where 60% still leaves a picture close to its native size. On an e-reader's narrower page the same rule turned diagrams into thumbnails. A percentage box can still enlarge a picture, but it no longer shrinks it below its native width. Fixed-width boxes, pictures the publisher sized directly, and pictures with text flowing around them are unchanged.
- **Thin lines survive being scaled down.** Shrinking a picture used to keep one pixel from each block and drop the rest, so a one-pixel line disappeared whenever it fell between the kept pixels (35 of the 86 lines in one test drawing). The pixels are now averaged instead.
- **Pictures on the next few pages are prepared while you read.** Between page turns, the reader decodes the pictures on the next few pages, and on the first pages of the next chapter, and stores them for later, without changing what is on screen. On the X3, turning onto an illustration used to mean waiting 2–6 seconds for it to decode; a picture prepared in advance now appears in well under a second. If you turn the page while a picture is still being prepared, the work is saved to the card and picks up where it stopped next time, instead of starting over. Before, the X3 threw away more of this work than it finished. A "Large image — press Confirm to load" placeholder on the page you are reading now loads by itself after a short pause.
- **Fix: pictures showed only their alt text, and stayed that way** (#249). Photos exported from Photoshop or Lightroom carry up to 30 KB of camera and colour metadata before the part that gives the picture's size. Reading that far needs 32 KB of memory in one piece, which the reader almost never has while it builds a chapter, and when the memory was refused, the chapter's cache recorded the picture as broken. These headers are now read in stages from a smaller buffer, or later, when the screen's second frame buffer can be borrowed for the job. A chapter laid out without them is rebuilt once their sizes are known.
- Fix: a large image loaded with Confirm went back to its placeholder every time you returned to the page, because its cache was never saved. The check that decides whether there is enough memory to save it was still asking for far more than saving now needs.
- Fix: if a reset interrupted a picture while it was being unpacked from the book, that picture stayed blank on every later visit, because the half-written file was treated as complete. A picture is now saved under its real name only once it is complete, and a file of the wrong size is unpacked again.

### Layout

- **Lists are indented the way their stylesheet says.** A list's own margin and padding used to be ignored, and each item got a made-up indent instead. An item with `margin-left: 0` switched that indent off entirely, leaving bullet lists flush with the text, while a list the book had deliberately set to no indent was indented anyway. A list with no padding of its own still gets the usual default indent, as it would in a web browser. Lists also get their spacing above and below now.
- **A bullet no longer sits alone on its own line** when the item's text is inside a paragraph (`<li><p>…`). This is common: it is what Pandoc produces.
- **Spacing below an element now comes after the whole element.** When a chapter heading was split across two lines with a line break, the space it asked for below itself landed between its two lines. A box around two paragraphs put its space between them, and a figure put it between the picture and its caption. The space now goes after the element's last line.
- **The second line of a split heading is at heading size.** In `Chapter 1<br/>Setting Sail`, a very common way to write a chapter heading, the second line came out at body-text size. An empty heading also no longer enlarges the paragraph after it.
- `<section>`, `<article>`, `<aside>` and `<main>` now get their margins, and text inside an `<aside>` no longer runs on from the end of the paragraph before it. The paragraph before a list or section also keeps its own first-line indent instead of picking up the container's margin.
- **Books converted from PDF now show their pages properly.** A scanned book converted to EPUB carries its recognised text as an invisible layer over each page image, and that layer was being drawn: one such book came out as 1,206 pages, mostly one word per line, instead of its 154 scanned pages. Text made invisible with a transparent colour, `opacity: 0` or `visibility: hidden` is no longer drawn. Building those chapters also needed 180 KB of memory at its peak, more than an X3 has, because every word carried its own style. It now needs 74 KB.
- **Portuguese hyphenation.**
- Fix: a page with more than 16 footnotes left the extra ones out of its footnote list; the limit is now 64. Fix: a book with more than 1,500 stylesheet rules failed to process its styles and reread them all every time it was opened. Fix: in a document nested more than 64 elements deep, formatting could end on the wrong element.

### Reading

- **A chapter chosen from the contents appears as soon as the page you asked for is built**, instead of after the whole chapter is built. The page you asked for is usually ready a fraction of a second into the build: on an illustrated chapter on the X3, the wait behind the "Indexing" notice went from 7.6 seconds to 0.65. Following a link works the same way.
- **Fix: with auto page turn on, the device could fall asleep in the middle of a book** (#293). Auto page turn now holds off the sleep timeout while it is turning pages, and does nothing else: the processor still slows down and rests between turns, which is where most of an idle device's power saving comes from.
- **A small hourglass in the middle of the screen now confirms that a press was received** when it starts a slow screen change. Leaving a book, opening one, or moving in and out of settings can take a second or more, and with nothing on screen in the meantime, a press looked ignored and people pressed again. The hourglass is shown only on devices whose screen can draw it quickly. On the T5 S3, where even a quick refresh takes over a second, it did more harm than good, so it stays off there. You can turn it off anywhere with **Settings → Display → Show Busy Indicator**.
- Fix: jumping ten pages with a double-click during a slow page could save the new page as your place while the old page stayed on screen for several seconds. Jumping to a contents entry inside the current chapter could do the same.
- Fix: closing the reader menu could leave the menu on screen until the next page turn. The first redraw after the menu closed was treated as preparing the next page in the background, so it drew nothing on screen.
- Fix: the reader prepares the next chapter in the background while you read, but the once-a-minute clock update threw that work away, so a chapter that took longer than a minute to prepare rarely finished. The clock now waits for it.
- **Fix (X3): opening a heavily illustrated chapter could restart the device.** Even when it did not restart, every page for the rest of the session could be drawn with the slower refresh and with anti-aliasing off. Building such a chapter temporarily frees the screen's second frame buffer and works in that space, but a few things the build kept afterwards stayed in that space, so the buffer could not be taken back. On top of that, the diagnostic meant to report this kept the processor busy long enough to trip the watchdog and restart the device.
- **Fix: reading statistics could be wiped.** If the statistics file could not be read because memory was short, it was treated as an empty history, and the end of the next reading session saved that empty history over the real one. Now the file is left alone and read again later. A damaged file is set aside rather than overwritten, and the file is only replaced once a new copy has been written in full, so a power cut during a save keeps the old one. The statistics also have a size limit now; before, they grew with every book ever opened.

### The screen

- **Fix (X3): the sleep cover showed the outline of the last page read.** After a page drawn with anti-aliasing, the grey edges of the letters stay on the screen even after the display controller's memory has been reset to black and white. The cover was drawn only where it differed from that memory, so those grey pixels were never refreshed. After an anti-aliased page, the sleep cover now does one short clearing refresh first. Reading is unaffected.
- **Fix (T5 S3): ghosting built up over a long reading session.** The clean-up that runs after a grey page reset the panel's reference image from a buffer that had been lent to background work, which held an image that was never on screen. Each such clean-up made the next refresh update the wrong pixels.
- On the T5 S3, background work can now run while a page turn waits for the panel, so the next chapter is built while you read.
- Fix: on the T5 S3, and with 2-bit XTC books, leaving a TXT, Markdown or XTC book left its last page showing on top of the home screen until the next refresh.
- Fix: in lists whose rows wrap onto two lines (settings submenus, the language and option pickers, the reader menu), the list jumped by a row on every press near the bottom.
- **At the Large UI font size, text now stays inside its boxes.** Button hint labels ran out of both ends of their boxes into the neighbouring ones. They now switch to a smaller size before anything is cut off, because a whole word in a smaller size is still readable. The weather screen's text no longer piles up on top of itself.
- The clock and battery now sit in the same place on every screen. Recent Books, the file browser and its menu, Bookmarks and Starred Pages used to draw them further in from the edge.

### Clock

- **The timezone is now picked from a list of 86** (Settings → System → Clock Settings → Timezone). There are 49 named places with their own daylight-saving rules (among them Cairo, Tehran, Karachi, Dhaka, Kathmandu, Johannesburg, Nairobi, Perth, Brisbane, Phoenix, Mexico City, Bogotá, Santiago and St. John's, none of which could be chosen before), 37 fixed offsets for anywhere the list misses, and a plain UTC, which did not exist before.
- **Fix: Atlantic Canada, Australia Central and Alaska were reset to UTC on every restart**, even after Detect Timezone had set them. The screen that offered these zones and the check that validates a saved setting disagreed about how many zones there were.
- **Fix: "UTC" was actually UK time.** It followed British Summer Time, so a device that detected UTC ran an hour fast every summer. Lisbon and Dublin were detected as Central European time and were an hour out all year.

### Wi-Fi and sync

- **KOReader Automatic Sync** (X4 Pro and T5 S3). The device can fetch your reading position when it wakes, and send it every so many pages, when it sleeps, or when you close the book. This is for people who read on more than one device and rarely close a book. The options have their own **Automatic Sync** submenu in the KOReader settings, along with an optional sync indicator in the status bar, and everything is off by default. A background sync leaves Wi-Fi on if the screen you are using needs it. The X3 and X4 do not have enough memory for background sync, so they keep syncing only when you close a book.
- **Joining a hidden network.** The network list now ends with **Add hidden network...**. It asks for the network's name, then uses a saved password for that name if there is one, or asks for a password (leave it empty for an open network).
- **You can interrupt the automatic connection to a saved network.** Back cancels it and Confirm shows the network list, so you no longer have to wait for it to time out. Back during a manual connection also returns to the list; before, a mistyped hidden network name left "Connecting..." on screen for fifteen seconds.
- Leaving **Settings → Network → WiFi Networks**, a city search in the weather settings, or **Sync Time** now ends in a quick restart back to the same screen, as leaving every other Wi-Fi screen already did. Before, Wi-Fi stayed on until the device next went to sleep. That meant no idle power saving in the meantime, and the memory Wi-Fi uses was still taken when you opened the next book.

### More memory to work with

Most of this is invisible, but it is why much of the above works on an X3 at all. Building a chapter used to take its working memory piece by piece from the same pool everything else uses, while the screen's second frame buffer, 48–52 KB set aside for it, sat mostly unused. Building a chapter now works inside that buffer wherever there is room at the time, and hands it back afterwards instead of freeing it and hoping to get it back later.

- Building a chapter makes about a third as many memory allocations as before. The last round of this work alone cut the memory needed to build one illustrated chapter on the X3 from 32 KB to 21 KB.
- An illustrated chapter is built in one pass instead of two.
- On the X3, the home screen now keeps about 50 KB of memory free once the covers have loaded, up from 28 KB.
- Fonts on the SD card with wide character coverage, such as CJK fonts, no longer keep a separate identical copy of their character table for every style. That saves up to 48 KB per extra style, which was reloaded at every chapter change.

### With thanks to

Where the code here is someone else's, it is credited in the source file it lives in. Where the idea is theirs and the code is ours, the source says that too.

- **feyded1020**: organising the library on the device, with New Folder, Move to folder and deleting folders (#288), and search in a folder or across the card (#302); the reading-history line under each cover (#296) and Reading Stats on the home menu (#298); opening the file menu on the X4 Pro (#286); keeping text inside its boxes at the Large UI font size (#285, from their own report #281); putting the status bar in the same place on every screen (#287, #301); the Classic theme's cover stuck on "Loading..." (#295); "Last finished" (#299); catching a timezone mix-up before it reached a release (#289); and the diagnosis and design behind the busy indicator (#282).
- **Eric Kuck** (@EricKuck): KOReader automatic sync on wake, while reading and on sleep, with its status-bar indicator (#269).
- **Justin Mitchell** (@itsthisjustin): the timezone table and picker (crosspoint-reader #3562), and the follow-up that kept list scrolling working with touch (#3693).
- **Mr.Catfood** (@HgGamer): joining hidden networks (crosspoint-reader #2360).
- **Alexander Hoffer** (@axhoff): interrupting the saved-network auto-connect (#2189).
- **Zach Nelson** (@znelson): removing duplicate networks from the scan list without extra memory (#2262).
- **Phạm Bình An** (@brianhuster): lists with wrapped rows jumping near the bottom (#3668).
- **Julia Nguyen** (@uxjulia): pointing out that Wi-Fi stayed on after leaving the network settings (#3613).
- **Mauricio Juba** (@type0labs-dev): Portuguese hyphenation (#3643).
- **Eszter Schuffert** (@eszter007): sharing identical font tables across the styles of an SD-card font (#3616).
- **Sung-jin Brian Hong** (@serialx) and **Uri Tauber**: pinning the build toolchain so release builds stay reproducible (#3594).
- The bug reports behind two of the fixes above: **Kevin Palm** (@PiperKev) for #249, together with the book that showed it, which is how the cause was found, and **vntraam** for #293. Thanks also to the Discord report comparing one illustrated novel's pictures with another reader's, which led to the full progressive-JPEG decoder.
- The X3 sleep-cover fix and two display-driver fixes found along the way have been offered back to the `freeink-sdk` this firmware is built on (Free-Ink/freeink-sdk #114, #117, #118).

### Upgrade notes

- **Every book re-indexes its chapters once, the first time you open them**, because lists, spacing, split headings and picture sizes are all laid out differently. Your place in every book is kept. Each book's compiled stylesheet is also rebuilt once, which takes a fraction of a second.
- **Each picture is decoded again the first time you see it**, because pictures are now decoded at full resolution and their stored copies use a new format.
- **Home-screen thumbnails that were already made from a progressive-JPEG cover stay blurry** until they are made again. **Settings → System → Clear Reading Cache** remakes them, and also re-indexes every book.
- **Your timezone is carried over** and keeps exactly the same rules. If you never set a timezone, the device now shows London: it has been running on UK time all along, just labelled UTC. Pick your own zone, or the new plain UTC.
- **Reading statistics now keep the 100 most recently read books**, and each book's day-by-day record covers its last 60 reading days. Overall totals and your longest streak are kept. A statistics file that cannot be read is set aside as `reading-stats.corrupt.json` rather than overwritten.
- KOReader Automatic Sync is only available on the X4 Pro and the T5 S3.
- If you read in a language other than English, the first start after this update takes about a second longer while that language is unpacked into flash, as after 2.31. It happens once.
- The new labels are translated in German, French, Spanish, Italian, Dutch, Portuguese (PT and BR), Polish, Russian, Ukrainian, Belarusian, Slovenian and Swedish, and "Finished" in the reading statistics now reads "Last finished" in each of them. The Wi-Fi labels are also translated in the other languages, except that Danish, Finnish and Romanian show the three auto-connect labels in English. Otherwise Turkish, Vietnamese and the eight partly-translated languages show the new labels in English until a native speaker fills them in. The relative times on the reading-history line ("6m ago") stay in English in every language, as they already do on the Reading Stats screens.

## 2.31 — 2026-09-20

Everything since 2.30. Four larger reading sizes, a text size for the menus, and a firmware that came out smaller than 2.30 despite gaining both.

### Bigger text

- **Four new reading sizes: 20, 22, 24 and 26 pt**, available as the default size and as a per-book override. 18 pt was the ceiling, so a reader who cannot comfortably read it had nothing to move up to. 20 pt is a real typeface cut at that size — eight new faces, two families in four styles. 22, 24 and 26 pt enlarge the 20 pt master, because cutting all three for real would cost about 1.9 MB of flash the device does not have. The enlargement is area-weighted, and each distinct letter on a page is enlarged once and reused for the rest of that page.
- **Sizes are labelled by their point size** — 10pt through 26pt — instead of Tiny / Small / Medium / Large / X-Large. The adjectives ran out at "extra large", and they never said what they meant: "medium" was whatever 14 pt happened to be. Four places in the firmware kept their own copy of the list, two of which had gone stale, and one had them out of order — the picker read "12pt 14pt 16pt 18pt 10pt". The list is now derived from the single table that defines the ladder, so a size can only be added in one place. Your saved size is carried across, so every book keeps the size it was being read at.
- **Headings are sharper.** A heading is drawn by snapping its requested size to the nearest real face and enlarging whatever is left over. With the ladder stopping at 18 pt, a heading that wanted 25 pt took the 18 pt face and enlarged it by nearly half. There are rungs above it to land on now, so most headings are enlarged by a few percent or not at all.
- **A font installed on the card renders at every size too.** No `.cpfont` in existence ships anything above 18 pt, so the new sizes were unreachable on an installed font: the reader quietly put your typeface back to a built-in one. Your chosen typeface is now scaled from its closest face to the size you asked for, rather than being replaced.
- **Fix: changing the font or size from the reader menu did nothing until the book was closed and reopened** — and on a card font a size change did worse than nothing, silently swapping your typeface for the built-in one. Both symptoms, "nothing happens" and "it reverts to the default font", were the same bug seen from two sides: nothing re-loaded the font when an override changed, and the lookup that hands the font out accepts only an exact size match.
- Fix: a card font family that did not ship the size you asked for was read into memory in full and then not used.
- **New: Font Scaling Test** (Settings → System). Draws the whole ladder, 10 through 26 pt, for both built-in families, marking which sizes are real cuts and which are enlarged. It is here because the measurements cannot settle the question: they average out over a letter's whole area, and what a reader actually notices is edge definition and stem weight, which is exactly what enlarging trades away. So the decision rests on looking at it, on the panel, at its real resolution.

### The menus

- **New: UI Font Size** (Settings → Display: Normal / Large). Menu rows on a high-resolution panel are small and fiddly to hit with a finger. Large moves every menu, header and list row up one step. The reader's own status bar is deliberately left alone: it sets the text area a book is laid out into, and scaling it would re-paginate your whole library.
- Fix: in French, Brazilian Portuguese, Russian, Ukrainian and Belarusian, the setting that sets the size of the text *in a book* was labelled as the size of the text in the menus. It has always been the reader's size; the label was wrong, and with a real menu text size now sitting a tab away the two would have read alike.
- **Settings toggles are drawn as switches** rather than the words ON and OFF. Twenty-eight rows. Fix: Quick Resume on Timeout was the one on/off setting that kept showing text, because it was declared as a two-option list whose two options happened to be Off and On.
- **Every yes/no question has buttons on it now.** Clearing the cache, repairing the screen, confirming a firmware update and the general confirmation prompt all drew a centred question with nothing to press — the button-hint strip along the bottom was the only affordance, which on a device you are using with a finger is no affordance at all. The hint strip stays everywhere: it labels the physical keys, and on a device without a touchscreen it is the only affordance there is.
- **The reading-light pull-down is a drawer.** Swiping down from the top edge opened the Reading light settings screen — and opened it wrong: a screen titled "Reading light" whose single row was also "Reading light", costing a second tap to reach the controls. It is now a panel pulled over the page, only as tall as its contents, with the rest of the screen left standing.
- **Fix: a button press in a list could be missed entirely.** Moving the selection held the screen-drawing lock for the whole redraw, and buttons are read once per pass through the main loop — so a press that both started and ended inside that window was never seen at all. The longer the list, the slower the redraw, and the more presses went missing.
- Fix (touch): the first row of a list could sit hidden above a blank row until the next redraw, because the page size was worked out from a two-line row height where the list draws single-line rows. Seen in the reader menu's font size picker as soon as it grew to ten entries.
- **Fix: a partial repaint could draw on top of the previous screen.** Handing back the second framebuffer — which the home screen does while loading covers, and the reader does around building a chapter — threw away the frame that was actually on the panel, so anything that repainted part of the screen rather than all of it composited over a stale one.

### Speed

- **The font list is usable again.** Moving the cursor one row cost seconds: the preview re-read the font from the card, re-rendered the sample, and rewrote the whole 3.5 MB flash font cache — once per row. That last one also destroyed the selected font's cached copy, so merely opening the list made the next book you opened pay to rebuild it. Previews are now kept on the card and blitted back, about 120 ms a row with nothing allocated at all. On entry, any that are missing are built in one announced pass — "Creating font preview N/M", six families in around four seconds — and Back cancels it, after which the rest build as you browse.
- **Going in and out of a settings submenu no longer costs a two-second refresh each time.** The X3 clears accumulated ghosting with a slower refresh whenever a screen replaces something else, and settings asked for one on every return from a child screen, even when one had run three screens earlier and the panel was already clean. It is now spent only once several fast refreshes have gone by.
- Reads from the SD card transfer a sector in batches instead of one byte at a time — which is glyphs, chapter caches, cover images and the book itself.
- Trimming a label that is too long for its row is four to five times cheaper, and more than that the more there is to trim.

### Fixes

- **Fix: the web file browser could fail to reach Wi-Fi at all on an X3**, showing a plain connect timeout with nothing in the log to explain it. Joining a network is itself memory-hungry, and the radio was being brought up while a 52 KB framebuffer and the loaded font were still resident. Of the eight screens that use Wi-Fi, four freed that memory only after the join had succeeded, which is too late to help the join. The memory is now released at the point the radio comes up, which covers all of them.
- **Fix: a device left sitting in an OPDS catalogue never went to sleep**, and ran at full speed until the battery was flat. Browsing a catalogue, reading a book's details and looking at an error message are all screens you read, and they sleep like any other now; only the states with a transfer actually in flight keep the device awake.

### Room on the device

2.30 shipped with the firmware filling 96.7% of the space allotted to it — 219 KB spare on a 16 MB device. That margin is what a wireless update has to fit inside, and it was nearly gone. 2.31 adds an entire new typeface size and a second menu text size and still lands at 92.8%, with about 470 KB spare. Three changes paid for it, and none of them is visible while reading:

- **The other 23 languages ship compressed**, and whichever one you have selected is unpacked into a reserved slot in flash. Every language used to sit in the firmware in full, at all times, and a reader uses one. 232 KB.
- **Font data that describes the typeface rather than the size is stored once per family** instead of once per face — which characters it covers, the kerning classes, the ligatures. Across 55 faces that was 226 KB of byte-for-byte duplication.
- **Each letter's record is 6 bytes rather than 16.** Most of what was stored in it can be worked out from the letter's own width and height. About 480 KB, and looking a letter up is roughly 10% quicker as well, so this is not the trade it looks like.

### With thanks to

Where the code here is someone else's it is credited in the source file it lives in; where the idea is theirs and the code is ours, the source says that too.

- **Justin Mitchell** (@itsthisjustin) — the reading-light drawer's behaviour, and routing a held finger to a slider (crosspoint-reader #2983).
- **Jay Silverman** (@Techneaux) — the diagnosis behind lists dropping button presses (#3534).
- **Sung-jin Brian Hong** (@serialx) — giving a laid-out page's elements a single owner (#3518).
- **Uri Tauber** (@uritaube) — letting the OPDS catalogue sleep like any other screen (#3547).
- **Osakana Taro** (@osakanataro) — batching the SD card's SPI reads (#3501).
- The size ladder's idea — snap to a real face and scale only the remainder — is from **CidVonHighwind/microreader**.

### Upgrade notes

- **Chapters are re-indexed once per book the first time you open them**, because headings now reach the new larger faces and so break across lines differently. Your place in every book is kept.
- **Your reading size is carried over**, both the global one and any per-book override, even though the sizes were renumbered to put them in order.
- **If you read in a language other than English, the first boot after this update takes about a second longer** while that language is unpacked into flash. It happens once per update that changes any text, and not at all if none of the text changed. English is unaffected.
- **The first font load after this update is slower.** The flash font cache is rebuilt from the `.cpfont` files on your card, because the language slot now sits at the end of the same area of flash. Nothing you installed is lost — the flash copy was only ever a cache of what is on the card.
- The three new labels — UI Font Size, Font Scaling Test and the font-preview progress notice — are translated in German, French, Spanish, Italian, Dutch, Portuguese (PT and BR), Polish, Russian, Ukrainian, Belarusian, Slovenian and Swedish. Turkish and Vietnamese show the English text for those rows until a native speaker fills them in; the eight partly-translated languages are unchanged.

## 2.30 — 2026-09-16

Everything since 2.26. Two new devices, touch control throughout, and a long run of fixes to the boot and sleep paths.

### Two new devices

- **The Xteink X4 Pro and the LilyGo T5 S3 Pro now run this firmware**, alongside the X3 and X4. Both are ESP32-S3 devices with a touchscreen; the T5 S3 adds a backlight, and the X4 Pro a two-channel light whose warmth can be set separately. On both, the capacitive Home key is Confirm on a tap and Back on a hold. Touch is an addition, never a replacement: every button still does what it did, and all of it can be switched off.
- **Firmware is now published per device.** `firmware.bin` stays the combined X3/X4 binary under the name it has always had, so devices in the field keep updating as before; the new boards take `firmware-x4pro.bin` and `firmware-lilygo.bin`. The update check asks for its own device's file, and both the over-the-air path and the SD-card path now refuse an image built for a different device rather than installing it.
- Getting there meant unpicking an assumption that ran through the whole firmware: it asked "is this an X3?" and treated everything else as an X4. Pin assignments, the SD and display buses, the battery gauge, the clock chip, the panel controller and the display's own capabilities are now read from a per-device profile, so a fourth device is a profile rather than an edit in eighty places.
- Fix: the recovery firmware mode — hold Up and Power at boot — could not be reached on the X4 Pro or X4 Classic, because Up is the pin the chip samples at reset to decide whether to run the firmware at all. Holding it meant the firmware never started, which from outside is indistinguishable from a dead device: the documented escape from a bad SD card was the thing that looked broken. Those devices use Down instead.
- Fix (T5 S3): leaving the reader menu, and leaving a book, showed the old screen and the new one superimposed for a refresh. Fix (T5 S3): two cleaning passes in a row left both pages visible at once.
- Fix: on devices where the touch controller, the clock and the battery gauge share one wire, two of them could talk at once and corrupt each other — including a case where the display's power rails were raised while a frame was being clocked out.

### Touch

- **The whole interface answers to touch.** Rows, book covers, the home menu, the settings tabs, the on-screen keyboard, sliders, the dictionary's word picker, footnote markers and the button-hint strip along the bottom all respond to a finger. Lists use *point-then-confirm* — the first tap moves the highlight, a second tap on the same row opens it — so a mis-tap costs one more tap rather than an action to undo. If you would rather rows opened on the first tap, **Settings → Controls → Tap Action** switches it.
- **Twenty-odd gestures, each one assignable** like a button, under **Settings → Controls → Gesture actions**. Out of the box: tap the outer thirds to turn pages, tap the middle for the reader menu, hold left or right to skip a chapter, hold the middle to look a word up, hold the bottom to star the page, pinch to resize text, and turn two fingers to rotate the screen. Swipe sideways in a page-turn zone to jump ten pages. Swipe down from the top edge for the reading light, up from the bottom edge for the reader menu, and up or down at the left and right edges for brightness and warmth. **Settings → Controls → Gesture overview** draws the zones and your own assignments on the device itself, so it is always right even if the manual is not.
- **Hold the top-left corner to turn the reading light on and off, on every screen** — not just while reading. The corners answer only to a hold, never a tap, so no tap anywhere changed meaning; the other three are free for you to assign. Double-pressing Power does the same thing without touching the glass, which is the one that works in the dark.
- Two master switches, deliberately separate: **Touch Page Turn** governs the reading page (Off / Tap Zones / Swipe / Tap Zones Inverted) and **Touch Navigation** governs everything outside it. Turning off page turns so a resting thumb cannot flip a page should not also stop you tapping a book in the library. Neither can strand you — the reader menu stays reachable with page turns off, and Back and Confirm come in as button presses below the level these settings act on.
- The LilyGo T5 S3 has a Down key but no Up key, so paging a list *backward* has no button there: **tap the scroll bar** above the thumb, or swipe over the list. Both work on the X4 Pro too.
- Fix: taps were lost when the reader was busy or coming out of sleep, the carousel's side covers ignored taps, list rows were sized for an 800-pixel screen, and taps on the side button hints did nothing. Fix: a gesture that was refused said nothing at all, and "Built-in" did not say what it would actually do.
- On the X3 and X4 the touch code is compiled out entirely, so none of this costs those devices anything.

### Boot, sleep and wake

- **Fix: the device could hang on the way to sleep with the sleep screen showing and every button dead**, recoverable only with the reset pin (#155). The last thing the sleep path did was wait for the power button to be released, with no way out — a sticky switch, or a finger that never lifted, and it waited forever. It now gives up after five seconds and sleeps anyway.
- **Fix: an X4 could sit on the sleep screen ignoring the power button** (#155), which reads exactly like a dead device. Some X4 units do not latch their own power: they stay alive only while the button is physically held, and the firmware did not close that latch until well into the boot — after reading settings, checking the wake gate, three memory integrity walks and the update state. Anything shorter than all of that and the device dropped dead mid-boot with the sleep image still on the glass. The latch is now the first thing the firmware does.
- **Fix: one too-short press on the power button quietly powered the device off** instead of doing nothing. Refusing a press is a "nothing happened" answer, but on the X4 it was taking a path that cut the battery latch — downgrading the device from "asleep, wakes on a tap" to "off, needs a hold long enough to carry a whole boot", and losing the clock with it.
- **Fix (X3): the SD card stayed powered through deep sleep**, draining the battery, because the rail was only released on the X4 branch of the sleep path.
- **Fix: a deadlock while the reader was starting up**, plus a set of races and deadlocks between the drawing task and the main loop — including a shared file position used by two tasks at once, and the task watchdog being fed from a task that had never subscribed to it.
- **New Boot Diagnostics page** under Settings → System. It reports how this boot started, where the last sleep stopped, and pairs each sleep with the boot that followed it. The point is that "it failed to sleep" and "it failed to wake" look identical from outside, and almost nobody has a serial cable attached. One screenful, no scrolling — it is meant to be photographed into a bug report.
- Fix (X4 Pro): the main peripheral rail was dropped during deep sleep.

### The screen

- **Fix (X3): vertical banding on grayscale images.** The four-level image path staged its greys as a correction over a black-and-white base and resolved them with a short pulse — and that short pulse is what exposes the panel's own drive unevenness, showing as stripes every eight lines on anything dithered. Those images now carry the whole frame in one pass at the panel's full waveform. Measured upstream on the affected panel, the column variation drops from 3.5–4.7% of the black-to-white range to 0.9% and the eight-line pattern disappears. This covers the bitmap sleep screen and the book-cover sleep screen — a JPEG or PNG cover is decoded to a bitmap first, so it takes this path too — and grayscale images in the image viewer. Text rendering and the reader's own pages are untouched: the short pulse suits them.
- **Sleep images on the T5 S3 are drawn at the panel's real depth.** Every device dithered sleep images to four grey levels because that is all the display pipeline could carry, which is a hard ceiling on the older panels but not on this one. On a panel with more levels the picture is now decoded once and shown whole, and the "Equalize" filter is applied more strongly to match, since there is finally somewhere to put the extra range. On a bimodal cover that gains about six points of brightness and a fifth more local contrast.
- **New: Repair Screen** (Settings → System). Fast page refreshes deliberately skip the eraser, so ghosting builds up in a way the periodic clean-up does not fully clear. This drives every pixel hard between black and white several times and settles on white — about twenty seconds, nothing is deleted. It is a maintenance action, not a fix for ghosting while you read.
- **New: Screen Edge Margin** (Settings → Display: Narrow / Medium / Large). On the T5 S3 the case comes close enough to the live pixels that text at the edge is hard to read. This adds 0, 5 or 10 pixels on top of what the device declares. Narrow is the default and is exactly the old behaviour, so nothing moves unless you ask.
- **New: a "Lighter" step for text darkness**, in Settings and in a book's own overrides. Every existing step added weight and none took it off. It is modest — it moves the partly-inked edges of letters, not their cores.
- **Fix: an idle reader flashed the whole screen every fifteen minutes or so.** The ghosting budget is counted in pages, but the once-a-minute clock tick was spending it like a page turn, so the budget drained whether or not anyone was reading and a full refresh eventually fired for no reason but a changing digit.
- The "sunlight fading" toggle is now offered only on the devices whose glass actually fades, since enabling it costs panel time on every page.
- The clock in the status bar can sit at either end.

### Reading light

- The T5 S3's backlight is driven, on/off and brightness. On a two-channel light, warmth gets the same quick controls brightness has.
- **Brightness and warmth now preview live as you move the slider**, and Cancel puts back what you had. Choosing a light level used to mean picking a number, confirming, looking at the screen and going back in. If the light was off, previewing turns it on and then puts it back off — asking for a brightness is not asking for the light.
- Fix: brightness and warmth were not actually saved. Fix: one of the quiet background restarts could bring the light back at the wrong level.

### Reading

- **Fix: coming back from a footnote landed at the start of the chapter** instead of the page the note was on — and so did keeping your place across a font-size change. Positions are anchored to a paragraph so that re-flowing cannot move them, but the paragraph counter only saw paragraphs sitting directly inside the document body, and a large share of real books (anything Calibre has produced, for one) nest them one level deeper. Every page in such a chapter recorded "paragraph 0", which was then read as a real position meaning the top.
- **Fix: following a link could exit the book.** Back has only the saved position to return to, and a change intended to treat contents links as navigation rather than as a detour stopped saving one — so Back fell through and closed the book.
- **The footnote list now separates notes from navigation links.** A page's internal links were all recorded as footnotes, so a chapter's contents link sat among the real notes. Notes come first, then links, each marked and in page order. They stay in the list rather than being hidden, because without touch the list is the only way to reach a link at all.
- **Fix: hidden text was displayed.** Publishers use the HTML `hidden` attribute for answer keys, teacher's notes, alternate-language blocks and metadata that ships but must not show. The parser never looked at it.
- Fix: `!important` was stripped from only twelve kinds of CSS declaration, so the rest lost out to rules that should not have beaten them. Fix: a footnote reference styled on the link itself, rather than wrapped in a `<sup>`, was drawn full-size on the baseline. Fix: Korean text written as combining jamo was not composed into syllables.
- **Fix: looking a word up selected fragments rather than words** (#206). With bionic reading on, "reading" offered "read" and "ing" separately; a word hyphenated across a line break offered each half. Neither looked up. A word broken at its own hyphen resolves either way now.
- **Fix: an image could be replaced by its alt text and stay that way** (#249). Reading an image's dimensions is refused when memory is short, which is meant to be a statement about one moment — but on the main path the refusal was written into the chapter's cache, where it survived page turns and re-entry. Changing the font was what brought the picture back, which is how this was found. The reader now frees what it can and tries again before giving up.
- Fix: a chapter was rebuilt from scratch after a single failed allocation, and an SD-card font could lose an entire style — and so every letter on the page — for want of one block of memory slightly smaller than the one asked for. Fix: a partly-extracted cover is decoded rather than discarded.
- Fix: the header could clip a long label on the right. Fix: text inside nested tables was dropped. Fix: a failed archive read was treated as an enormous one.

### Library, menus and transfer

- **Settings and the reader menu are now tabbed** — Navigation, Settings, Sync and Tools in a book; Display, Reader, Controls and System outside it — instead of one long list. The design is adapted from **CrossInk** by uxjulia.
- **Fix: one press in the file browser ran two handlers.** Confirm entered a folder and then immediately opened the first thing in it; Back always left the browser however deep you were, because the short-press "up one folder" branch could never be reached.
- Fix: picking a firmware file from a folder with 64 or more files in it listed the books next to them, and picking one handed an EPUB over as firmware.
- Fix: a submenu could contain itself. Fix: a settings row did not repaint after being toggled. Fix: taps on weather search results did nothing.
- **New: USB Drive on the X4 Pro and LilyGo T5 S3.** The card appears on a computer as an ordinary removable disk, so books go on and come off with the file manager. On those devices it replaces USB Transfer, which had nothing left to offer once a computer can mount the card directly.
- **Security fix: the web file browser could be walked out of its protected folders.** The rules that keep dotfiles, `System Volume Information` and the cache folder off-limits look only at the last part of a path, which is only sound once `..` has been resolved — and six handlers never resolved it. Download, delete and upload were all affected, and an uploaded file name carrying its own separators landed wherever it liked.
- Fix: Wi-Fi went into power-saving during OPDS browsing, book downloads and KOReader sync, which is where it hurts most. Fix: a screenshot over the cable arrived truncated.

### Under the hood

- Images and covers are noticeably quicker: a stored PNG is decoded where it lies instead of being unpacked first, both pixel caches are written from one pass, writes to the card are buffered, the cover's metadata parse is remembered, and the extracted-image cache is keyed so it survives a layout change.
- A chapter's anchors are streamed to the card rather than held in memory — the single largest chapter-sized allocation in a build — and the footnote preview index now lives on disk, which lifted the cap that made books with more than about five hundred notes give up part-way through. Style lookups skip work that could never match.
- SD-card font glyphs are read straight from the flash mapping instead of being copied into memory a page at a time, which is what was competing with the image decoder above.
- Fix: the home screen retried a 48 KB allocation that could not succeed, once per redraw, for the rest of the session.

### With thanks to

Much of this release is ported from, or built on, other people's work. Where the code is theirs it is credited in the source file it lives in; where the idea is theirs and the code is ours, the source says that too.

- **uxjulia** (Julia Nguyen) — USB mass storage, from the firmware activity down to the USB handoff (crosspoint-reader #3203, freeink-sdk #36/#53/#57), with Justin Mitchell and Uri Tauber; the footnote-reference styling fix (#3355); and **CrossInk**, whose icon-above-label tabbed reader menu this release's menus are modelled on, and whose guide-dots reading aid and table column sizing were earlier borrowings.
- **Bryan O'Sullivan** (@bos) — the diagnosis, encoding and measurements behind the X3 grayscale banding fix (crosspoint-reader #3469; freeink-sdk #94/#95).
- **Justin Mitchell** (@itsthisjustin) — per-device firmware assets and the wrong-device guard (#2880, #2983).
- **Uri Tauber** (@uritauber) — freeing dictionary font caches on exit (#3317); firmware download links on pull requests (#3389).
- **Sung-jin Brian Hong** (@serialx) — Hangul jamo composition (#3036); retrying the glyph arena smaller instead of dropping the style (#3126).
- **Sylve** (@s0lness) — found and fixed the web file browser path traversal (#3353).
- **Joe Harpham** (@jjharpham) — the HTML `hidden` attribute (#3390).
- **Foulad** (@sfoulad) — the failed archive read (#3244); Wi-Fi power-save during downloads (#3252).
- **Phạm Bình An** (@brianhuster) — `!important` on every declaration (#3221).
- **Jadehawk** (@jadehawk) — keeping Wi-Fi awake through KOReader sync and authentication (#3233).
- **adiskill** — reaching the reader menu with touch page turns off (#3319).
- **FDKevin** (@fdkevin0) — the clipped header label (#3235).
- **YUN-JIE** (@YuunJiee) — moving the settings category table into flash (#3364).
- **Antoine Aflalo** (@Belphemur) — holding the X4 Pro's peripheral rail through deep sleep (#3215).
- **Oliver Freyermuth** — memory plotting for the S3 devices.
- **jetaudio** — panel, light and sleep bring-up for the T5 S3 (freeink-sdk #51).
- The screen repair sequence is modelled on `repair()` in **azw413/lilygo-t5s3paperpro-rs**, an independent driver for the same panel family.
- The `freeink-sdk` this firmware sits on is maintained upstream by the Free-Ink project. This release takes several resyncs with it — the largest carrying forty-eight upstream commits — alongside the panel, light, USB and grayscale work contributed back the other way.

### Upgrade notes

- **Download the file that matches your device.** X3 and X4 keep `firmware.bin`; the X4 Pro takes `firmware-x4pro.bin` and the LilyGo T5 S3 takes `firmware-lilygo.bin`. An image meant for another device is now refused rather than installed.
- Chapters are re-indexed once per book the first time you open them, because hidden elements, `!important` and footnote-reference styling all change how a page is laid out. Your place in every book is kept.
- On the X4 Pro and the LilyGo T5 S3, USB Transfer is replaced by USB Drive. The X3 and X4 are unchanged.
- **Any gesture assignments you had customised are reset to the new defaults.** The vertical swipes changed meaning during this cycle — they are anchored to the left and right edge columns now rather than to halves of the screen — so a stored choice named a gesture that no longer exists. Button assignments are untouched.
- The reading light's on/off state is restored on wake only if **Restore Light on Wake** is set; brightness and warmth are always remembered.
- The new touch, gesture, reading-light and diagnostics labels are translated in German, French, Spanish, Italian, Dutch, Portuguese (PT and BR), Polish, Russian, Ukrainian, Belarusian, Slovenian and Swedish. Turkish and Vietnamese show the English text for those rows until a native speaker fills them in; the eight partly-translated languages are unchanged.
- See **[Touch Controls](docs/user-guide/controls-and-touch.md#touch-controls)** in the user guide for the full gesture reference, or **Settings → Controls → Gesture overview** on the device.

## 2.26 — 2026-08-28

- **Buttons now follow the screen, not the panel.** The four front buttons and the two side buttons sit on different edges of the device, so rotating it swaps which axis each pair moves along — but navigation still assumed portrait. In landscape a list stepped with the buttons beside the screen and jumped pages with the ones below it, the two directions were often reversed, and the hint labels named buttons that did something else. Every list, cursor, keyboard and picker now works out which physical button points the way you mean for the orientation you are holding, and each hint is drawn beside the button that performs it. Page turns, yes/no prompts and your own short/double/long press assignments keep their fixed buttons, as before.
- Fix: held upside down (inverted portrait), the labels on the four front buttons were drawn upside down.
- **Fix: verse and quotations lost their first letters** (#198). Poetry is usually marked up with the indent on the stanza and the hanging indent on each line. Only the first line of a stanza ever picked up the stanza's indent, so from the second line on the text started off the left edge of the screen and its first letter was clipped away. Text could also be pushed off-panel by a negative margin, or by a hanging indent deeper than the indent it hangs out of. Two visible consequences: a line continued with a line break keeps its paragraph's indent instead of getting a fresh first-line indent, and a table inside an indented block is now indented with it.
- **Fix: sleep-screen covers came out nearly black with the "Adaptive" filter.** The filter corrected the picture's own tonal range and the reader then dropped the panel's brightness measurements, so it re-corrected on top — on a sample cover 87% of the image landed in the two darkest levels against 31% with the filter off. Book images were never affected; only the sleep screen.
- **New "Equalize" cover filter** (Settings → Display → Sleep Screen Cover Filter). "Adaptive" stretches a picture between its darkest and lightest points, which does nothing for a cover that is mostly dark with a small bright title — five of seven sample covers came out effectively unchanged. Equalize spreads the tones by how much of the picture actually carries them, so those covers gain real contrast. It is a stronger transform, so smooth backgrounds show a little more dither texture; both are worth trying on your own covers. Applies to inline book images as well.
- **HTTPS connections are now really verified.** Every https request checked the server's certificate and then quietly repeated the request without checking when that failed, so a bad certificate was simply accepted — including on the KOReader sync connection, which carries your sync password. Verification failures are now reported instead. To reach a self-hosted server with a private or self-signed certificate there is a new **Skip HTTPS validation (risky)** toggle under Settings → System; firmware updates stay verified whatever it is set to.
- Fix: signing in to or syncing with some KOReader servers reported a Wi-Fi login page ("captive portal") when the server was simply saying it had nothing stored for that book yet. Servers spell that several ways, and two of them — an empty JSON string and a bare `null` — were being read as a portal.
- **Checking the time is about three seconds faster.** The system clock's time request used to sit in a random delay of up to five seconds before the first packet left the device, on an exchange that takes a few hundredths of a second. The reader now asks directly, and only falls back to the old path if that gets no answer. This delay was paid on every sync, timezone detection and weather update that needed the clock set.
- Wi-Fi connects more reliably: the radio no longer dozes between beacons while connecting, which is what turned a weak moment into a ten-second dead attempt before the retry, and the channel scan is back at its longer dwell after a shorter one made the reader miss access points it could see perfectly well.
- **About 30 KB more memory free**, on a device with roughly 380 KB in total: the Wi-Fi driver's non-critical code is loaded from flash rather than kept resident, two system tasks had their stacks cut to what they actually use, and unused cloud-service components are no longer built in. More free memory means fewer of the restarts and slow rebuilds that a fragmented heap causes. The trade is lower Wi-Fi throughput during transfers, which is a fair swap for a device that syncs a page number and occasionally downloads a book.
- Fix: a PNG uploaded through the web file browser was converted to a JPEG on its way to the card (#196). Only JPEGs are re-encoded now, which is what that step was for.
- "Auto page turn" moved to the top of the reader menu, beside the other reading controls.
- Fix (X4): heavy ghosting after an anti-aliased page. The panel's charge pump was left powered between an anti-aliased page and the next black-and-white one, and could not clear the grey charge at reduced strength.
- Upgrade notes: chapters are re-indexed once per book the first time you open them, because indented blocks are laid out differently — your place in every book is kept. The two new setting labels ("Skip HTTPS validation" and the "Equalize" filter) are English-only in this release; the other 14 languages show the English text until the next translation pass.

## 2.25 — 2026-08-22

- **New: dictionary lookup.** Copy a StarDict dictionary into `/dictionaries` on the card, choose it under Settings → Reader → Dictionary, then look a word up from the reader menu or from any button you map to the Dictionary action. Left/Right steps word by word, the side buttons jump between lines, Confirm shows the definition. Definitions keep the dictionary's own headings and emphasis when there is memory for it and fall back to plain text otherwise. With more than one dictionary installed, Confirm on the definition screen switches to the next one and remembers the choice. Plurals, possessives, verb endings and a dictionary's own synonym list are tried automatically, and a hyphenated compound falls back to its parts ("multi-billionaire" → "billionaire"). A word the dictionary does not have is drawn as an outline before you press anything, so you can see there is nothing to look up. Pronunciation renders properly: Noto Sans now carries the phonetic alphabet, and a font that lacks a symbol draws a close lookalike instead of a row of boxes. Nothing is bundled — dictionaries are files you put on the card; see `docs/dictionary.md`.
- **Lists move faster.** Up and Down step one item; Left and Right now jump a whole screen and keep going while held, so crossing a few hundred chapters or files no longer means holding a button and waiting. Double-tapping Up or Down does the same jump on the screens whose Left/Right are already taken — the file browser, where Options has moved to a long press on Right and the long-press delete is gone (the context menu offers the same thing).
- Long titles in the file browser now wrap over up to three lines instead of being cut off. A folder holding one series used to show the same truncated text on every row, because the part that tells the books apart is the part that got cut.
- Fix: a double-tap on Up/Down registered as two single steps about nine times out of ten — a screen refresh between the two taps was enough to lose the gesture.
- Fix: on a list that fits on one screen, two quick taps threw the selection to the far end instead of moving two rows, and a third tap wrapped it back to the top.
- Fix: on the starred-books screens and the Wi-Fi list, one press did two things at once — it moved the selection *and* triggered the row's action (rename or delete, connect or rescan).
- Recent Books shows covers in a 2×2 grid instead of 3×3. At three columns a cover was drawn about 105×158 pixels, too small to recognise the artwork; the grid now works its size out from the panel, and covers are drawn at their stored size rather than scaled down, which also removes the faint grid pattern that rescaling left in them.
- Fix: a book whose cover is stored in a format the reader cannot decode (an AVIF named "cover.png", for instance) was unpacked from the book again on every pass through the shelf, about 1.3s each time — and a cover that failed also left the *next* book showing as coverless for the rest of the session. Scanning covers no longer writes a helper file to the card for every book it passes, either.
- Fix: opening Recent Books in cover mode could restart the device, as could a chapter whose cache was dropped before it was ever read.
- **Tables** (#186). Tables came out as loose text whenever a cell spanned some but not all of the columns — which is how Standard Ebooks writes row headers, so nearly every table in those books fell back. Three more table fixes came with it: a table that crosses a page break repeats its header row at the top of the next page, a `<caption>` no longer prints below the table it belongs to, and a table keeps its own indentation instead of always spanning the full width.
- Fix: tables could disappear from a chapter completely, and a chapter could be cut short and its shortened form cached, both because memory checks were set far above what the work behind them actually needs. The reader noticed the short chapter and quietly built it a second time, so this also removes duplicated work on table-heavy books.
- Fix: a KOReader or OPDS server address typed with a single slash ("https:/example.com") could never connect, and reported an unrelated redirect error after three timeouts — one slash and two are hard to tell apart on e-ink. Such an address is now repaired as you enter it, and one already saved is repaired at the next boot.
- Fix: the clock in the status bar overlapped the battery percentage when the battery read 100%.
- Fix: an X3 with a USB cable attached could produce no serial output at all for a whole session — the log you are asked for when something goes wrong. Plugging the cable in after boot now opens the log too, instead of needing a restart.
- Pages are built with about 7.5% fewer memory allocations, which leaves the heap less broken up over a long reading session.
- Upgrade notes: chapters are re-indexed once per book the first time you open them, because table cells now record how many columns they span — your place in every book is kept. If you install a dictionary, prefer a plain `.dict` over a `.dict.dz`: the compressed form needs a 32 KB unbroken block of memory that a long reading session cannot always spare (`dictunzip` on a computer converts it).

## 2.24 — 2026-08-20

- Fix: wide images were shown with a large black bar underneath, and other pictures came out stretched or squashed. Six separate problems in how images are sized and drawn are fixed, including a cover that looked right at the top and repeated a single line for the rest of the way down.
- Chapters full of pictures now open straight away. They used to spend up to a minute preparing every image in the chapter, including ones on pages you never reach.
- Fix: pictures could stop appearing for the rest of a book after a brief moment of low memory.
- Fix: some books would not open at all — every chapter failed. They open normally now.
- Fix: Cyrillic text was missing letters.
- Fix: "Normalize font size" had no effect on books that set their text size in a stylesheet. Those books stayed slightly off the size you chose and looked a little blurred. Headings still keep the size their publisher gave them.
- The first footnote in a book no longer sets off "Gathering footnotes" and then "Indexing". Notes are prepared one chapter at a time now, so jumping to a note and back is immediate, and books whose later chapters you never open no longer pay for them. Previews also read better — no stray link or heading text mixed in — and coming back from a note returns you to the paragraph you were reading rather than roughly the right page.
- The reader menu, table of contents, footnote list and bookmarks are about three times quicker to open and to move around in.
- Fixed two freezes that could only be cleared with the reset button: one after a long press — most often when starting a KOReader sync from inside a book — and one when opening the menu, contents, footnote list or bookmarks. Two unexpected restarts around footnotes are fixed as well.
- Fix: waking straight back into a book could draw the page on top of the sleep image instead of replacing it (X4).
- Fix: signing in to a KOReader server failed after the device had been fully switched off, with an error that gave no clue why.
- Fix: the clock on X4 lost time badly. Several ordinary actions — finishing a sync, leaving the web server, downloading a font, installing an update — restart the device quietly in the background, and each one set the clock back to when it last checked the time. It now keeps the time across those restarts.
- Wi-Fi now always connects to the strongest access point. It could previously pick a distant one when several share a network name, take six or seven seconds, or report "no access point found" and quietly try again. Connecting takes about three seconds and behaves the same way every time.
- Fix: on the newer X4 units with the updated screen, the display was upside down and quick page refreshes showed nothing at all.
- Reading statistics are only loaded when you open a screen that shows them, which leaves more memory free while you read.
- The firmware went from almost completely full to about 93% of the space available, mostly by storing the fonts more compactly. Nothing about the fonts themselves changed. This is what made room for the fixes above.
- Upgrade notes: chapters are re-indexed once the first time you open each book, because of the image and text-size fixes above — your place in every book is kept. Pictures are prepared again for the same reason, so the first look at an illustrated chapter is a little slower than the second. If your X4's clock has been badly wrong, it will put itself right the next time the device is online.

## 2.23 — 2026-08-16

- Fix: letters were unevenly thick within the same word (#149). The reader fonts were built without grid-fitting their stems, so an identical stem shipped as 3 pixels of ink in one letter and 4 in the next — at Bookerly 14 it split `b d f i n r u` from the rest of the alphabet. All 40 built-in reader faces (Bookerly and Noto Sans, 10-18pt, four styles each) and 24 of the 28 SD card font families are rebuilt. Letter *spacing* is untouched, so no book repaginates and no reading position moves.
- Waking from sleep is faster and less fussy. The boot no longer runs behind your finger — it used to stop and wait for the power button to be released, and since nothing on screen confirms the press was accepted, people held on, which is exactly what made it slow (measured on X4: 3.9s to a visible page instead of 6.8s). The hold needed to wake is also shorter, and a quick double-click now wakes the device, which it previously refused even though a double-click is what put it to sleep.
- Fix: reading could jump back to the start of the chapter (#147). The anchor a chapter rebuild resolves into was written once when the chapter was entered and then left frozen, so any mid-chapter rebuild — a background build aborting on low memory, a footnote gather, a failed page load — dropped you at the top of the chapter, and the next page render saved that position, so it survived a reboot. The anchor now follows the page you are actually on.
- Fix: a single failed allocation while turning a page deleted the chapter's cache and re-indexed the whole chapter. The cache file is almost always intact in that case; the reader now frees what nobody is waiting on and re-reads the same file, and only rebuilds if that fails too.
- Read-ahead and in-place chapter builds are admitted by a memory check that was asking for more than any build has ever needed, so it could never pass. The check is corrected; the safety margins themselves are unchanged.
- The SD card font "Readerly" is replaced by "Libron" from the same author under the same licence — Readerly was withdrawn upstream and could no longer be built. Its listing also claimed Cyrillic coverage it never had.
- Upgrade notes: the built-in fonts come with the firmware, but SD card fonts are files on your card — Settings → Fonts will now offer an update for every family you have installed, and the fix only applies once you take it. Readerly is no longer in the catalogue; an installed copy keeps working, but Libron is its replacement.

## 2.22 — 2026-08-14

- Background chapter build (read-ahead) now actually runs on device: its memory floors were unreachable — one by 12 bytes, another excluding every book with embedded CSS — correct builds were being discarded as "degraded", and background work ran at the 10 MHz idle clock. A section that took 28s to build now takes ~2s, the up-to-1.2s input freezes during a background slice are gone, and read-ahead waits 1.5s of stillness instead of 4s so it also works while skimming.
- Fewer restarts while reading: the fragmentation caused by a page render interleaving with a live chapter build is fixed (font page slots released, build arena adopted mid-build, arena-aware image decode floors).
- Added web-UI plugins loaded from the SD card (`/.crosspoint/plugins`), with four bundled: metadata-editor (edit title/author/series/description and manage covers, incl. Open Library / Goodreads / Google Books cover search), organize-by-author, find-duplicates and a reference plugin. Plugins run in the browser; a manifest declares which capabilities and remote hosts they may use.
- Added Calibre `book.opf` metadata sidecars: a `book.opf` beside a book overrides its embedded title, author, language, series and description without rewriting the EPUB.
- Added "Adaptive" as a fourth Sleep Screen Cover Filter, applied to BMP and full-screen PNG sleep images and to book covers, with line art detected and left alone.
- Inline images in books now render in grayscale (and get adaptive tone mapping) when anti-aliasing is on.
- KOReader sync: new "On Progress Conflict" setting ("Ask every time" / "Use furthest", changeable from the compare screen), automatic discovery of the document id the server actually uses (KOReader defaults to a content hash, we defaulted to filename — the two never saw each other), an optional sync when a book is finished, and a configurable auto-push page threshold.
- Idle light sleep: the chip now halts between button polls when idle, with unchanged button response. Light-sleep and deep-sleep behaviour is reported on the System Information screen.
- Faster boot (~0.45s off the recovery-combo check) and ~0.5s faster wake straight back into a book on X3.
- Sleep images are now decoded once and cached in a sidecar, instead of three or four times per sleep.
- Books with no real footnotes no longer pay a ~2.8s whole-book scan before the first page.
- Web file browser: images preview in-page instead of downloading, and dropping a folder now uploads its contents with the folder structure intact.
- Fix: an oversized table cell deleted itself and every earlier cell in the same table; tables now lay out row by row, which also removes the limits that made large tables abort a page build.
- Fix: the e-ink panel and the SD card share one SPI bus but only storage locked it, so an interleaved refresh and SD read could corrupt data or panic the system.
- Fix: a failed footnote gather recorded "this book has no footnotes" permanently, surviving reboots.
- Fix: finishing a book synced the start of the last chapter instead of the end.
- Fix: applying remote KOReader progress resolved the position correctly and then discarded it.
- Fix: KOSync now accepts any 2xx response from compatible servers.
- Fix: watchdog-triggered resets are now reported as crashes instead of rebooting silently.
- Fix: X3 reported USB connected and showed the charging icon when detached with a full battery.
- Fix: the web Settings page could stall or trip the watchdog by opening three simultaneous connections.
- Fix: replacing a book cover by hand had no effect, because the cached thumbnail was never invalidated.
- Fix: a finished book left its metadata sidecar behind when moved to /COMPLETED.
- Fix: sleep and wake button handling now agree with each other.
- Hardening: stored credentials (Wi-Fi, KOReader, OPDS) are decoded with a bounded buffer.
- Translations: the 13 strings that were still English-only (the new KOReader sync and sleep settings, the adaptive filter, "Normalize font size", NTP server and the new System Information rows) are now translated in all 15 fully-maintained languages — German, French, Spanish, Italian, Dutch, Portuguese (PT/BR), Polish, Russian, Ukrainian, Belarusian, Slovenian, Swedish, Turkish and Vietnamese.
- Upgrade notes: book covers are re-generated once (they are now cached as 8-bit greyscale so they can be tone-mapped), sleep images gain a small hidden `.pxc` cache file beside them, existing KOReader configurations keep "Ask every time" while new installs default to "Use furthest", a `book.opf` beside a book now takes precedence over the book's own metadata, and web plugins run unsandboxed on a web server that has no authentication — install only ones you trust.

## 2.21 - 2026-08-03
 - Recognition of newer X3 / X4 batches with alternative display controller
 - Implemented "Normalize font size" as a user setting that snaps publisher near-body font wrappers (e.g. around whole paragraphs) back to native 100%
 - Fix: The webserver settings screen could be mangled if the koreader password contained special character
 - Fix: Koreader server authorisation and registration could fail under heavy memory load
 - Fix: Font download could fail under heavy memory load
 - Fix: OTA update could fail under heavy memory load
 - Fix: The involuntary "wake on short power button press" has been resolved
 - Fix: Relative image sizing recognizes outer blocks

## 2.20 — 2026-08-02

- Major page-render speedup on styled books (most commercial EPUBs set a body font size): X4 page render ~450ms → ~50-100ms, X3 ~950ms → ~545ms.
- Page turns feel snappier — the anti-aliasing touch-up is now dropped when you navigate away mid-render instead of finishing it first.
- Fixed a freeze (up to ~28s) finishing a book that has sequels in the same folder.
- Faster library browsing, cover thumbnails, Wi-Fi/web file transfer, and opening of very large books.
- Fixed crashes/failures opening very large books (1700+ chapters) under low memory.
- Fixed a blank cover/title page on books with SVG-wrapped cover art.
- Added drop-cap support (large stylized first letters).
- Fixed button input on the "book finished" screen, dropped page-turns on side buttons, and a footnote-list double-skip.
- Left/Right buttons and labels now work correctly in the reversed (rotated) mounting orientation.
- X3: fixed the charging icon sticking on after unplugging, and the SD card not powering down in sleep (battery drain).
- More reliable Wi-Fi connects (DNS stall fix) and better AP selection when several share an SSID.
- Known issue: newer X3/X4 hardware batches with updated display panels aren't supported yet.

## 2.10.1 — 2026-07-17

- Fixed some EPUB3 books (common Calibre/Pandoc output) failing to open due to a metadata-parsing regression introduced in 2.10.

## 2.10 — 2026-07-17

- Reintroduced progressive JPEG support and reduced image-decoder memory use.
- Added guide dots and inline footnote previews from a book-level cache.
- Added configurable OPDS download folder/filename format.
- Fixed a crash entering deep sleep on the web-transfer screen, an AP low-memory crash on X3, and an out-of-bounds page bug on fast page-turns.
- Fixed ZIP scanning for large/fragmented EPUBs and reduced CSS-related OOM risk.
- Faster shutdown; ~3KB flash saved via zopfli compression.

## 2.09-freeink — 2026-07-14

- Switched to the official freeink display SDK (from open-x4-sdk).
- Fixed several X4 ghosting issues (popup and section-crossing).
- Added an optional X4 display overclock for faster screen refresh, and SDK/version info on the System Information screen.

## 2.09 — 2026-07-14

- Fixed a cover-thumbnail deadlock on a corrupted cached cover image.
- Fixed dither-band artifacts in JPEG decoding.
- Kept full CPU speed while home-screen covers are still resolving (faster library home screen).
- Fixed the web server blocking book listing for Calibre-connected devices.

## 2.08 — 2026-07-13

- Fixed a sporadic missing page update.
- Folded the X4 anti-aliasing pass into the page-refresh window (fewer/faster refreshes).

## 2.07 — 2026-07-09

- Cut first-open time on large books via buffered EPUB cache I/O.
- Fixed secondary-framebuffer release during first-open book indexing.
- Completed the Swedish translation.

## 2.06 — 2026-07-08

- Added support for different font sizes and improved font scaling/reuse.
- Fixed KOReader sync (KOSync) failing under low memory.
- Fixed an OOM reboot from loading the printed-page list all at once.
- Fixed sleep-screen cover Fit/Crop display issues.

## 2.05 — 2026-07-02

- Improved font upscaling quality.
- Added support for rendering large embedded covers on the sleep screen.
- Added an optional physical page-number display.
- Fixed several ghosting issues (indexing popup, X4) and a classic-theme list display bug.

## 2.04 — 2026-06-29

- Added a live "page X of ~Y" estimate while a section is still building.
- Added a book-keyed HTML cache to skip re-inflation on reopen.
- Fixed reader resuming at the chapter start instead of the saved position.
- Re-rendered UI fonts with a native monochrome rasterizer for crisper text.

## 2.03 — 2026-06-26

- Fixed tall images not being sliced properly.
- Fixed a display-refresh race that could cause ghosting.
- Hardened OTA update-metadata fetching; added low-memory safety nets.

## 2.02 — 2026-06-24

- Reworked the web server to release memory properly (stability).
- Fixed anti-aliasing/half-refresh behavior when the sunlight fix is active.
- Fixed a couple of settings submenu bugs.

## 2.01 — 2026-06-24

- Fixed an XML parser regression that could cause books to fail to open.

## 2.00 — 2026-06-23

- Added USB serial file transfer (MicroReader-compatible), with host-side Total/Double Commander plugins.
- Made serial downloads reliable (fixed dropped bytes on transfer).
- Added "more books by this author" lookup and a Power-button shortcut to select a footnote.
- Fixed CSS parent/child margin collapsing.

## 1.99 — 2026-06-18

- Added file-browser sorting (name/date/size/type) and an options menu; bounded-RAM browsing for very large folders.
- Added smallcaps support and persistent file timestamps (RTC-backed).
- Fixed a downscaling darkness issue and carousel-exit ghosting.
- Improved cover-thumbnail handling and background slicing for carousel covers.

## 1.50 — 2026-06-15

- Replaced the JPEG decoder (TJpgDec), fixing several JPEG/GIF decoding bugs and X4 ghosting issues.
- Improved rendering speed for image-heavy documents and CSS-heavy books.
- Reworked the recent-books grid view and fixed stale highlights in it.
- Unified the input handling for TXT/MD readers with the main reader.
