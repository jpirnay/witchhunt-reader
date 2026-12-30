# Each screen joins Wi-Fi its own way

Part of [Code quality clean-up](../code-quality-clean-up.md). Planned for: after 2.60, not picked yet.

**Open.** Nine screens write out the way into Wi-Fi themselves: free memory, open the network list, wait, handle a
cancel. Two jobs without a screen (the background sync and the events at sleep) each have their own way to join a saved
network.

**Why it matters.** A change to the way into Wi-Fi has to be made in each, and they differ already.

**Where.** `SyncTimeActivity`, `DetectTimezoneActivity`, `KOReaderAuthActivity`, `OtaUpdateActivity`,
`FontDownloadActivity`, `WeatherActivity`, `WeatherSettingsActivity`, `OpdsBookBrowserActivity`, `KOReaderSyncActivity`;
`connectToSavedNetwork()` in `KOReaderSyncWorker.cpp` and `joinForSleepEvents()` in `src/main.cpp`.

**Size and risk.** About 180 lines less, one or two screens a PR. Medium risk.

**Next step.** One helper for the screens and one for the jobs. Name the differences that are meant: the update and the
fonts release the second frame buffer. The power saving after a download is a fault of its own: [A download makes the
rest of a File Transfer session
slower](../code-quality-faults/a-download-makes-the-rest-of-a-file-transfer-session-slower.md). The end of a session is
in [Leaving a Wi-Fi screen](../wifi-session-end.md).
