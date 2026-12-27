# A card used in a reader without touch loses touch settings

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: after 2.60, not picked yet.

**Open.** `settings.json` is written with the settings of this reader only. The first save on an X3 or X4 leaves out
gestures, touch, brightness, warmth, tilt and Bluetooth. Back in the touch reader they start from their defaults. Found
by reading the code (2026-12-27); not seen on a reader.

**Why it matters.** Only for those who move one card between readers. A comment at `frontlightOn` says that such a file
should come back with the preference intact, and only that one is kept.

**Where.** `JsonSettingsIO::saveSettings()` (`src/JsonSettingsIO.cpp`), with `boardKeeps()` in `src/SettingsList.h`.

**Next step.** Decide whether they should stay; the proposal is yes. Then copy the keys this reader does not know from
the old file when saving, without holding the whole file in memory twice. If not, correct the comment.
