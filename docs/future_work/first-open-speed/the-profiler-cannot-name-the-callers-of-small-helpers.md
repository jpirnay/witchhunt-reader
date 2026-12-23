# The profiler cannot name the callers of small helpers

Part of [First-open speed](../first-open-speed.md).

**What is open.** About 330 ms of the X3's chapter build (2026-12-23 profile) lands in small helpers whose callers the
sampling profiler does not record:

| Helper | ~ms |
|---|---|
| Interrupt masking and critical sections (`vPortClearInterruptMaskFromISR`, `xPortSetInterruptMaskFromISR`, `vPortEnterCritical`, `vPortYield`) | 130 |
| 64-bit divides in ROM (`__udivdi3` 46, `__divdi3` 29) | 75 |
| `memcpy` | 37 |
| `_svfprintf_r` | 31 |
| `strcmp` | 27 |
| Clock reads (`systimer_hal_get_counter_value`) | 26 |

**Why it matters.** This is the one block left that could hide a single fixable cause. Two candidates, neither confirmed:

- **SdFat waiting on the card.** It polls a busy card one byte at a time and checks its timeout with `millis()` on every
  poll: a clock read, a 64-bit divide and a critical section each time. The 2026-12-21 profile's stack scan put about
  half of `__udivdi3` there. That is card latency, which no CPU change removes.
- **Allocation per word.** Each `malloc` and `free` takes the heap lock, a critical section. The per-word
  `std::string` churn in `ParsedText` is already known.

The interrupt-masking figure is skewed by how the sampler works: a sample due while interrupts are masked is taken
when they come back on, so all that time lands on the unmasking function.

**Where.** The sampler is a test-only patch, not in the tree (see "How to measure" on the topic page). On the C3
(RISC-V) its interrupt can read the interrupted code's return-address register from the saved frame, which names the
direct caller of a leaf helper such as `__udivdi3` or `memcpy`. For the critical sections it needs one more step: the
caller of `vPortExitCritical`.

**Estimate.** An enabler, not a saving: about half a day on the patch and one X3 run. What it finds decides the next
fix: if allocation churn dominates, it is the largest parser item left; if it is card waiting, there is nothing to take.

**Next step.** Record the return address with each sample, symbolise it like the program counter, and list the callers
of each helper above for one cold open of the test chapter.
