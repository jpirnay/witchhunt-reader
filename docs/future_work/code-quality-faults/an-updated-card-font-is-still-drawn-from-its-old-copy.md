# An updated card font is still drawn from its old copy

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: after 2.60, not picked yet.

**Open.** Fonts from the card are copied into flash, and the copy is found by family name and size only. After a font is
updated or uploaded again under the same name, the reader goes on with the old copy until another family, or a size that
is not in flash, is loaded. A character that was not prepared for the page is read from the new file at the place it had
in the old one, so it can come out garbled. Found by reading the code (2026-12-27); not seen on a reader.

**Why it matters.** It happens at every update of a font whose size is in flash. No font file has changed since 2.58,
only language packs, so the Font Manager has not set it off so far. **It should be fixed before the next font update.**

**Where.** `FlashFontPartition::findEntry()` and `hasEntry()` (`lib/hal/FlashFontPartition.cpp`), asked by
`SdCardFontManager::loadFamily()` (`lib/EpdFont/SdCardFontManager.cpp`). Neither the Font Manager nor the web upload
drops the copy.

**Next step.** Keep the file's size and date, or a hash of its content, in the entry (4 bytes are reserved there) and
take a difference as not found. Older entries are then written once more. Check it on a reader by installing a changed
font under the same name.
