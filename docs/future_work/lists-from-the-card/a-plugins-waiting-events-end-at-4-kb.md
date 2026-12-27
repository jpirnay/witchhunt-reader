# A plugin's waiting events end at 4 KB

Part of [Lists that stop or are held whole](../lists-from-the-card.md). Planned for: 2.61.

**What is open.** Events wait on the card until the reader is on Wi-Fi. The queue of a plugin keeps 4 KB, about 10 to 20
events; each new one then takes the place of the oldest (since 2.60; before, the whole queue was deleted).

**Why it matters.** A reading log misses the first days of a week without Wi-Fi.

**Where.** `appendToOutbox()` (`src/util/PluginOutbox.cpp`), and the drain in `src/util/PluginEvents.cpp`, which reads
the queue into memory in one piece and therefore sets the limit.

**What was tried.** Nothing beyond keeping the newest.

**Next step.** Let the drain send the queue in parts of whole lines, and take a part off the card once the server has
answered it. The queue can then grow with the card. Decide how old an event may get before it is of no use: a plugin's
server may not want a month of them.
