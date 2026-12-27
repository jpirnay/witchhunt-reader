# The web page sends all paths to delete at once

Part of [Lists that stop or are held whole](../lists-from-the-card.md). Planned for: 2.61.

**What is open.** Deleting several files in the File Manager sends one request with every path in it. The reader holds
the request's text, the text once more as an argument, and the parsed JSON, with Wi-Fi up.

**Why it matters.** Wi-Fi leaves an X3 or X4 little heap. A few hundred files with long names are tens of KB of request.
What happens at the limit was not measured: the web server may refuse the request, or the parse may fail with "Invalid
paths format"; in both cases nothing is deleted.

**Where.** `confirmDelete()` in `src/network/html/FilesPage.html` (`paths=` with all files);
`CrossPointWebServer::handleDelete()`, which answers with one text for the whole list.

**What was tried.** Nothing yet. Folders go one a request already (`recursive=1`), because a long one is answered 202
and asked for again.

**Next step.** Let the page send the files in batches of about 20 and add up the answers; Stop then also works between
batches. No change to the firmware's side, so an older page and scripts that send one long list keep working. A case for
`test/web/` with more files than a batch holds.
