# Version history in front of the section code

Part of [Code quality clean-up](../code-quality-clean-up.md). Planned for: after 2.60, not picked yet.

**Open.** 280 lines of history stand in front of `Section.cpp`, one entry for each `SECTION_FILE_VERSION` since 57.

**Why it matters.** Every PR that changes the layout adds an entry there and conflicts with each other one.

**Where.** The comment at `SECTION_FILE_VERSION` in `lib/Epub/Epub/Section.cpp`. `BookMetadataCache` has a smaller one.

**Size and risk.** About 270 lines. No risk.

**When.** Right after a release, while no PR that changes the layout is open.

**Next step.** Keep the number, the rule for raising it and the last two or three entries. Git has the rest.
