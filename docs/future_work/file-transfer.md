# File transfer

Status: open items from the web-protection fixes of 2.52 (#781) and the upstream triage of the same day.
The web file manager and WebDAV judge every path through `WebPathGuard` and `ProtectedPaths`
(`lib/FsHelpers/ProtectedPaths.h`; the rules are in `docs/webserver-endpoints.md`, "Protected paths");
what a book's cache does when a file changes is in [book-cache.md](book-cache.md).

## USB Transfer applies no protected-path rule

**Open.** `SerialTransferDevice` (`src/SerialTransferDevice.cpp`) reads, writes, lists, renames and removes
whatever path the host names (`fileBegin`, `fileReadBegin`, `listDirBegin`, `renameFile`, `removeFile`).
It asks neither `ProtectedPaths` nor `WebPathGuard`, so the credential stores under `/.crosspoint`
(`wifi.json`, `opds.json`, `koreader.json`: `ProtectedPaths::CREDENTIAL_FILES`) can be read and changed
over the cable. Left as it is: it needs physical access, and the protocol runs only while the USB Transfer
screen is open (`SerialTransferActivity` owns the device).

**Next step.** Decide whether USB Transfer should refuse the protected paths as the web server does, at least the
credential stores. The host tools are MicroReader's (USER_GUIDE, "USB Transfer"): check how they show a refused path.

## Deleting full folders over WebDAV, and hidden files from both (matcha-reader #186): decide

**Open.** The web file manager deletes a folder with its content after a warning (`/delete` with
`recursive=1`), but WebDAV DELETE of a folder that is not empty answers 409 (`WebDAVHandler::handleDelete`),
though RFC 4918 makes DELETE of a collection recursive. The Dictionary page still lists a dictionary's folder
and deletes it file by file (`DictionaryPage.html`, `deleteTree()`), so hidden files in it stop it.

An item whose own name starts with a dot cannot be deleted from
either, with Show Hidden Files on or off (`ProtectedPaths::isProtectedPath`, `Target::Item`). matcha deletes
folders recursively and lets the file browsers delete dot entries.

**Options.**
- Port crosspoint-reader #4031 (merged upstream): the web Delete stops refusing an item because its name
  starts with a dot; the credential stores, the system folders, the root and folders that are not empty
  stay refused. No recursive delete.
- Also make WebDAV DELETE recursive, as matcha and RFC 4918 do (`removeFolderWithBookCaches()`,
  `src/BookCacheReset.h`). There is no "more to delete" answer there: a large folder keeps the client
  waiting, and Back on the device with it.
- Leave both as they are.

matcha-reader #186, Eszter Schuffert (eszter007).

## A WebDAV client that deletes a folder file by file empties its second name too

Planned for: 2.61. After a rename that a power cut interrupted, a folder can have two names on the card. The reader's
own delete and the web page take away only the name that was chosen (#1379). Many WebDAV programs delete the files one
by one and the folder last; that empties the folder under both names. Found by reading the code.

- Where: `WebDAVHandler::handleDelete()`, which sees single files and not the folder's end.
- Next step: refuse to delete a file inside a folder marked as having two names, with an answer that names the folder,
  or finish the interrupted rename before the first delete.
