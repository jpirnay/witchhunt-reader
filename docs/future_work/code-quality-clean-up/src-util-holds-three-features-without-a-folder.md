# src/util holds three features without a folder

Part of [Code quality clean-up](../code-quality-clean-up.md). Planned for: after 2.60, not picked yet.

**Open.** Of the 98 files in `src/util`, many belong to plugins, the dictionary or the catalogs. The plugin code is
split between `src/util` and `src/network`, which include each other.

**Why it matters.** Hard to find, nothing else.

**Where.** `src/util/`.

**Size and risk.** Moves of files only. Low risk.

**When.** While no PR on plugins is open.

**Next step.** `src/plugins`, `src/dictionary` and `src/opds`, one PR each. `UrlUtils`, `ButtonNavigator` and other
shared helpers stay.
