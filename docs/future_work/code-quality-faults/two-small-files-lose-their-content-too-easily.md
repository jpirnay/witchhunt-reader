# Two small files lose their content too easily

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: after 2.60, not picked yet.

**Open.** Two small files are emptied before they are written, and read without a look at whether the read worked:
- `language.bin`: a power cut right after the language is changed leaves it empty. The next start reads a value that was
  never set and mostly falls back to English.
- the history of the last 16 sleeps and starts: a card error at the start counts as "no history", and a new, empty one
  is written over it.

Found by reading the code (2026-12-27); not seen on a reader.

**Why it matters.** Very rare for the language. The history is lost just when the card or the power misbehaves, which is
what it is for. It is shown on the web interface's diagnostics page.

**Where.** `loadLanguageSetting()` and `saveSettings()` in `lib/I18n/I18n.cpp`; `readImage()`, `updateRing()` and
`writeImage()` in `src/BootDiagnostics.cpp`.

**Next step.** `RecordFile::write()` and `RecordFile::read()` for both. Start a new history only when `Storage.lookUp()`
says that there is none, or when its content is invalid.
