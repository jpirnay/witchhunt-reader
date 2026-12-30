# Files are received in five ways

Part of [Code quality clean-up](../code-quality-clean-up.md). Planned for: 2.61 for the faults named here; the
clean-up itself after 2.60, not picked yet.

**Open.** The web server takes a file in from the browser, from the font page, over the WebSocket, for a book that is
replaced or a plugin, and over WebDAV. Each way has its own copy of the work: the part file, the buffer, the check for a
cancel, the end. They have drifted apart.

**Why it matters.** Two faults come from it, and both go away with it:
- **Back does nothing during some uploads.** While a book is replaced, a plugin's file or a WebDAV file arrives, the
  reader does not ask for the Back key. It is noticed with large files over slow Wi-Fi.
- **Uploads stay refused after a lost connection.** A browser that loses its Wi-Fi in the middle of an upload keeps the
  only place for one. Every later upload is refused until File Transfer is left.

**Where.** `handleUpload()`, `handleFontUploadData()`, `onWebSocketEvent()` and `StagedUpload` in
`src/network/CrossPointWebServer.cpp`; `WebDAVHandler::writePut()`. The check for Back is `dropUploadIfCancelled()`.

**Size and risk.** About 300 lines less, one PR for each way in. Medium risk.

**Next step.** Make `StagedUpload` the one receiver, in a file of its own, and move one way at a time onto it. The two
faults can be mended before that: ask `dropUploadIfCancelled()` in `StagedUpload::feed()` and `writePut()`; switch on
the WebSocket's heartbeat, or give up an upload that got no data for some seconds.
