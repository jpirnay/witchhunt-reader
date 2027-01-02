[← User Guide](../../USER_GUIDE.md) · [Getting Started](getting-started.md) | [Home & Library](home-and-library.md) | **Reading** | [Controls & Touch](controls-and-touch.md) | [Transfer & Sync](transfer-and-sync.md) | [Languages & Fonts](languages-and-fonts.md) | [Settings](settings.md) | [Troubleshooting](troubleshooting-and-limitations.md)

# Reading Books

Once you open a book (EPUB, TXT, Markdown or XTC), the controls shift to reading. This page covers turning pages, navigating chapters, the reader bars and live layout sheet, the reader menu, footnotes, bookmarks, in-book search, finishing a book, and Adobe DRM protected books.

## On this page

- [Page Turning & Chapter Navigation](#page-turning--chapter-navigation)
  - [Page Turning](#page-turning)
  - [Books That Turn Right to Left](#books-that-turn-right-to-left)
  - [Chapter Navigation](#chapter-navigation)
  - [Chapters Cut After Their Heading](#chapters-cut-after-their-heading)
  - [Leaving a Book & Keeping Your Place](#leaving-a-book--keeping-your-place)
- [Reader Bars & Live Layout](#reader-bars--live-layout)
  - [Reader Bars](#reader-bars)
  - [Text and Layout Tabs](#text-and-layout-tabs)
- [Reader Menu](#reader-menu)
- [Reading Profiles](#reading-profiles)
- [Table of Contents (Chapter Selection)](#table-of-contents-chapter-selection)
- [Footnotes & Link History](#footnotes--link-history)
- [Bookmarks](#bookmarks)
- [Searching the Book](#searching-the-book)
- [Dictionary Lookups](#dictionary-lookups)
- [Finished Book Screen](#finished-book-screen)
- [Text Files](#text-files)
- [Protected Books](#protected-books)

---

## Page Turning & Chapter Navigation

### Page Turning

| Action | Default Buttons |
| --- | --- |
| **Previous Page** | Press **Left** *or* **Up** |
| **Next Page** | Press **Right** *or* **Down** |

These are the default bindings. Side buttons (**Up** and **Down**) and front buttons can be remapped or have their short, double and long-press actions amended individually under **Settings → Controls → Button Actions** (there is no dedicated swap toggle). See **[Buttons, Touch, Remotes & Reading Light](controls-and-touch.md)**.

By default, a short press of the **Power** button is ignored (or acts as **Confirm** on the BOOX Picco). You can amend it individually under **Settings → Controls → Button Actions → Power Button → Short Press** — for example, set it to **Next Page** or **Sleep**.

### Books That Turn Right to Left

A book set vertically (**Vertical Text** in **[Reader Settings](settings.md#reader)**) is read the way a Japanese book is: its pages turn right to left. So are the pages of a book in a right-to-left language (Hebrew, Yiddish, Arabic, Persian, Urdu and the other Arabic-script languages), unless the book itself says its pages turn left to right, and of a book in another language whose publisher says they turn right to left.

With **Page Turn Buttons** on "Follow Book" the Left button shows the next page and the Right button the previous one, and the chapter skips on a long press swap with them. Taps and swipes on a touch device follow the same direction (see **[Reading Page Taps & Holds](controls-and-touch.md#the-reading-page-taps-and-holds)** and **[Reading Page Swipes](controls-and-touch.md#the-reading-page-swipes)**), the progress bars fill from the right, and the jump-to-percent screen moves from the right as well. The dictionary's word screen follows the columns: **Up** and **Down** move along the column, word by word and on into the next column, **Left** moves to the next column (the one to its left) and **Right** to the previous one (see [Dictionary](../dictionary.md#looking-up-a-word)).

### Chapter Navigation

- **Next Chapter:** Press and **hold** the **Right** (or **Down**) button briefly, then release (default).
- **Previous Chapter:** Press and **hold** the **Left** (or **Up**) button briefly, then release (default).

Chapter navigation is the default long-press action on **Left**, **Right**, **Up** and **Down**, and can be disabled or changed individually under **Settings → Controls → Button Actions** (for example, set Long Press to **Ignore**) to help avoid changing chapters by mistake.

### Chapters Cut After Their Heading

Some books (often ones converted with Calibre) keep a chapter's heading, its number say, in a file of its own and the chapter's text in the next one. Every file of a book starts a new page, so such a heading used to stand alone on a page. The reader now shows it at the top of the chapter's first page, as the book's other chapters are, and counts the chapter's pages exactly from its first page. A bookmark you set on such a heading page is on the chapter's first page now. Books laid out vertically are left as they are.

### Leaving a Book & Keeping Your Place

- **Leave the book:** Press **Back** to close the book and return to where you opened it: the **[Home](home-and-library.md#home-screen)** screen, or the **[Library](home-and-library.md#library-screen)** at the tab, the folder or author, and the row you opened it from. Holding **Back** does the same, unless you give the long press an action of its own under **[Controls](controls-and-touch.md#button-actions)**.
- **Your place is kept by paragraph as well as by page.** If a book is laid out differently the next time you open it — for example after you changed the font size from outside the book or after a firmware update re-indexed it — it opens at the paragraph you were reading rather than at a page number scaled to the new length.

---

## Reader Bars & Live Layout

### Reader Bars

Press **Confirm** (the default; can be amended individually under **Settings → Controls → Button Actions** — or on a touch screen, tap the middle of the page or the status bar, which can be amended under **Settings → Controls → Gesture actions**) for two bars over the page, which stays in view between them.

The **top bar** leaves the book (**<**), shows the book's details (a tap on its title) and adds or removes a **[bookmark](#bookmarks)** on the page (the star, filled while the page has one). On a device with a reading light (X4 Pro, LilyGo T5 S3, Murphy M3, BOOX Picco, and frontlit EEGO A4 units) a light bulb beside the star opens the light panel.

The **bottom bar** has six tabs, an icon each:

- **Navigation** (a list): **Select Chapter** opens the **[Table of Contents](#table-of-contents-chapter-selection)**, **Bookmarks** the pages you bookmarked, **Go to printed page** a page of the book's print edition (where the book numbers them), **Search** searches the book (**[below](#searching-the-book)**), and **Go Home** closes the book.
- **Progress** (a dial): how far you are in the book and in the chapter and the time you have spent in the book, with buttons for the previous chapter, **Go to %** and the next chapter. With **[KOReader Sync](transfer-and-sync.md#koreader-sync)** set up, **Pull** fetches your position from the server and **Push** sends it there. On the Murphy held sideways there is no room for them; the reader menu's **Sync** tab has both.
- **Text** (**Aa**): the font and how it is drawn. See [Text and Layout Tabs](#text-and-layout-tabs) below.
- **Layout** (lines of text between two margins): how the text stands on the page, in the same section.
- **Orientation** (a turning page): **Portrait**, **Landscape CW**, **Inverted** and **Landscape CCW**, the one you read in marked. On the X3, X4 Classic and BOOX Picco also **Auto-Rotate: On/Off**, which switches in place and takes effect when the bars close.
- **More** (three dots): opens the **[Reader Menu](#reader-menu)**.

With the keys, **Left / Right** move along a row, **Up / Down** between the rows as they lie on screen, **Confirm** chooses, and **Back** (or a tap on the page) closes the bars. Another tab's icon switches to that tab; closing a tab (its icon again, or **Back**) closes the bars as well.

| Navigation | Progress | Orientation |
| --- | --- | --- |
| <img src="../images/reader/bars-navigation.png" width="220" height="330" alt="The reader bars on an Xteink X3 over Pride and Prejudice with the Navigation tab open: Select Chapter, Bookmarks, Search and Go Home."> | <img src="../images/reader/bars-progress.png" width="220" height="330" alt="The reader bars on an Xteink X3 with the Progress tab open: Book 49%, Chapter 2 / 94, Total time, chapter jump buttons with Go to %, and KOReader Sync Pull and Push buttons."> | <img src="../images/motion/orientation-tab.png" width="220" height="330" alt="The reader bars on an Xteink X3, held upright, over a page of Pride and Prejudice. The top bar shows a back arrow, the book's title and a star. Above the bottom bar's five tab icons, the Orientation tab is open: Portrait (selected), Landscape CW, Inverted, Landscape CCW, and Auto-Rotate: On."> |

### Text and Layout Tabs

These two tabs adjust the font and how the page is laid out, with the page still in view above where the screen leaves room.

- **Text** (**Aa**): **Font** goes round the fonts, starting with the book's own (**Book's fonts**, Publisher Fonts' All Text), then the built-in and the card's. **Size**, **Line spacing**, **Word spacing**, **Letter spacing** (the settings' **[Character Spacing](settings.md#layout--spacing)**), **Weight** (how heavy the font is drawn) and **Darkness** step down and up with **-** and **+**. **Weight** is for TrueType and OpenType fonts; with another font it says "TTF/OTF only".
- **Layout**: **Margin** (left and right) steps down and up with **-** and **+**; **Paragraph gap**, **Alignment**, **Hyphens** and **Book style** (the book's own CSS) change with one tap.

**Applies to** is on both tabs and is the same on both. It says which books the tabs change, and each press goes on to the next:

- **This book**: all the values on the two tabs become this book's own. No other book changes.
- **All books**: the tabs show the global settings, and each value you change is changed there, for every book that has none of its own and none from its profile. This book drops its own values for what the tabs show and leaves its profile: its **Profile** row is then **None**.
- The name of the book's **[reading profile](#reading-profiles)**, when it has one: the tabs show the profile's values, and each value you change goes into the profile, for all its books. This book drops its own values for what the tabs show.

The tabs open on **This book** when the book has a value of its own on one of them, else on the profile, else on **All books**.

At each change the page in front of you is laid out again, starting with the same word, and everything but the row you pressed folds away so that you can see it. Go on pressing **-** and **+** there until it looks right. On a touch screen a tap anywhere in the left half of such a button counts as **-**, one in the right half as **+**. A tap on the page, or **Up** or **Down**, brings the tab and the bars back, as the line under the row says, and **Back** closes them. The page is in black and white while the bars are open, so **Darkness** shows once they close.

<img src="../images/reader/layout-tab.gif" width="266" height="430" alt="Animation on an Xteink X3 over Pride and Prejudice: Confirm opens the reader bars, Right twice goes to the Layout tab, Confirm opens its sheet. Each press on + at Size sets the page larger, from 14 to 17 pt, with only the Size and Line spacing row over it; then the line spacing goes to 130%. Up brings back all settings, and Back closes the bars.">

The rest of the chapter is laid out behind the page while you look at it, and begins again with each change. You can read on at once: the next page starts where this one ends. For the first few pages after a change the text may stop a few lines above the bottom, until the pages fall in with the rest of the chapter.

On the X3 and X4 a new **Font** waits for the bars to close, marked **Font \*** until then, and the page keeps its font meanwhile: each font is first copied into the device's memory, which takes several seconds, and this way it happens once, for the font you end on. Go on to the font you started with, and nothing changes. The new font goes to what **Applies to** shows when the bars close, so set that first and then choose the font.

On the Murphy M3 held sideways the tabs take the whole screen until you change something. A key bound to **Open reader menu** under **[Controls](controls-and-touch.md#button-actions)** still opens the menu directly.

<img src="../images/reader/bars-layout.png" width="260" height="390" alt="The reader bars' Layout (Aa) sheet on an Xteink X3 over Pride and Prejudice: controls for Font, Applies to, Size, Line spacing, Margin, Darkness, Paragraph gap, Alignment, Hyphens and Book style.">

---

## Reader Menu

Reach the Reader Menu through **More** in the reader bars (or bind **Open reader menu** to a button/gesture under **[Controls](controls-and-touch.md#button-actions)**). Its entries are grouped into four tabs. While the tab bar is selected, **Confirm** moves to the next tab, and its button hint names that tab. **Hold Up / Down** to switch tabs: each opens where you left it. On the X3, X4 and X4 Classic, a press of **Left / Right** switches tabs too. **Hold Back** to close the book as **Go Home** does; changes made in the menu are kept.

- **Navigation**:
  - **Select Chapter** ([Table of Contents](#table-of-contents-chapter-selection))
  - **Go to %** (percentage slider: **Left / Right** step 1%, **Up / Down** step 10%)
  - **Go to printed page** (shown when the EPUB includes print page numbers: a digit-by-digit picker displaying the valid range — **Left / Right** move the digit cursor, **Up / Down** step ±1, double-press **Up / Down** step ±10)
  - **Search** ([Searching the Book](#searching-the-book))
  - **Auto Turn (Seconds)** (slider from 5 to 120 seconds that starts automatic page turning; press **Confirm**, **Back**, or a key bound to **Toggle Auto Page Turn** to stop)
  - **Bookmark Page** and **Bookmarks** (once the book has one)
  - **Footnotes** (when the page has links)
  - **Dictionary**
- **Settings**: **Profile** and **Save to Profile** (see [Reading Profiles](#reading-profiles)), then per-book overrides for this book only (Embedded Style, Images, Font Family, Font Size, Publisher Fonts, Font Weight, Bionic Reading, Guide Dots, Paragraph Alignment, Line Spacing, Word Spacing, Character Spacing, Vertical Text when applicable, Text Anti-Aliasing, Hyphenation, Normalize Font Size, and Inline Footnote Previews). **Orientation** and **Text Darkness** are on this tab too, but they change the global setting. Leaving an item on **Default** follows the book's [reading profile](#reading-profiles), and where the profile does not set it, your global setting. Binding **Quick Overrides** to a button or gesture opens **Profile** and these same per-book overrides as a single compact overlay list without entering the full reader menu.
- **Sync**: **Pull**, **Push**, and **Compare** progress with KOReader Sync (see [Using sync while reading](transfer-and-sync.md#using-sync-while-reading)); on ESP32-S3 boards without an account set up yet, offers **KOReader Sync** to configure one directly.
- **Tools**: **Book info** ([Book Info Screen](home-and-library.md#book-info-screen)), **Reading stats** (reading time, pages and pace for this book), **Mark as read** (opens the [Finished Book Screen](#finished-book-screen)), **Delete Book Cache**, **Take screenshot**, **Show page as QR** (encodes the text of the current page into a QR code so you can scan it onto a phone to copy, share, or translate — shows `...` below the code if the page had to be truncated to fit; press **Back** or **Confirm** to close), and **Go Home**.

| Reader Menu — Navigation | Reader Menu — Tools |
| --- | --- |
| <img src="../images/reader/menu-navigation.png" width="220" height="330" alt="The Reader Menu Navigation tab on an Xteink X3 for Pride and Prejudice: Select Chapter, Go to %, Search, Auto Turn (Seconds), Bookmark Page and Dictionary."> | <img src="../images/reader/menu-tools.png" width="220" height="330" alt="The Reader Menu Tools tab on an Xteink X3: Book info, Reading stats, Mark as read, Delete Book Cache, Take screenshot, Show page as QR and Go Home."> |

| Go to % | Go to printed page | Show page as QR |
| --- | --- | --- |
| <img src="../images/reader/go-to-percent.png" width="200" height="300" alt="The Go to % slider screen on an Xteink X3 at 49%, with instructions Left/Right: 1% Up/Down: 10%."> | <img src="../images/reader/go-to-printed-page.png" width="200" height="300" alt="The Go to printed page screen on an Xteink X3 showing 342 with the cursor underline beneath the tens digit, Range: 1 - 342, and Up/Down: ±1 (x2: ±10) Left/Right: digit."> | <img src="../images/reader/page-qr.png" width="200" height="300" alt="The Show page as QR screen on an Xteink X3 displaying a full-screen QR code encoding the current page's text."> |

---

## Reading Profiles

A reading profile is a set of reading settings with a name, which many books can share. For example, make one for Chinese books and one for English books, each with its own font, size and line spacing. When you change a profile, all its books change. Profiles are for EPUB, TXT and Markdown books; XTC books have none.

### What a Profile Holds

- From the reader menu's **Settings** tab: **Embedded Style**, **Images**, **Font Family**, **Font Size**, **Publisher Fonts**, **Font Weight**, **Bionic Reading**, **Guide Dots**, **Paragraph Alignment**, **Line Spacing**, **Word Spacing**, **Character Spacing**, **Vertical Text**, **Text Anti-Aliasing**, **Hyphenation**, **Normalize Font Size** and **Inline Footnote Previews**.
- From the [Text and Layout tabs](#text-and-layout-tabs): also **Margin**, **Paragraph gap** and **Darkness**.

A profile holds what you set for a book, and what the book already takes from its profile. Everything else follows your global settings. **Orientation** is not part of a profile. Neither is the reader menu's **Text Darkness**, which changes the global setting: use **Darkness** on the Layout sheet.

### Which Setting Counts

1. The book's own setting.
2. Else the setting of the book's profile: the one you picked, or the [default](#defaults) for the book.
3. Else your global setting.

A profile's card font that is no longer on the card is skipped. A profile's font works like the global reading font: in a book whose script it has no letters of, an installed Noto family is drawn instead (see [Reading Fonts](languages-and-fonts.md#reading-fonts)), while a font of the book's own is not replaced.

### Making a Profile

1. Set up a book the way you like it, in the reader menu or on the Layout sheet (with **Applies to** on **This book**).
2. In the reader menu, on the **Settings** tab, choose **Save to Profile**, then **New Profile**, and type a name.

The book now uses the new profile and has no settings of its own. You can have up to 8 profiles.

### Picking a Profile for a Book

The **Profile** row is at the top of the reader menu's **Settings** tab and of **Quick Overrides**. It offers **Automatic**, **None** and your profiles. A book starts on **Automatic**, which uses the [default](#defaults) for the book and names it, as in **Automatic (Notes)**. Without a default it uses no profile. **None** always uses no profile.

You can also give a button or gesture the action **Next Profile** (see [Button Actions](controls-and-touch.md#button-actions)). Each press takes the next profile, then **None**, then starts again. A short message names it, unless the book has to be opened again to show the change. The round never comes back to **Automatic**: choose that in the **Profile** row.

When you pick a profile, the book drops its own settings for what the profile sets, and keeps the others. The font counts as one setting: **Font Family** and **Publisher Fonts** go together. Picking **None** or **Automatic** drops nothing. **Next Profile** picks each profile on its way, so after a whole round the book has lost its own value for every setting that any of the profiles sets.

### Defaults

A profile can be used for every book of one file type or one language without being picked. Go to **Settings → Reader → Reading Profiles** and choose the profile:

- **Default for File Type**: **None**, **EPUB**, **TXT** or **Markdown**.
- **Default for Language**: **None** or a language, in all its variants. **中文**, for example, is for simplified and traditional Chinese.

With both set, the profile is only for the books that match both. The list of profiles shows what each one is the default for.

Chinese, Japanese and Korean have a second line, such as **中文, right to left**. It is for those books of the language that say their pages turn right to left, as books made for vertical columns often do. So one profile can set these books in columns, with a font and a size for that, and another one can be for the rest.

An EPUB names its language. In a TXT or Markdown file the reader tells it by the characters, where a script belongs to one language, such as Chinese, Japanese, Korean, Hebrew or Hindi. A text in English, German or Russian counts as one without a language.

When more than one default matches a book, the first of these is used:

1. The one for its file type and language, right to left.
2. The one for its file type and language.
3. The one for its file type.
4. The one for its language, right to left.
5. The one for its language.

Each of these combinations has one default. When you give it to another profile, the first one is no longer a default.

Defaults apply to the books on **Automatic**. To keep one book out of them, set its **Profile** row to **None** or to another profile.

### Changing a Profile

On the [Text or Layout tab](#text-and-layout-tabs) of a book that uses it, press **Applies to** until it shows the profile's name, and change the values there. Each goes into the profile as you change it.

For the other settings, change them for the book in the reader menu. Then choose **Save to Profile**, the same profile, and **Replace**.

Either way, all books that use the profile change, except where a book has a setting of its own.

### Renaming and Deleting

Go to **Settings → Reader → Reading Profiles** and choose a profile. **Rename** gives it a new name. **Delete** asks first; the books that used it then go back to **Automatic**, and keep their own settings.

---

## Table of Contents (Chapter Selection)

Accessible by pressing **Confirm** while inside a book and selecting **Select Chapter** (from the reader bars' **Navigation** tab or the reader menu).

The list opens on the chapter you are reading. Sections are indented under their chapter, and a long title wraps onto a second line, keeping its indent; only a title too long for two lines ends in "…".

Where a book's contents have parts with chapters under them, or chapters with sections, and do not fit on one screen, the list opens folded: you see the headings, and only the part you are reading is open. A heading ends in **+** when it can be opened and in **–** when it is open. **Right** (**Expand**) opens the heading you are on and closes the one that was open before; **Left** (**Collapse**) closes it again, also from any entry inside it. On a touch screen, tap the **+** or **–**, or the **Collapse** and **Expand** boxes. A list that fits on one screen, or has no parts, is shown whole.

1. In an EPUB, TXT or Markdown book, move through the list as **[Moving Through Lists](getting-started.md#moving-through-lists)** describes: **Up / Down** step one entry, hold **Left / Right** to page (also in a folded list). XTC books still step with **Up / Down** and page with a short **Left / Right**.
2. Press **Confirm** to jump to that chapter or section. A heading can be chosen too, open or not.
3. *Alternatively, press **Back** to cancel and return to your current page.*

| A contents without parts | A contents with parts, folded |
| :---: | :---: |
| <img src="../images/reader/toc.png" width="240" height="360" alt="The Select Chapter screen on an Xteink X3 for Pride and Prejudice: long chapter titles wrapped onto two lines, the current chapter highlighted, a scrollbar on the right, and Up, Down and Back/Select/Up/Down button hints."> | <img src="../images/reader/toc-folded.png" width="240" height="360" alt="The Select Chapter screen on an Xteink X3 for War and Peace: Book One is folded and ends in a plus, Book Two is open and ends in a dash with its chapters indented below it, Chapter V is highlighted, and the key hints read Back, Select and Collapse."> |

---

## Footnotes & Link History

- **Footnotes:** A tap on a note's mark (a number, `*`, `†`), the footnote button when the page has one link, or a note picked in **Footnotes** opens the note in a sheet over the page, in the book's font: along the bottom when the mark is in the upper half of the page, along the top when it is in the lower half, and never over the line that holds the mark, so the sentence that calls the note stays in view. The sheet's title names the note and, on a page with several, where it stands among them ("Note 2 · 2 of 3"). A note longer than half the screen has pages. The page keys (on a touch screen, a tap on either half of the note) turn them, go on past a note's last page to the page's next note and back past its first page to the previous one, and close the sheet past the page's last note or before its first. **Go to note** (**Confirm**) shows the note where it stands in the book; **Back**, a tap on the page, or the button set to **Footnotes** closes the sheet, so one button opens a note and closes it again (a double press bound to **Footnotes** works through the same cycle). On a page with several links that button opens the **Footnotes** list, then the entry highlighted there, and then closes the note; in the list the other keys move the highlight, and **Back** closes the list. A long note is cut after about 4 KB, with "..." where it stops: **Go to note** shows the rest. A link that is not a note, such as a contents entry or a cross-reference, is followed as before, and so is a note whose text cannot be read.
- **Back after a link:** After you follow a link in the book, such as a footnote, **Back** first returns to the page you followed it from, step by step for the last three links. These steps are kept when the device sleeps or you close the book there.

| Mark in upper half (sheet at bottom) | Mark in lower half (sheet at top) |
| --- | --- |
| <img src="../images/footnote-popup/x3-note.png" width="240" height="360" alt="Footnote popup on an Xteink X3: the mark for Note 1 is in the upper half of the page, so the sheet opens along the bottom titled Note 1 · 1 of 3 with Back, Go to note and next-note hints."> | <img src="../images/footnote-popup/x3-top-sheet.png" width="240" height="360" alt="Footnote popup on an Xteink X3: the mark for Note * is in the lower half of the page, so the sheet opens along the top titled Note * · 3 of 3 while the sentence calling it stays in view below."> |

---

## Bookmarks

- **Bookmark a page** with the star in the reader bars' top bar, with **Bookmark Page** in the reader menu (its value reads **On** while the page has a bookmark), with a key or gesture bound to **Toggle Bookmark** under **[Controls](controls-and-touch.md#button-actions)**, or, on a touch screen, by holding the bottom of the page. The same again removes it. A bookmarked page shows a star (**\***) in its status bar. XTC books have no bookmarks.
- **This book's bookmarks:** **Bookmarks** in the reader bars' **Navigation** tab, or in the reader menu once the book has one. Each is listed by its chapter and page, or by the name you give it. **Confirm** goes to the page, **Left** renames the bookmark and **Right** deletes it.
- **Every book's bookmarks:** **Bookmarks** on the Home screen lists them all, under each book's title, by chapter and page or by name. **Confirm** opens the book at the page; renaming and deleting work as in the book.
- **A bookmark stays with its text.** In an EPUB, TXT or Markdown book, a bookmark remembers the text the page starts with. After you change the font, the size, the margins or the spacing, it moves to the page that now holds that text, a moment after the chapter is shown, and the jump from either list lands there too. A page number the Home screen's list shows is updated once you have read in that chapter.
- **Clearing a book's cache** keeps its bookmarks when you answer **Keep** (see **Clear Reading Cache** under **[System Settings](settings.md#maintenance--reading-stats)**).
- **"Some bookmarks could not be read"** means that the book's bookmark file on the SD card is damaged. The bookmarks before the damage stay. The damaged file is kept beside the new one in the book's folder under `/.crosspoint`, as `bookmarks.bin.unread`.

---

## Searching the Book

Open **Search** from the **Navigation** tab of the reader bars or from the reader menu, type what you are looking for and press **OK**. In the dictionary's word selection, holding **Confirm** on a word searches the book for that word.

- **What it matches:** upper and lower case are the same, and so are letters with and without accents (*cafe* finds *café*, *strasse* finds *Straße*), straight and curly quotes, and the kinds of dash. A line break, inline formatting or a hyphenation point inside the text do not get in the way; the end of a paragraph does. **Whole words** (the list's second row) leaves out a match inside a longer word: *the* then no longer finds *theory*.
- **Where it looks:** from the page you are on to the end of the book, then from the start back to that page. It reads the book chapter by chapter, with the progress in the list's title; **Back** stops it and keeps what it has found. It stops by itself after 1,000 matches, shown as **1000+**; the matches are kept on the card while the search is open, so even a single letter costs the reader no memory.
- **The list:** each match with the words around it, its chapter and how far into the book it lies. The first row searches again (for something else, or the same).
- **A match on the page:** choosing one opens its page with the match outlined, as are any other matches on that page. The button hints step through the matches: **Left** and **Right** go to the previous and the next one, **Confirm** (shown as the match's number, such as **3/12**) returns to the list, and **Back** ends the search and leaves you on that page. The page shows in black and white while the hints are up and gets its gray again once the search ends.
- **Back to where you were:** the page you started from is kept as after following a link, so **Back** once the search has ended returns to it.

| Search results | Match on the page |
| --- | --- |
| <img src="../images/reader/search-results.png" width="240" height="360" alt="In-book search results for pride in Pride and Prejudice on an Xteink X3: header showing 59 matches, Search and Whole words rows, and excerpts with percentage and chapter title."> | <img src="../images/reader/search-match.png" width="240" height="360" alt="A search match on the reading page on an Xteink X3: the word pride outlined in a box with bottom hints for Back, 1/59, Left and Right."> |

---

## Dictionary Lookups

Witch Reader supports offline **StarDict** dictionaries stored in `/dictionaries` on the SD card, selected under **Settings → Reader → Dictionary** (and installable directly from the web interface's **Dictionaries** page). On a touch screen, hold a word to look it up; on any device, open **Dictionary** from the reader menu's **Navigation** tab.

A word inside a definition can be looked up the same way: press **Confirm** on the definition to select it, up to 16 definitions deep. **Back** returns to the previous definition, and holding **Back** closes them all ([Looking up a word in a definition](../dictionary.md#looking-up-a-word-in-a-definition)).

For installation, word selection (including RTL, vertical CJK and multi-script definitions), and troubleshooting, see the dedicated **[Dictionary Guide](../dictionary.md)** and **[Multi-Script Dictionary Page, Keyboards & Search](languages-and-fonts.md#multi-script-dictionary-page-keyboards--search)**.

---

## Finished Book Screen

Turning past the last page of a book — or choosing **Mark as read** in the reader menu's **Tools** tab or in the Library's options menu — opens the **Book finished!** screen:

- **Next book to read:** When another book follows in the same series (or next in the folder), its cover, title and author are shown at the top, with an **Open** row to start it straight away. For a book of a series every book in the folder is looked at, so in a large folder this can take a while: **Searching...** stands there until then, and the other rows and **Back** work meanwhile.
- **Go back to Home:** Closes the book and returns to the Home screen (**Back** does the same).
- **Find more by this author:** When an OPDS server is configured and the book names an author, opens your OPDS catalog searching for that author.
- **Remembered toggles** (applied when you choose one of the actions above, and saved for the next book you finish):
  - **Move finished book to /COMPLETED:** Moves the finished book (along with its sidecar cover and `.opf` file) into `/COMPLETED` on the SD card.
  - **Forget book:** Removes the book from **Recent** on Home and in the Library (the file stays on the card).
  - **Sync progress to KOReader:** Pushes 100% completion to your KOReader sync server before leaving (shown when KOReader Sync is configured).

<img src="../images/reader/finished-book.png" width="240" height="360" alt="The Book finished! screen on an Xteink X3 showing Next book to read (The Odyssey by Homer with cover), Go back to Home, Open next book, Find more by this author (OPDS Search), and toggles for Move finished book to /COMPLETED, Forget book, and Sync progress to KOReader.">

---

## Text Files

A `.txt` file reads as an EPUB does: with chapters, your reader font, justified lines, the layout sheet, search, bookmarks and the dictionary. The first time you open it, the reader looks through the whole file for its chapters.

- **Chapters** come from the lines that look like a chapter's heading: "Chapter 12", "第十二章", "제12장", "Prologue", "楔子" and the like. A file without any is one chapter, under its own name.
- **Paragraphs:** a line is a paragraph, unless the lines are all about the same length, as in Project Gutenberg's files. Those are joined again.
- **Title and author:** the file name, or an `.opf` file beside it (see **[Home & Library](home-and-library.md)**).
- **UTF-8 only.** A file in another encoding, as older Chinese, Japanese and Korean files often are, is not opened. The web interface converts it: see [Text files in other encodings](../webserver.md#text-files-in-other-encodings).
- **KOReader sync** is not available for text files.
- **After an update** from a version that read text files page by page, your place and your bookmarks are kept. A size set for text files alone is not: they use the reader font now.

## Protected Books

Books borrowed or bought with **Adobe DRM** (most library loans, such as Onleihe or Libby, and shops' "Adobe DRM" titles) open once their key is on the reader. Books with only a watermark need nothing: copy them on like any EPUB.

- The key comes from the community plugin **Protected Content** in the web interface (see [Plugins](../webserver.md#11-plugins)). Sign in with your Adobe ID, upload the `.acsm` file the library or shop gives you, and fetch the book. The plugin puts the book beside its key (`Book.epub.key`) and its licence (`Book.epub.rights`). The plugin has been tried against a test Adobe service, not yet with a real account.
- The key belongs to this reader: the same card does not open the book in another reader.
- A loan stops opening when it ends. A reader that has not had the date since it was reset asks for one Wi-Fi connection before it opens a loan.
- Setting the clock back does not reopen an ended loan: the reader remembers the latest date it had from the internet or its clock chip. A date a browser gives it in hotspot mode is used only while it is set and is not remembered, so a computer with the wrong year cannot end your loans for good; if one did on an older firmware, the next Wi-Fi connection puts it right.
- When a protected book does not open, the reader says why (no key, another reader's key, the loan has ended, no date, a book it cannot read) and goes back.
- Moving or deleting the book on the reader moves or deletes its key and licence with it. Moving or renaming it in the web File Manager, over WebDAV or with the serial transfer takes them along too; a move over USB does not, so move `Book.epub.key` and `Book.epub.rights` with the book there.
- What the reader keeps of a protected book on the card (its laid-out pages, pictures and fonts) is enciphered with a key that belongs to this reader: copied off the card, it cannot be read. A protected book first opened by an older firmware has that cache made again the next time you open it or see it on Home; where you were, your bookmarks and the book's own settings stay.
- Library loans protected with **Readium LCP** do not open yet (see [Browsing a Catalog](transfer-and-sync.md#browsing-a-catalog)).

---

[← Previous: Home Screen, Library, Sleep & Weather](home-and-library.md) · [User Guide](../../USER_GUIDE.md) · [Next: Buttons, Touch, Remotes & Reading Light →](controls-and-touch.md)
