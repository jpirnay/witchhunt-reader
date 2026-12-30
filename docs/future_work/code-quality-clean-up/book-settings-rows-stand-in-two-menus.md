# Book settings rows stand in two menus

Part of [Code quality clean-up](../code-quality-clean-up.md). Planned for: 2.61 for the fault named here; the
clean-up itself after 2.60, not picked yet.

**Open.** The reader's menu and Quick Overrides each write out the same rows for the settings of one book, with the same
rules for "Default".

**Why it matters.** One fault comes from it and goes away with it: **Quick Overrides shows "Default" for a book with a
card font of its own**, and stepping the row removes that font. It takes both, so it is uncommon.

**Where.** `buildMenuItems()` in `EpubReaderMenuActivity.cpp` and in `QuickOverridesActivity.cpp`.

**Size and risk.** About 200 lines less. Low risk.

**Next step.** Decide the few differences between the two (which rows, which fonts). Then one unit that makes the rows
from the fields of `BookReaderOverrides`; each menu keeps only the order.
