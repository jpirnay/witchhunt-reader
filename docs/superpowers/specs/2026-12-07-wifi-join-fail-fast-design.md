# Wi-Fi joins give up on a missing network: design

Approved by the owner on 2026-12-07 ("approved, go ahead"). The report count and the picked-network rule were decided
after that, with the evidence below.

## Intent

A join to a network that is not there waits out its whole timeout today. The station reports the network missing
(a disconnect with reason 201, `NO_AP_FOUND`) after each sweep that does not find it. `WiFi.status()` never shows
`WL_NO_SSID_AVAIL`, because the core's reconnect keeps it at `WL_DISCONNECTED`. #1050 made the sleep join stop at the
first report. The owner wants the same for the other joins that can meet a missing network: the Wi-Fi picker's
auto-connect and the KOReader background sync.

## What the evidence says

- **An absent network** gets a report after every sweep. The picker's first report comes at ~1.95 s and the next ones
  every ~1.94 s; the sleep join's come at 2.4, 4.8 and 7.3 s.
  - X3 logs: lumpy on 2026-12-06 and PYSY elsewhere on 2026-11-30. Each picker auto-connect waited its 15 s, then
    scanned and joined another network, 21 s in all.
  - Task 6 of the sleep-events plan: 5 out-of-range joins.
- **A present network can miss sweeps too.** `docs/network-stack-findings.md` recorded PYSY missed at most once at
  -63 to -69 dBm with today's scan budget, and two or three times at -72 dBm under a budget since reverted
  (`min = max = 120 ms`, while the signal also dropped), before it joined. The first-report rule fails such a join.
  The 5 in-range sleep joins of Task 6 (good signal) had no report.

## Decisions

- **A join gives up at the third report in a row** (owner). Any other disconnect reason resets the count, because
  the AP answered. The station's own leave does not reset it: reason 36 `STA_LEAVING` follows every report, and 8
  `ASSOC_LEAVE` is a deliberate disconnect. An absent network is given up at ~5.8 s (picker, X3) and ~7.3 s (sleep
  join, X3). The sync was not measured: it runs on the S3 boards, without the picker's scan settings, so its
  sweeps may be timed differently. A present network that two sweeps miss still joins; one missed three times in a
  row is given up.
- **The sleep join moves to the same rule.** Its out-of-range sleep takes ~5 s longer than with #1050, and a weak home
  network no longer counts as a failed sleep join toward the back-off.
- **The picker gives up early only on its auto-connect** (`AUTO_CONNECTING`: the last network, not scanned yet). A
  network the user picks from the list keeps the 15 s wait (owner): the scan saw it seconds before, so a report is
  almost always a missed sweep. The auto-cycle's candidates also come from that scan and keep their 5 s.
- **Reports count only before the first link.** After a connect, the mesh access-point move
  (`WifiApChoice::moveTo`) runs a pinned scan that can report 201 with the network present.
- **One helper for the three joins.** `WifiJoinWatch` registers the disconnect handler and numbers its join, so a
  handler left from an earlier join never counts. Its counting part has no Wi-Fi types, so a host test covers it.

## Approaches considered

- **First report (#1050's rule) everywhere.** The fastest, ~2 s, but it fails a present network that one sweep misses.
  The picker would show "Network not found" for a network it lists. Not taken.
- **Second report.** ~4 s. It tolerates the one miss at -63 to -69 dBm but not two. Not taken.
- **Third report** (taken). It tolerates two misses; the runs with three were under the reverted scan budget.
- **A scan before the auto-connect, to see whether the network is there.** The picker skips the scan on purpose to
  join a present network sooner, and a scan can miss a weak network as well. Not taken.

## Non-goals

- The picker's timeouts (15 s, 5 s per auto-cycle candidate) and the sync worker's (10 s, and 6 s for the sleep push)
  stay as the bound for every other failure.
- No back-off for the picker, which the user starts, or for the sync, which already keeps a 60 s gap between pushes.

## Verification

- Host: the counting part (reports per join, the reset rule, a stale join's report ignored).
- X3, with a test hook that is never committed (it names the last network):
  - the picker's auto-connect to an absent saved network gives up at the third report, scans, and joins another;
  - auto-connects in range show no early give-up;
  - a sleep join to the absent network gives up at the third report.
- The background sync runs only on the PSRAM boards (`CROSSPOINT_KOREADER_AUTOSYNC`). Its device check needs an S3
  board (Murphy) and is named as not run if none is available.
