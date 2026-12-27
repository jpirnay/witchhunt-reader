# Some catalogs with a login offer no search

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: 2.60 or 2.61, not decided
yet.

**Open.** The reader fetches a catalog's search description without the login. A catalog that asks for the login there
too answers 401, which is only logged, and the search row is missing. Found by reading the code (2026-12-27); not seen
on a reader.

**Why it matters.** The search cannot be reached in such a catalog. Everything else in it works.

**Where.** `OpdsBookBrowserActivity::fetchOsdTemplate()` (`src/activities/browser/OpdsBookBrowserActivity.cpp`). The
feed, the book, the covers and the licence all use `loginFor()`.

**Next step.** Use `loginFor(osdUrl)` there as well. Try it with a catalog that protects the description.
