# A failed read gives a value that was never set

Part of [Code quality clean-up](../code-quality-clean-up.md). Planned for: 2.61 for the fault named here; the
clean-up itself after 2.60, not picked yet.

**Open.** `serialization::readPod()`, `writePod()` and `writeString()` on a file say nothing when the card fails. After
a failed read the variable keeps whatever was in memory.

**Why it matters.** **A wrong page or a wrong place can come out after a card error.** #1450 mends the page tables of
`Section.cpp`; the other users are open. Very rare.

**Where.** `lib/Serialization/Serialization.h`; users such as `BookMetadataCache.cpp`.

**Size and risk.** Small in the helper, then one user at a time. Low risk.

**Next step.** Return `bool`, set the value to 0 after a short read, and look at the users one file at a time.
