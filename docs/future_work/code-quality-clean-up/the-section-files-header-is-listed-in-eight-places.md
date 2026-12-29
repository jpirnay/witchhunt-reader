# The section file's header is listed in eight places

Part of [Code quality clean-up](../code-quality-clean-up.md). Planned for: 2.61 for the fault named here; the
clean-up itself after 2.60, not picked yet.

**Open.** The fields of a laid-out chapter's header are written out by hand where it is described, written, read,
compared, patched and documented. A new layout setting has to be added to each, in the same order.

**Why it matters.** One fault goes away with it: **a chapter can keep its old layout after two settings are changed
together**, because one pair of settings gives the same file name and neither is in the header (Widow Control and
Paragraph Indent, with several other options off). Very unlikely.

**Where.** `writeSectionFileHeader()`, `loadLayout()`, `calculatePropertyHash()`, `runBuildFinalize()` in
`lib/Epub/Epub/Section.cpp`; `docs/file-formats.md`.

**Size and risk.** About 90 lines less. Medium risk: it raises `SECTION_FILE_VERSION`.

**When.** With another change that raises the version anyway.

**Next step.** One struct made from `BuildParams`, written, read and compared as a whole, with all settings that change
the layout. Correct the rule in `.skills/SKILL.md` with it.
