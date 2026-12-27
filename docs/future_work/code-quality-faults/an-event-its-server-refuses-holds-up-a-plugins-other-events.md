# An event its server refuses holds up a plugin's other events

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: after 2.60, not picked yet.

**Open.** The reader sends a plugin's events in order and stops at the first that is not accepted. That is right while
the server is down. An event the server refuses for good (400, 404, 422) stays at the head, and all later ones wait
behind it until the queue is full. Found by reading the code (2026-12-27); not seen on a reader.

**Why it matters.** Rare, and it takes a plugin with events. But then nothing arrives any more, and each sleep joins
Wi-Fi again, on the X3 and X4 with two restarts. One way in: a quote or backslash in a value goes into the JSON as it is
and makes it invalid.

**Where.** `deliverLine()` and the drain in `src/util/PluginEvents.cpp`; `PluginEventCore`'s `afterDrain()`, which
clears the waiting time.

**Next step.** Drop an event after a refusal that is final (4xx other than 401, 408 and 429), and escape the values that
go into a JSON body. `docs/sd-plugins.md` describes today's rule. Do it before or together with [A plugin's waiting
events end at 4 KB](../lists-from-the-card/a-plugins-waiting-events-end-at-4-kb.md), which lets the queue grow: the
longer the queue, the longer such an event blocks it.
