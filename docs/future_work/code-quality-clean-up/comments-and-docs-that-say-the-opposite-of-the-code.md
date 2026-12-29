# Comments and docs that say the opposite of the code

Part of [Code quality clean-up](../code-quality-clean-up.md). Planned for: after 2.60, not picked yet.

**Open.** The ones that can lead a change astray:
- `MappedInputManager.h` and `Activity.h` say that a tap is used up by whoever asks for it first. Nothing uses it up:
  every reader in the same pass of the loop sees it.
- Two comments at `EpubReaderActivity::pageTurn()` argue from a rule on the render lock that no longer holds.
- `.skills/SKILL.md` says that a section file's header records every input that changes the layout. 12 of about 22 are
  there; the others are only in the file's name.
- The render task's stack is called 8 KB in two places and is 10 KB; the loop task's is called 8 KB in `SettingsList.h`
  and is 16 KB.
- About 84 comments cite a "spec" by a number without naming a file.
- Documents that name code or files that are gone: `docs/contributing/section-indexing.md` and
  `docs/memory-allocation-strategy.md` (`ensurePageBreakLabels`, `TextBlockLinePool`, `prewarmKeepsFrameOnScreen`,
  `anchorsAwaitingLine_`), `docs/contributing/heap-and-data-structures.md` (`cacheRuleOffsets_`, `lookupRule`,
  `compileSelectorOffsets_`), `docs/text-shaping.md` (`isIndicLanguage`, `ComplexShaper.cpp`), `docs/sd-plugins.md`
  (`PluginCatalogActivity`), `docs/grayscale-aa-rendering.md` (`grayPlanePixel`), and several records in `docs/design/`.

**Why it matters.** The next reader, human or not, takes them for the truth.

**Where.** As named above. Missing where it would help most: which task and which lock the functions of
`EpubReaderActivity` need, and the states and the order of `KOReaderAutoSync`.

**Size and risk.** Comments and documents only. No risk. One PR for each group.

**Next step.** Correct them, and write the two missing descriptions. A check that looks for names in the documents that
the code no longer has would keep them right.
