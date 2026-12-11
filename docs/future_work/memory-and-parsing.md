# Memory and parsing

The open items are one file each in [memory-and-parsing/](memory-and-parsing/). A PR that closes an item deletes its file,
and a follow-up it finds goes into a new file. Neither touches this page or this topic's row in
[README.md](README.md), so PRs that work on different items never conflict over these docs.

Items last checked against master on 2026-12-11 (`4a3deb8a0`). Collected from the
heap-work handover (2026-08), the memory audit (2026-09), the earlier memory-allocation-strategy.md (trimmed in the
2026-10-07 docs cleanup; in git history), the triage of 2026-11
([spec](../superpowers/specs/2026-11-18-memory-and-parsing-triage.md), [plan](../superpowers/plans/2026-11-18-memory-and-parsing.md))
and what its PRs found, the attribution of master's heap-peak rise (2026-11-19, at cb8a9a6ab), the two features kept
to the PSRAM boards for want of a C3 heap measurement (#935, #936), and the image decoder review of 2026-11-30, whose
accepted limits were filed on 2026-12-02 (#1001).

The rules and measurements these items refer to are in [Memory Allocation Strategy](../memory-allocation-strategy.md).
What the triage shipped is recorded there (§9.4-§9.6) and in [Stylesheet scope](../design/stylesheet-scope.md); the
spec's status list says where each of its sections went.
