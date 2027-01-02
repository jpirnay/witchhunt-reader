[← User Guide](../../USER_GUIDE.md) · [Getting Started](getting-started.md) | **Home & Library** | [Reading](reading.md) | [Controls & Touch](controls-and-touch.md) | [Transfer & Sync](transfer-and-sync.md) | [Languages & Fonts](languages-and-fonts.md) | [Settings](settings.md) | [Troubleshooting](troubleshooting-and-limitations.md)

# Home Screen, Library, Sleep & Weather

This guide covers the screens outside a book: customising your Home screen, browsing and organising books in the Library, checking Book Info, configuring Sleep screens, and viewing the Weather forecast.

## On this page

- [Home Screen](#home-screen)
  - [Options for a Book](#options-for-a-book)
  - [Themes & Lyra Tiles Layouts](#themes--lyra-tiles-layouts)
  - [Building a Custom Layout](#building-a-custom-layout)
  - [Pictures on Home](#pictures-on-home)
  - [Choosing What Appears on Home](#choosing-what-appears-on-home)
  - [Correcting a Book's Title or Author](#correcting-a-books-title-or-author)
- [Library Screen](#library-screen)
  - [Books Tab](#books-tab)
  - [Book View (Filenames, Details, Covers)](#book-view-filenames-details-covers)
  - [Sorting](#sorting)
  - [Organising Files](#organising-files)
  - [Searching for Books](#searching-for-books)
  - [Large Folders](#large-folders)
  - [Recent, New and Authors Tabs](#recent-new-and-authors-tabs)
- [Book Info Screen](#book-info-screen)
- [Sleep Screen](#sleep-screen)
  - [Sleep Screen Modes](#sleep-screen-modes)
  - [Cover Settings](#cover-settings)
  - [Custom Images](#custom-images)
- [Weather Screen](#weather-screen)

---

## Home Screen

The Home screen is the main entry point to the firmware. It shows the most recently read book as a cover thumbnail and provides navigation to **[Reading Mode](reading.md)**, the **[Library](#library-screen)**, **Reading Stats**, the **[File Transfer](transfer-and-sync.md)** screen, and **[Settings](settings.md)**. Bookmarks and a weather panel appear as well once they have something to show.

What Home looks like is up to the **UI Theme** (**Settings → Display**). Here is each theme on an EEGO Reader A4 held upright (Lyra Carousel on a BOOX Picco); other boards lay Home out for their own screen.

| Lyra Tiles | Lyra Carousel | Lyra | Classic |
| --- | --- | --- | --- |
| <img src="../images/home/tiles-reader.png" width="180" height="250" alt="Lyra Tiles: a card at the top with the cover of Pride and Prejudice, its title, author, reading history and progress bar; under it big tiles for Library, Reading Stats and File Transfer, then More and Settings."> | <img src="../images/home/lyra-carousel.png" width="180" height="300" alt="Lyra Carousel: the cover of Frankenstein large in the middle with the covers of the next books at its sides, the author, title and reading history under it, and a row of icons for Library, Reading Stats, File Transfer, Weather and Settings."> | <img src="../images/home/lyra.png" width="180" height="250" alt="Lyra: a highlighted card with the cover, title, author, progress and reading history of Pride and Prejudice, and under it a list with icons: Library, Reading Stats, File Transfer, Weather, Settings."> | <img src="../images/home/classic.png" width="180" height="250" alt="Classic: the cover of Pride and Prejudice with its title, author, reading history and Continue Reading over it, and under it framed buttons for Library, Reading Stats, File Transfer, Weather and Settings."> |

Under each book's cover is a line of its reading history, such as *Read 3h 18m over 5 days - last 6m ago*. It counts the days you opened the book on, not the number of times you opened it. Each theme shows as much of it as it has room for: where the full line would not fit, as on the X3's Lyra Carousel or at the Large UI font size, a short form such as *3h 18m · 5d* sits in the cover's badge instead. The day count is left out until the device's clock has been set.

### Options for a Book

On a touch screen, hold a book on Home to open its options menu, in every theme and layout that shows books: the card, the covers of Lyra Carousel, at its sides too, and the **Also reading** row. A tap still opens the book.

The menu has what the Library's [Recent](#recent-new-and-authors-tabs) tab offers for a book: **Open**, **Fetch Progress & Open** (an EPUB, when KOReader sync is set up), **Mark as read**, **Info** and **Delete Book Cache** (not for TXT and Markdown), **Remove from recents**, which takes the book off Home and off the Recent tab but not off the card, and **Go to folder**, which opens the Library in the folder the book is in. Home then shows the change at once, with the next of your recent books in the place of one you removed. **Back** closes the menu and leaves Home as it was.

Without a touch screen, the options menu of the Library's Recent tab does the same.

### Themes & Lyra Tiles Layouts

**Lyra Tiles** (the theme a new reader starts with): the book you read last fills a card at the top of the screen: its cover, title, author, series, reading history, and its progress as a percentage, the time left at your pace and a bar. Tap the card, or press **Confirm** while it is selected, to go on reading. On a touch screen, swipe left across the Home screen to bring the next of your recent books onto the card, or right for the previous one. Where the screen has room for it beside a full set of tiles, as on the LilyGo T5 S3 held upright, an **Also reading** row under the card shows the three books after it. Under the card are four big tiles, each with a large icon and its name: Library, Reading Stats, File Transfer and Bookmarks (Bookmarks once you have one; until then File Transfer takes its row). **More**, beside **Settings** in the row along the bottom, holds every place the tiles do not show. In Lyra Tiles the **Home screen** switches below do not apply: the tiles are part of the layout. Held sideways, the card takes the left half of the screen and the tiles the right.

**Lyra Tiles layouts:** **Settings → Display → Home screen → Layout** picks one of three ready-made layouts, or **Custom**, a layout of your own saved as `/.crosspoint/home.json` ([the file](../home-layout.md)). **Reader** is the one above. **Dashboard** shows the book card, a clock beside a picture, and the week's reading beside a Library tile: the time read each day since the first day of the week (**First Day of Week** under **Clock Settings** in [System](settings.md#system)), the books finished and in progress, and your streak; choose it to open Reading Stats. **Gallery** puts a picture across the top, over a smaller book card and two tiles. Where a screen cannot hold every row with the book card at a readable size, rows are left out from the bottom, so the Murphy M3 shows Dashboard without the week's reading. The clock shows the time once the device knows it (on the X4, after a time sync), whether **Use Clock** is on or off: it moves every minute while you use the device, and every ten minutes once Home has been left alone for ten. Choose it to open Reading Stats. Left on Home past midnight, the week's reading and the calendar move to the new day.

| Reader | Dashboard | Gallery |
| --- | --- | --- |
| <img src="../images/home/tiles-reader.png" width="180" height="250" alt="Lyra Tiles, Reader layout: the book card at the top, then tiles for Library, Reading Stats and File Transfer, then More and Settings."> | <img src="../images/home/tiles-dashboard.png" width="180" height="250" alt="Lyra Tiles, Dashboard layout: the book card, then a framed clock showing 16:06 and Thu 24 Dec 2026 beside a mountain photograph from the /home folder, then this week's reading time and streak beside a Library tile, then More and Settings."> | <img src="../images/home/tiles-gallery.png" width="180" height="250" alt="Lyra Tiles, Gallery layout: a mountain photograph across the top, under it a smaller book card, then Library and File Transfer tiles, then More and Settings."> |

### Building a Custom Layout

The web interface's **Home Screen** page builds the **Custom** layout, with a preview of Home as this reader lays it out. The [Web Interface Guide](../webserver.md#7-home-screen) walks through it; in short:

1. Start **[File Transfer](transfer-and-sync.md)**, open the address the reader shows in a browser, and choose **Home Screen**.
2. **Start from** this reader's layout or a ready-made one, then add, remove and reorder up to six rows. Each row holds one widget across the screen or two side by side: the book card, Also reading, a shortcut to one place (Library, Recent books, Reading Stats, Bookmarks, File Transfer or Weather), the clock, the calendar, this week, the weather or a picture.
3. For a picture, take one from **/home**, **Upload a picture…** from your computer, or choose **From the web…**: a random photo, a month calendar with your country's public holidays, the Sun or the Earth now, a note, a QR code, or an address of your own. A picture that changes is fetched again each time the reader goes to sleep, so going to sleep then takes a few seconds longer. A note or a QR code is made once, when you save; what you type for one goes to the service that draws it, so never put a password in one.
4. **Save and use on the reader** saves the layout and switches Home to Lyra Tiles with Layout **Custom**. Home shows it when you leave File Transfer.

<img src="../images/home/tiles-custom-web.png" width="180" height="250" align="right" alt="A Custom layout: a compact book card for Pride and Prejudice; under it a month calendar for December 2026 with the 24th circled and the holidays marked; under that a framed clock beside a picture of the Earth seen from space; then More and Settings.">

For example, this layout has a compact book card, then two pictures from the web: a month calendar with the United Kingdom's public holidays (**From the web… → Month calendar**), and the Earth as a weather satellite sees it now (**The Earth now (NOAA GOES-19)**), beside the clock. Each picture that changes gets a small plugin, which the page installs as it saves: **Home screen picture 1** (and **Home screen picture 2**, up to two pictures per layout). You will find them on the web interface's **Plugins** page. They fetch the picture again each time the reader goes to sleep (or, if you choose so for the picture, after you close a book), so the calendar turns to the new day and the Earth shows the latest image. The page also fetches each picture once as it saves, so Home shows them at once. Away from your Wi-Fi network, a sleep gives up on it after a few seconds, and the picture is fetched the next time the reader is online. After 3 such sleeps in a row the reader tells you once, naming the network, and sleeps try less often until the reader is online again.
<br clear="right">

### Pictures on Home

The layouts with a picture take one from the folder **/home** on the SD card, a different one each time the device starts. JPEG and PNG pictures are cut to the picture's place and converted to black and white once, the first time Home shows them (it says **Loading** meanwhile), and kept in `/.crosspoint/home`; a BMP is drawn as it is, so make one at the size of its place. Until the folder holds a picture, the place says where to put one. On a device with a key for each direction, such as the X3 and X4, **Up** and **Down** move between the rows and **Left** and **Right** along a row; on the card, **Left** and **Right** bring the previous or next recent book. Elsewhere **Up** and **Down** step through everything in turn.

### Choosing What Appears on Home

**Settings → Display → Home screen** has one switch each for Library, Reading stats, Bookmarks, File transfer and Weather. Everything is on by default. Anything you switch off moves behind **More**, a row above Settings, so it is still one step away. Lyra Tiles does not use these switches: its tiles are part of its layout, and More holds the rest (see above). More only appears when something has been moved there. Settings itself cannot be switched off, because it is where you undo the choice.

### Correcting a Book's Title or Author

A metadata file next to a book with the same name (`Some Book.opf` beside `Some Book.epub`) takes precedence over the details inside the book. It works for every format the reader opens: EPUB, XTC, and TXT and Markdown, which have no details of their own. The **Details** button beside a book in the web interface's File Manager writes one for you, including the name the author is sorted under in the Library's **Authors** tab (**Sort author as**). When that file is added, changed or removed, over USB or from the web interface, the Library's Details and Covers views show the new details without the book having to be opened first, and so does the Home screen, for a book in its recent list. See also [Sidecar Files](../sidecar-files.md).

---

## Library Screen

The Library is where your books are. A row of tabs under the header switches between four lists of them:

- **Books**: your folders and the books in them, as they are on the card.
- **Recent**: the books you opened last.
- **New**: the ten books added to the card most recently.
- **Authors**: everyone who wrote a book on the card; open one to see their books.

Hold **Up** or **Down** to go to the previous or next tab (their button hints read **Up / Tab** and **Down / Tab**), or tap a tab on a touch screen. While the Library is open each tab keeps your place in it, and the Library opens on the tab you left it on. **Back** at the top of a tab returns to the Home screen. The header names the folder you are in, or the author you opened, and otherwise reads **Library**.

### Books Tab

The Books tab is a full-featured browser for your books and the folders they are in. A folder with no book anywhere in it is not listed, so folders left behind by a sync or holding only covers do not get in the way; **All Files** still shows them, and so does the folder picker of **Move to folder**. A folder made with **New Folder** here opens straight away. It lists the books the reader can open (EPUB, XTC/XTCH, TXT and Markdown) and nothing else: a cover image or `.opf` file saved beside a book (see [sidecar files](../sidecar-files.md)) is not listed on its own, so a book downloaded from an OPDS catalogue shows up once. Images and every other file are in **Settings → System → Tools → All Files**.

- **Navigate List:** **Up** and **Down** move the selection one row; tap either twice quickly to jump a screenful. In a folder longer than one screen, **Left** and **Right** page back and forward a screenful at a time (their hints read **« Page** and **» / Options**). The Covers view moves differently; see [Book View](#book-view-filenames-details-covers).
- **Open Selection:** Press **Confirm** to open a folder or read a selected book. If KOReader sync is set up, a long **Confirm** on an EPUB fetches your progress from the server before the book opens.
- **Options menu:** Hold **Right** (the page-forward button) to open the menu for the selected item. On a touch screen, a long touch on a row or cover opens the menu for that item. In a folder short enough to fit on one screen, a short press of Right opens it too. On a device without a Confirm key, such as the X4 Pro, **Confirm** opens the menu instead, and a tap on a row opens the item. The button hints always show which button does what.
  - The menu starts with the display options: **Sort By**, **Sort Direction**, **Show Hidden Files**, **Show File Extensions** and **Book view**.
  - For a book: **Open**, **Fetch Progress & Open** (an EPUB, when KOReader sync is set up), **Mark as read**, **Info** and **Delete Book Cache** (not for TXT and Markdown), **Remove**, **Move to folder**, **New Folder**, **Search** and **Search all folders**.
  - For a folder: **Open**, the display options, **Search**, **Search all folders**, **New Folder** and **Remove**, which deletes the folder and everything in it.

### Book View (Filenames, Details, Covers)

**Book view** in the options menu switches how books are shown:

- **Filenames** (the default) lists each book by its filename.
- **Details** shows each EPUB's title from its metadata, with the author and series underneath (for example "Thomas Mann · Werke #3"), and how far you have read on the right: a percentage, or **Finished**. An `.opf` metadata file beside the book overrides what is inside the book, as everywhere else. An XTC book shows the title and author from the XTC file. TXT and Markdown books carry no metadata of their own, so they keep their filename unless an `.opf` file beside them names them (the web interface's **Details** button writes one for any book).
- **Covers** shows the folder as a grid of covers, with the title and author under each. Each cover is shown whole, scaled to fit, never cropped. A finished book has a black band across the bottom of its cover with a tick and **Finished** (on a cover too small for the word, the tick alone), and one you are reading a bar in the same place. A folder appears as a folder the size of a cover, with the number of books in it and in all the folders below it (up to "999+"; "..." while they are being counted). The grid holds as many covers as the screen has room for: two rows of two on the X3 and X4, three of three on the LilyGo T5S3. **Up**/**Down** move a row and **Left**/**Right** one cover, wrapping round at the ends, and the page follows the selection. On a touch screen a tap selects a cover, a second tap opens it, and a swipe turns the page. Hold **Right** for the options menu: its hint reads **Right / Options**.
  - A book whose cover has not been made yet shows a card with its title at first. The covers of the page on screen are then made one at a time, and each appears as soon as it is ready. Pressing a button pauses this, so the screen stays responsive. A large cover can take several seconds. A cover is made once and kept, and the other tabs and the "book finished" screen use the same ones. A book with no cover at all keeps its title card; if making a cover fails, it is tried again the next time you open the folder.

The first time a folder shows a book whose details have not been read yet, its row or card shows the filename for a moment while the book is read: every EPUB and XTC, and a TXT or Markdown book with an `.opf` file beside it. After a firmware update that changes what is kept, this happens once more for each book. The screen then redraws once with the details, and after that they come up at once. Sorting and **Search** still go by filename, and **Search all folders** lists its results by filename in every view.

| Filenames | Details | Covers |
| --- | --- | --- |
| <img src="../images/library/view-filenames.png" width="220" height="330" alt="Library Books tab in Filenames view on an Xteink X3: tabs for Books, Recent, New and Authors above a folder [Illustrated] and three EPUB filenames."> | <img src="../images/library/view-details.png" width="220" height="330" alt="Library Books tab in Details view on an Xteink X3: the same folder showing each book's title with its author underneath, Pride and Prejudice by Jane Austen selected."> | <img src="../images/library/view-covers.png" width="220" height="330" alt="Library Books tab in Covers view on an Xteink X3: a 2 by 2 grid with a folder card for Illustrated showing 1 book, and covers for Pride and Prejudice, The Odyssey and Anne of Green Gables."> |

### Sorting

Files and folders can be sorted by **name**, **date**, **size**, or **type**, in either ascending or descending order. The sort order is set from the options menu.

### Organising Files

- **New Folder** makes a folder inside the one you are browsing. A name the SD card cannot hold is corrected rather than refused.
- **Move to folder** opens a folder picker that shows folders only. Browse to where the file should go: the move puts it in the folder you are *browsing*, which the header names in full, not in the row under the highlight. Press **Right** (the page-forward button; labelled **Move**) to move it there, or **Left** (the page-back button; labelled **New**) to make a new folder first. **Back** cancels.
- A move is instant whatever the size of the file, because nothing is copied. It never overwrites anything: if a file of the same name is already there, or the file is already in that folder, the move is refused and the reason shown.
- A book's cover image and `.opf` file go with it when you move or remove the book here, since this screen does not list them. In **All Files** each file is moved or removed on its own.
- **Remove** on a folder deletes it and everything in it. It sits last in the menu because it cannot be undone.

### Searching for Books

Open the options menu on the **Books** tab (hold **Right**, or long-press a row on a touch screen) and choose **Search** or **Search all folders**, type a part of the title, of an author's name, of the series or of the filename, and press **OK**:

- **Search** narrows the folder you are currently in to the books that match. The search text is shown in the header.
- **Search all folders** searches the current folder and every subfolder below it. Books found by their title, author or series come first, each with its title, its author and where it is (for example `Pride and Prejudice · Jane Austen · classics/pg1342`), then those found by their filename, with their path (`Wonderland/alice-illustrated`). Selecting a match opens it where it lives, and **Go to folder** in its options menu opens the folder that holds it with the book selected.
- In a title, an author's name and a series, neither case nor accents matter (`bronte` finds Brontë), and several words may be anywhere in them, in any order: `pratchett guards` finds *Guards! Guards!* by Terry Pratchett. A filename has to contain what you typed as you typed it, in either case.
- Titles, authors and series come from the index that the [New and Authors](#recent-new-and-authors-tabs) tabs use. When it is not up to date, a search brings it up to date while the results show: the header says **Indexing**, and books are added to the list as they are read. On a large card the first time takes several minutes. You can open a book meanwhile; the next search goes on from there.
- Every match is listed, however many there are. **Search all folders** looks into every folder, which takes up to half a minute on a card with a few thousand books: press **Back** to stop it and see what it has found so far.
- A number with a plus sign in the header (`64+`) means that there may be more than is listed: the search was stopped, the SD card is full, a folder on it could not be read to its end, a folder lies more than eight levels down, or the card holds more than the 2,000 books the index takes.
- **Back** ends a search; so does changing folder. **Clear search** in the folder's options menu does the same.
- Filenames are looked up on the card itself, so a book copied over USB a moment ago is found by its filename at once. **Show Hidden Files** applies to search as it does to browsing.
- Looking for words *inside* an open EPUB instead? See **[Searching the Book](reading.md#searching-the-book)**.

| Options menu (`Search` / `Search all folders`) | `Search all folders` results |
| --- | --- |
| <img src="../images/library/options-search.png" width="240" height="360" alt="The Library options menu on an Xteink X3 showing File Visibility toggles and Utilities actions including Mark as read, Info, Move to folder, New Folder, Search and Search all folders."> | <img src="../images/library/search-all-folders.png" width="240" height="360" alt="Search all folders results for austen in Classics on an Xteink X3: Pride and Prejudice · Jane Austen · pg1342, found by its author, above Austen, Jane - Persuasion, found by its filename."> |

### Large Folders

Folders with many entries are handled via an SD-card-backed index so memory use stays bounded regardless of folder size.

### Recent, New and Authors Tabs

The other three tabs list books from wherever they are on the card, with the same three views as the Books tab: **Covers**, **Details** and **Filenames**, chosen in the options menu under **Book view**. Each tab remembers its own choice. The keys are the Books tab's too: in Covers, **Up**/**Down** move a row and **Left**/**Right** one book, wrapping round at the ends; hold **Right** for the options menu. Selecting a book opens it at the last read position, and if KOReader sync is set up, a long **Confirm** on an EPUB fetches your progress first. Closing the book brings you back to the tab, and the row, you opened it from. Recent and New start in Covers, Authors in Details.

- **Recent** lists the last 100 books you opened, newest first. **Remove from recents** in its options menu takes a book off the list; it stays on the card.
- **New** lists the ten books added to the card most recently, newest first. A book only moved to another folder does not count as new.
- **Authors** lists the authors of the books on the card surname first, as "Pratchett, Terry", each with the number of books by them. Open an author to see their books, by series and then title, under the author's name as the books spell it; **Back** returns to the authors. An author whose name one book writes "Terry Pratchett" and another "Pratchett, Terry" is listed once. A book that names no author is under **Unknown author**.

New and Authors come from an index of the books on the card, kept on the card in `/.crosspoint/library/`. It is kept from one session to the next, and brought up to date when you open either tab after the card has changed: a book added or removed on the device, through the web interface, Calibre or an OPDS catalogue, or over USB. Books copied onto the card in a computer's card reader are noticed when the Books tab shows one of them or a new folder they are in, also when they keep their old file date. A book removed or moved on a computer may stay in Authors: **Refresh library** in the options menu of New or Authors picks up anything that was missed. While the index is brought up to date the header shows **Indexing**, the tab keeps showing what it had, and the lists fill in as it goes. A book that has never been opened has to be read once for its author, so the first time takes a while on a large card; books not read yet are under **Not yet indexed** until then. The author is the one an `.opf` metadata file beside the book names, if there is one, and that file's sort name ("file-as", such as "Pratchett, Terry") is how the author is listed. Without one, the last word of the name comes first. Up to 2,000 books are indexed. On a card with more, New and Authors show `2000+` in the header and leave the rest out; the Books tab lists every book.

The reader's own files are not books: New, Authors and Recent leave them out, and the screen at the end of a book never suggests one as the next. These are everything in the card's `fonts`, `dictionaries`, `plugins`, `sleep` and `screenshots` folders at the top of the card (`.fonts`, `.dictionaries`, `.plugins` and `.sleep` too), such as a font's `OFL.txt` or a dictionary's `README.txt`, and the crash report, `/crash_report.txt`. The Books tab and **All Files** still list them, so the crash report can be opened where it is.

The options menu on these tabs has what you can do with the selected book: open it, mark it as read, show its details, delete its cache, **Remove** (Recent: **Remove from recents**), and **Go to folder**, which opens the Books tab in the folder the book is in, with the book selected. On New and Authors it also has **Refresh library**, which builds the index again and reads every author anew. Its display options are **Show File Extensions** and **Book view**: sorting, hidden files and searching are on the Books tab only.

---

## Book Info Screen

The Book Info screen shows full metadata for a book: cover image, title, author, description, and reading statistics. Open it with **Info** in the Library's options menu, or from the reader menu while reading.

A description that does not fit below the cover ends in `…` there. Press **Next**, or tap the screen on a touch reader, to read it from its start on a page of its own, with just the title and the author above it. **Next** and **Prev** turn its pages (so do taps on the right and left half of the screen), and **Prev** on the first one goes back to the cover.

<img src="../images/library/book-info.png" width="240" height="360" alt="The Book Info screen on an Xteink X3 for Pride and Prejudice by Jane Austen: the cover on the left beside the title, author, file size, reading progress, total time and last read date.">

---

## Sleep Screen

The **Sleep Screen** setting (**Settings → Display → Sleep Screen**) controls what is displayed when the device goes to sleep.

### Sleep Screen Modes

| Mode | Behavior |
| --- | --- |
| **Dark** (default) | The Witch Reader logo on a dark background. |
| **Light** | The Witch Reader logo on a white background. |
| **Custom** | A custom image from the SD card (see below). Falls back to **Dark** if no custom image is found. |
| **Cover** | The cover of the currently open book. Falls back to **Dark** if no book is open. |
| **Cover + Custom** | The cover of the currently open book. Falls back to **Custom** behavior if no book is open. |
| **Page Overlay** | A transparent PNG composited over the current reader page — book content shows through the alpha channel. |
| **Quick Resume** | A minimal screen; waking the device returns to reading immediately. |
| **None** | A blank screen. |

The **Sleep Image Selection** setting controls whether custom images are chosen **randomly** or **sequentially**.

When the device goes to sleep from a book, **Sleep Screen Info Overlay** can add a band along the bottom of the sleep image with the book's title, author and progress (chapter, page and percentage, counted as the status bar counted them when you closed the book), in **White**, **Gray** or **Black** (or **Off** by default).

### Cover Settings

When using **Cover** or **Cover + Custom**, two additional settings apply:

- **Sleep Screen Cover Mode**: **Fit** (default — scale to fit, white borders) or **Crop** (scale and crop to fill the screen).
- **Sleep Screen Cover Filter**:
  - **None** (default) — Grayscale
  - **Contrast** — Black & white: grays become a pattern of black and white dots, the darkest shades solid black and the lightest solid white
  - **Inverted** — The same black & white picture, inverted
  - **Adaptive** — Stretches the picture between its own darkest and lightest points
  - **Equalize** — Spreads the tones by how much of the picture carries them; stronger than Adaptive, and the better choice for a mostly dark cover with a small bright title

### Custom Images

To use custom sleep images, set the sleep screen mode to **Custom** or **Cover + Custom**, then place images on the SD card:

- **Multiple Images (recommended):** Create a `.sleep` directory in the root of the SD card and place any number of `.bmp` or `.png` images inside. (A directory named `sleep` is also accepted as a fallback.)
- **Single Image:** Place a file named `sleep.bmp` or `sleep.png` in the root directory. While it is there, it is shown instead of the images in the `.sleep`/`sleep` directory.
- **Weather forecast:** Each time the **[Weather](#weather-screen)** screen fetches a forecast, it saves the screen, without its button hints, as `sleep/weather.bmp`, so it joins the custom images. It shows sideways, as the Weather screen does. Deleting the file only lasts until the next fetch.
- **From a plugin:** A community plugin such as **Month Wallpaper** fetches a new `sleep.bmp` each time the reader goes to sleep, joining your last Wi-Fi network, or another saved one in range, for it (not under 20 % battery). Sleep then takes as long as the download. On the X3 and X4 the reader shows the sleep screen first, restarts twice while it fetches, and shows the new picture after; a book's cover stays as it is. The reader looks asleep meanwhile: **Power**, pressed as you would to wake it, wakes it as from sleep, and the fetch waits for the next time. The press stops a download under way; only while the reader is still finding the server or connecting to it does the wake wait for that to end. See [Plugins](../webserver.md#11-plugins).

A BMP image is placed by **Sleep Screen Cover Mode** as a cover is. **Fit** shows it whole, centred, scaled down if it is larger than the screen. **Crop** fills the screen with an image that is larger than it both ways. An image larger than the screen one way and smaller the other (an X4-sized picture on the X3) is cut only where it runs over the edge and centred the other way, since images are never scaled up. A PNG image is always placed as with **Fit**.

If the picked image cannot be shown, for example a damaged PNG, the next one in the folder is tried, up to three in all, before the default sleep screen is shown.

> [!TIP]
> For best results:
> - Use PNG (with alpha channel for Page Overlay mode) or uncompressed BMP files with 24-bit color depth.
> - Use your device's screen resolution, held upright: 480×800 on the X4, X4 Pro, X4 Classic and BOOX Picco, 528×792 on the X3, 540×960 on the LilyGo T5 S3, 240×416 on the Murphy M3, 552×768 on the EEGO A4.

---

## Weather Screen

<img src="../images/weather/weather-screen.png" width="560" height="373" alt="The Weather screen on an Xteink X3, held sideways. Top left: a cloud icon, 18 °C in large digits and Feels like 18°. Top right: Lisbon, Portugal, the date, and five days, each with a rain icon and its high and low. Bottom left: sunrise 07:18, sunset 17:23, wind 12 km/h SW, humidity 84 %, UV index 1 and precipitation 1.8 mm. Bottom right: a graph of the next 24 hours, the temperature as a line over bars for the chance of rain, with Monday marked at midnight. Updated 10:51 in the bottom corner, and the button hints down the left edge.">

**Weather** on the Home screen (or under **More**, if you moved it there) shows the forecast from [Open-Meteo](https://open-meteo.com) for the place set in **Settings → System → [Weather Settings](settings.md#tools)**. The screen is held sideways:

- **Now**: the current weather's icon, the temperature, and what it feels like.
- **The days ahead**: the place and the date, then one column per day with its icon and its high and low. Three days by default; `forecastDays` in `/.crosspoint/weather_settings.json` takes 1 to 5.
- **Today**: sunrise, sunset, wind speed and direction, humidity, UV index, and the day's precipitation.
- **The next 24 hours**: the temperature as a line (scale on the left) over the chance of rain as bars (0–100 %, scale on the right). A line marks midnight.
- **Updated**: when the forecast was fetched. Every time on this screen is the place's own, so it differs from the device's clock when the place is in another time zone.

**Back** returns to Home, **Confirm** opens Weather Settings, and **Left** or **Right** fetches a new forecast. With no place set the screen says **No location set for weather**, and **Confirm** opens Weather Settings to pick one.

The screen opens on the last forecast fetched. It connects to WiFi for a new one when that forecast is 30 minutes old or more, or when the device cannot be sure of its age: that takes the time from a clock chip, or from the network since the device last started (waking from sleep is a start). The Xteink X4 has no clock chip, so after a sleep or a restart it fetches every time. If no new forecast can be fetched, the last one stays, and the bottom line says why.

Each fetch also saves the screen as a [custom sleep image](#custom-images), `sleep/weather.bmp`.

---

[← Previous: Getting Started & Devices](getting-started.md) · [User Guide](../../USER_GUIDE.md) · [Next: Reading Books →](reading.md)
