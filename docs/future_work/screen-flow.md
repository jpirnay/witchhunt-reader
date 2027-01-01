# Screen flow

Status: open items as of 2026-12-26.

## A screen that goes back by itself after its message

**Open.** "Font installed!", "Font installation failed" and other screens that end on a message wait for Back.

**Why it matters.** The maintainer wants a timed return shared by every such screen: one mechanism, not one per screen.

**Where.** `FontDownloadActivity` (the COMPLETE and ERROR states) and the other message-only states. Find them with
`grep -rn "STR_.*_DONE\|COMPLETE" src`.

**Next step.** A design that lists the screens first.

## The reader bars: a layout change still waits

The reader bars and their live Layout sheet shipped (#747-#764); what they do and why is in
[../design/reader-bars.md](../design/reader-bars.md). A change shows on the page alone, laid out from its place in the
chapter, and the chapter follows behind it: [../design/layout-preview.md](../design/layout-preview.md).

**Open.**
- **A turn to a page that starts with a picture, a rule or a table** within seconds of the last change waits for the
  chapter's new layout to reach it, and may repeat some of the page before: only pages that start with text are laid out
  alone after one another (`PagePreview::endsAtText`).
- **A Font step on the X4 Pro takes 4 to 15 s, by family,** live under the bars (the PSRAM boards do not defer the font,
  `HalCapabilities::defersLiveFontChange()`). Where that time goes is not measured.
- **The X4 has not run the live bars** on a device.
- **Darkness does not show** on the black and white page under the bars, only once they close.
- **A size picked by eye.** Proposed beside the folding sheet and left for later: a tap on the Size number opens a
  screen of the same sentence in every size the font offers, and a tap on one takes it.

**Next step (proposed).** Profile a Font step on the X4 Pro, as the size changes were profiled for #751.

## The reader bars can show the next page's number over the page before

Planned for: 2.61. The bars are painted over the page on the panel and name the page the reader is on. When they are
opened right after a page turn that is not drawn yet, that is already the next page: its number stands over the old page
until the bars close. Found by reading the code.

- Where: `EpubReaderActivity::openReaderBars()` puts the shown frame back only for a page drawn ahead
  (`preRenderedPage.ready`); it does not ask whether a page turn still waits to be drawn.
- Next step: let the turn be drawn first, or draw the page with the bars. See also [The page prepared ahead is cleared
  by hand in ten places](code-quality-faults/the-page-prepared-ahead-is-cleared-by-hand-in-ten-places.md), which
  touches the same function.

## The keyboard changes its text while it may be drawn

Planned for: 2.61.

**Open.** `KeyboardEntryActivity::loop()` changes `text` and `cursorPos` without the render lock, and `render()` reads
both. Found by reading in the review for 2.60; nobody has seen it. The likely effect is one wrong frame, which the next
key or the frame after it puts right.

**Why it is not simply locked.** Each key would then wait in `loop()` for the refresh of the one before. Taps are kept
meanwhile, but only three (`HalGPIO::TOUCH_EVENT_BUF`), and two presses of one button within a wait count as one: fast
typing would lose letters, which is worse than the wrong frame. (The switch that shows a password takes the lock already.)

**Next step.** Let `render()` draw from a copy of the text and the cursor that `loop()` hands over with the lock's `Try`
mode, or on a later pass when a frame is being drawn. Then compare fast typing on a touch board before and after.

## A start on default settings says nothing

Planned for: 2.61.

**Open.** When the card fails to give `settings.json` at the start, also at the second try, the reader comes up on its
default settings: font, margins and buttons (the language has a file of its own). Nothing on the screen says so, and
whoever sees the defaults sets everything anew. What becomes of that depends on the first save (`JsonFile::save()`):
- **The file can be read again.** The save is refused, with a line in the log only, and so is every later one. After the
  next start the old settings are back and the new ones gone.
- **It still cannot be read.** It is moved to `settings.json.unread`, and the defaults with the change are saved. The old
  settings are then out of use for good.

Found by reading in the review for 2.60; nobody has reported it.

**Next step.** Where a refused save finds the file readable, load it into the store instead, and redraw. `SETTINGS` is
loaded only once, in `setup()`; the lists of saved networks and catalogs load again when their screens open. What has been
read from the settings by then (fonts, orientation, the display's options) has to follow, as after a restore. The smaller
way is one message after the start, which is a new text in every language.

## A screen can be drawn while it is still being set up

Planned for: 2.61.

**Open.** `ActivityManager::loop()` gives the render lock back before it calls the new screen's `onEnter()`, which may
take it itself. A frame the old screen asked for can still be on its way then: the render task has taken the request and
waits at the lock, and draws the new screen as soon as it gets it, wherever `onEnter()` waits for the card or its time
slice ends. Both tasks run on the same core at the same priority, on every board. It takes a second request queued while
a frame is being drawn, a change of the screen, and a tick between the end of that frame and the next pass, so it is
rare. Found by reading in the review for 2.60 (R159); nobody has reported it. The effect would be one wrong frame, at
worst a crash as a screen opens. The same holds for the handler of a result (`Pop`), which also runs without the lock.

**Next step.** Stamp each request for a frame with `activityChangeCount()`, just before the render task is notified
(`requestUpdate(true)`, `requestUpdateAndWait()` and the two places in `loop()`), and let `renderTaskLoop()`, once it has
the lock, skip a pass whose stamp is not the present count. A request of the new screen overwrites the stamp, so none is
lost, and `onEnter()` can still ask for a frame at once.

## No message over a list while a Bluetooth remote is linked (X3, X4)

Planned for: 2.61.

**Open.** A message that goes up over a screen, such as "Could not delete" in the file browser, never appears on the X3
and X4 while a Bluetooth remote is linked, so the failure is silent. The radio's heap is the display's copy of the frame
on the panel, lent for the whole session (`HalDisplay::lendSecondaryBufferStanding()`), and without it
`ToggleNoticeGate` has nothing to paint the message over. It gives such a message up after a minute, and a short one
after five seconds. Only the reader can show one meanwhile. Found by reading in the review for 2.60 (R164).

**Next step.** Let the lists draw the message into a frame of their own, as the reader does:
`Activity::canDrawMessage()` and `drawMessageInNextFrame()` in the list base class, with the message drawn over the list
at the end of `render()`. Then try it on an X3 or X4 with a remote linked.
