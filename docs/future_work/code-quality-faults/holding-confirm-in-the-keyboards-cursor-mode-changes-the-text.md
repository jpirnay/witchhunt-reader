# Holding Confirm in the keyboard's cursor mode changes the text

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: 2.60 or 2.61, not decided
yet.

**Open.** While the cursor is moved through the text, holding Confirm for half a second types the second character of
the key that was selected before. If that key is Delete, holding it for 1.5 seconds empties the field. There is no undo.
Found by reading the code (2026-12-27); not seen on a reader.

**Why it matters.** A typed password or address is lost. It takes a reader with keys, the cursor mode and a long press,
so it is uncommon.

**Where.** `KeyboardEntryActivity::loop()` (`src/activities/util/KeyboardEntryActivity.cpp`). The short press asks for
`!cursorMode`, the two holds do not.

**Next step.** Ask for `!cursorMode` in both holds. See also [The keyboard changes its text while it may be
drawn](../screen-flow.md#the-keyboard-changes-its-text-while-it-may-be-drawn).
