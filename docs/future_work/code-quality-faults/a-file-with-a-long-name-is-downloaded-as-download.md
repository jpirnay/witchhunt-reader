# A file with a long name is downloaded as "download"

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: after 2.60, not picked yet.

**Open.** The web interface sends a file whose name is longer than 127 bytes as `download`, without its extension. That
is about 42 Chinese or Japanese characters. Found by reading the code (2026-12-27); not seen on a reader.

**Why it matters.** Uncommon; the file itself is whole.

**Where.** `CrossPointWebServer::handleDownload()` (`src/network/CrossPointWebServer.cpp`), `nameBuf`.

**Next step.** Take the name from the path, which has been checked already, or make the buffer as large as
`FsHelpers::MAX_FILE_NAME_BYTES`.
