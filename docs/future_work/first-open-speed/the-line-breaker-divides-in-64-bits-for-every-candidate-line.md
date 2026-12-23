# The line breaker divides in 64 bits for every candidate line

Part of [First-open speed](../first-open-speed.md).

**What is open.** `cubicBadness` computes (amount / width)³ × 10000 as `num * 10000LL / den` in `long long`. The C3
has no 64-bit divide, so each call goes to a ROM routine. The line breaker calls it for every candidate line it tries.

**Why it matters.** In the X3's profile of the chapter build (2026-12-23) ROM `__divdi3` took 29 ms. The 2026-12-21
profile's stack scan put about 48 ms a chapter on `cubicBadness`'s divide (approximate: stack scans read stale words).

**Where.** `cubicBadness` and its caller, the line breaker's dynamic programme in `ParsedText` (the demerits loop),
`lib/Epub/Epub/ParsedText.cpp`.

**What was tried.** Nothing yet.

**Constraint.** The result must stay bit-identical, or every book's line breaks move. For `amount < width` the quotient
is below 10000 and `amount³` fits 32 bits (`width` is at most a page width), so an exact form with 32-bit operations or
a per-width memo is possible. A host test can compare old and new for every `(amount, width)` pair up to the largest
page width.

**Estimate.** 20–50 ms a chapter on the X3.

**Next step.** Write the exact 32-bit form, prove it equal over all pairs on the host, and A/B the chapter build.
