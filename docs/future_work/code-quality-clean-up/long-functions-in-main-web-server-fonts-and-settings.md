# Long functions in main, web server, fonts and settings

Part of [Code quality clean-up](../code-quality-clean-up.md). Planned for: after 2.60, not picked yet.

**Open.** Code that can be moved as it is:
- `src/main.cpp`: `runAction` out of `loop()` (685 lines); the events at sleep (about 400 lines) into a file of their
  own; `setup()` (758 lines) in steps that keep their order.
- `CrossPointWebServer.cpp` (4,782 lines) into files for fonts, plugins, stores and files, after its helpers and its
  receiver are one each.
- The EPUB optimizer out of `FilesPage.html` (7,683 lines) into a script of its own that is loaded when it is needed, as
  the metadata editor is.
- `SdCardFont::prewarmStyle()` (575 lines) and `FontDecompressor::prewarmCache()` (426 lines, with about 3.8 KB of
  arrays on the render task's stack).
- `buildSettings()` (683 lines), one function a category.

**Why it matters.** They hide the few lines that matter for a change.

**Where.** As named.

**Size and risk.** One PR for each line. Low to medium risk.

**Next step.** Start with `runAction` and the events at sleep: they need nothing else first.
