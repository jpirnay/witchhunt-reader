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

## A folder that had two names after a cut rename: what its deletion leaves

**Open, rare.** A power cut in the middle of a rename can leave a folder by two names, which both show its files.
Deleting one takes that name and leaves the files to the other (`HalStorage::removeFolder()`,
`scripts/sdfat_patches/0005` and `0006`). Three things are left:

- The name that stays keeps the mark that it has a second one. Deleted later, it goes as a name, too: its own space and
  that of its files stay in use until the card is checked on a computer, and the cache folders of its books stay
  (`FolderWalk::removeTree()` names no file it did not delete).
- The Dictionary page deletes a dictionary's folder file by file (`DictionaryPage.html`, `deleteTree()`) and does not
  ask for the folder first. By the other name the dictionary is then empty.
- A WebDAV program that deletes the files one by one and the folder last empties the folder by both names. One that
  asks for the folder first is served as the web page is. Found by reading the code (`WebDAVHandler::handleDelete()`,
  which sees single files and not that the folder is to go). Planned for: 2.61.

**Next step.** For the first, look for the other name when a marked folder is to be deleted: an entry with the same
first cluster. With none, the mark goes and the folder is one like any other. That reads every folder of the card, but
only after such a cut. For the second, send the folder alone to `/delete` before its files: the answer "folder not
empty" says that they are its own. For the third, refuse to delete a file inside a folder that has the mark, with an
answer that names the folder.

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

## Two lists that a failed request leaves short without a word

- **Move to a folder** on the files page (`fetchFolders()` in `src/network/html/FilesPage.html`): a folder whose list
  does not come counts as one without subfolders, so some targets are missing.
- **The home screen page** (`ensureFolder()` in `src/network/html/HomeScreenPage.html`): when the list does not come, the
  page tries to make a folder that is there, and shows the error of that instead of the real one.

Both were found in the review of #1395, which makes the upload and the listings themselves say so. Next step: the same
second try as the upload has, then a line in the dialog.
