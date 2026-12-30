# Web handlers and pages each have their own helpers

Part of [Code quality clean-up](../code-quality-clean-up.md). Planned for: after 2.60, not picked yet.

**Open.** Each handler of the web server checks a JSON body and answers an error by hand. The pages carry their own
copies of small helpers (`escapeHtml`, sizes, `getJson`). Only three of the pages know that the reader answers 503 when
memory is short, and try again.

**Why it matters.** On an X3 or X4 a page that does not try again shows an error for what would work a second later.

**Where.** `handlePostSettings()`, `handlePostWifiNetwork()`, `handlePostOpdsServer()` and others in
`src/network/CrossPointWebServer.cpp`; the pages in `src/network/html/`.

**Size and risk.** About 430 lines less, in three PRs. Low risk.

**Next step.** `readJsonBody()` and `sendError()` in the server; two shared files in `src/network/html/shared/`, one for
helpers and one for requests, taken in page by page.
