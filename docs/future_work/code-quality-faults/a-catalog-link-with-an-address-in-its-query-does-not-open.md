# A catalog link with an address in its query does not open

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: after 2.60, not picked yet.

**Open.** A link in a catalog such as `/opds/search?next=https://example.org/` is taken for a full address because it
holds `://`, and is used without the server's name. The request fails. Found by reading the code (2026-12-27); not seen
on a reader.

**Why it matters.** Rare: it takes a catalog that puts an address into a query as it is.

**Where.** `UrlUtils::buildUrl()` (`src/util/UrlUtils.cpp`); `ensureProtocol()` asks the same way.

**Next step.** Look for a scheme at the start only: `://` before the first `/`, `?` or `#`. With host tests.
