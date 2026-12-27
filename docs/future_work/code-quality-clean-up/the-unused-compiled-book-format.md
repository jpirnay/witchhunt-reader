# The unused compiled book format

Part of [Code quality clean-up](../code-quality-clean-up.md). Planned for: after 2.60, not picked yet.

**Open.** `CompiledContent` was the first stage of a book format that was never started. No file includes it, and the
switch and the test its header names do not exist.

**Why it matters.** It holds a second `Block` and a further way to store a style, which mislead whoever searches for
them.

**Where.** `lib/Epub/Epub/content/CompiledContent.h` and `.cpp`, the section on `content.bin` in `docs/file-formats.md`,
a line in `scripts/check_no_float.py`, comments in `TextBlock.h` and `docs/design/cjk-typography.md`.

**Size and risk.** About 440 lines. No risk.

**Next step.** Decide; the proposal is to delete it all. Git keeps it.
