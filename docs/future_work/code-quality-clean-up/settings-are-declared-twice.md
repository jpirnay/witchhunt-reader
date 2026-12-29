# Settings are declared twice

Part of [Code quality clean-up](../code-quality-clean-up.md). Planned for: after 2.60, not picked yet.

**Open.** Most settings are declared once, in `SettingsList.h`. These are not:
- the twelve rows of the status bar, a second time in `StatusBarSettingsActivity.cpp`;
- the font family, named as an exception in four files, although rows with changing options exist;
- the fields that hold an action, by hand in `dropUnsupportedActions()`: a forgotten one keeps an action the reader
  cannot do;
- fourteen settings that `JsonSettingsIO.cpp` saves and loads by hand;
- the settings of one book, spelled out in three `switch` statements beside `BookReaderOverrides`.

**Why it matters.** A setting added in one place only is missing on the reader, on the web page or in the saved file.

**Where.** As named, all in `src/`.

**Size and risk.** About 370 lines less, in five PRs. Low to medium risk. The files on the card do not change.

**Next step.** The first two are small and safe, the others follow one by one. A test that every row is saved and loaded
would hold them together.
