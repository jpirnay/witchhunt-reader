# A page the card cannot read says "Not enough memory"

Part of [Memory and parsing](../memory-and-parsing.md). Planned for: 2.61.

**Open.** When a page cannot be read from the card, not even after its chapter was laid out anew, the screen says "Not
enough memory", also where the card gave an error.

**Why it matters.** Rare, but the text names the wrong cause: the card is not suspected. A chapter the card does
not take at all says "SD card error" since #1393.

**Where.** The third stage after a failed page in `EpubReaderActivity::renderNormalPass()` ("unreadable after rebuild"),
which draws `STR_DICT_LOW_MEMORY`.

**Next step.** Let the read of a page say why it failed, card or memory, and show a text for each.
