# Screen flow

Status: open items as of 2026-11-23.

## A screen that goes back by itself after its message

**Open.** "Font installed!", "Font installation failed" and other screens that end on a message wait for Back.

**Why it matters.** The maintainer wants a timed return shared by every such screen: one mechanism, not one per screen.

**Where.** `FontDownloadActivity` (the COMPLETE and ERROR states) and the other message-only states. Find them with
`grep -rn "STR_.*_DONE\|COMPLETE" src`.

**Next step.** A design that lists the screens first.

## The reader bars: a layout change still waits

The reader bars and their live Layout tab shipped (#747-#764); what they do and why is in
[../design/reader-bars.md](../design/reader-bars.md). A change shows on the page alone, laid out from its place in the
chapter, and the chapter follows behind it: [../design/layout-preview.md](../design/layout-preview.md).

**Open.**
- **A page turn within seconds of the last change waits** for the chapter's new layout to reach the text it goes to:
  up to as long as every change used to take. The next page could be laid out alone too, from where the first ends
  (`PagePreview::end`); not tried.
- **The book's settings are saved at each change, before the font is looked up,** about 0.2 s: `applyReaderLayout()`
  saves the settings (`SETTINGS.saveToFile()`) or the book's overrides (`RECENT_BOOKS.setReaderOverrides()`) before
  `relayoutWithChangedSettings()` loads the font.
- **A Font step on the X4 Pro takes 4 to 15 s, by family,** live under the bars (the PSRAM boards do not defer the font,
  `HalCapabilities::defersLiveFontChange()`). Where that time goes is not measured.
- **The X4 has not run the live bars** on a device.
- **Darkness does not show** on the black and white page under the bars, only once they close.
- **A size picked by eye.** Proposed beside the folding sheet and left for later: a tap on the Size number opens a
  screen of the same sentence in every size the font offers, and a tap on one takes it.

**Next step (proposed).** Profile a Font step on the X4 Pro, as the size changes were profiled for #751.
