# Ten functions for one silent restart

Part of [Code quality clean-up](../code-quality-clean-up.md). Planned for: after 2.60, not picked yet.

**Open.** Ten functions `silentRestart...()` differ only in where the reader goes afterwards. The targets are numbers
with a highest value kept by hand, and `setup()` has eleven branches for them.

**Why it matters.** A new target needs four edits, and the compiler does not notice a forgotten one.

**Where.** `SILENT_REBOOT_TARGET_*`, `silentRestart*()` and the end of `setup()` in `src/main.cpp`.

**Size and risk.** About 90 lines less. Medium risk: the start of the reader.

**Next step.** One `enum class` with fixed values, one function and one `switch` without `default`. Try each target on
an X3 or X4.
