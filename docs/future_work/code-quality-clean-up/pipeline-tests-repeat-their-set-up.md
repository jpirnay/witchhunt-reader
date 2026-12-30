# Pipeline tests repeat their set-up

Part of [Code quality clean-up](../code-quality-clean-up.md). Planned for: after 2.60, not picked yet.

**Open.** A `params()` function with the same layout settings stands in 33 tests of `test/epub_pipeline`, in 24 of them
word for word. 18 have their own function for a fresh folder.

**Why it matters.** A new layout setting means the same edit in every file.

**Where.** `test/epub_pipeline/`, for example `SpanAnchorTest.cpp` and `LayoutFingerprintTest.cpp`.

**Size and risk.** About 250 lines. No risk for the firmware.

**Next step.** One header with `testParams()` and `freshDir()`. Each test then sets only what it is about.
