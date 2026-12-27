# A download makes the rest of a File Transfer session slower

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: after 2.60, not picked yet.

**Open.** Each download turns the Wi-Fi chip's power saving off, and turns it on when it ends, instead of putting back
what was set. File Transfer had it off for the whole session, so after a download (a font, the web pages, anything a
plugin fetches) it stays on until the session ends. Found by reading the code (2026-12-27); not seen on a reader.

**Why it matters.** Uploads and answers then get slower. How much was not measured. The comment beside `WiFi.setSleep()`
in `WifiSelectionActivity.cpp` also names missed beacons.

**Where.** `WifiPowerSaveGuard`, once in `src/network/HttpDownloader.cpp` and once in `src/network/OtaUpdater.cpp`, with
four more calls of `esp_wifi_set_ps()` in `OtaUpdater.cpp`.

**Next step.** One guard in `src/network` that asks for the present setting first (ESP-IDF: esp_wifi_get_ps) and puts
that back. Measure an upload before and after a download.
