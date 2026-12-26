# Library loans (Readium LCP)

A book a library lends from an OPDS catalog as a Readium LCP license is borrowed through the Free-Ink LCP service
(`lcp.freeink.org`), as CrossPoint does since its PR #3629 (Justin Mitchell). The reader does no LCP key derivation
itself: the service does what a certified client would, and hands the reader the book's content key wrapped to the
reader's own key. From there the book opens as every protected book does (D1, `lib/BookProtection`, the
`<book>.epub.key` sidecar).

## The flow

1. **The catalog.** Both feed parsers take a link typed `application/vnd.readium.lcp.license.v1.0+json`
   (`OpdsAcquisition::LCP_LICENSE_TYPE`) as format `lcp`, saved as `.epub`, under any acquisition rel: a library's
   borrow link is the loan itself. The OPDS 2.0 parser otherwise takes direct rels only. The format picker labels it
   "EPUB (LCP)".
2. **The gate.** A build without a release key cannot enrol, so it offers no loan: the browser leaves the parsers'
   `offerLoans` off (`LcpClient::officialBuild()`), and a license reads as a type the reader does not open, as before
   loans existed. `downloadBook()` checks the key again before fetching anything; in a build without one that check is
   what lets the compiler drop the whole flow.
3. **The license.** Fetched with the catalog's login and TLS policy through a file under `/.crosspoint/`: a download
   comes in Range chunks on the C3's tight heap, and a file's size is known before it is read in (at most 32 KB, and
   only if the heap holds the block). `lcp::parseLicense()` takes the id, provider, profile and passphrase hint, and
   refuses a document without a content key or key check.
4. **Fulfilment.** The license is POSTed to `/fulfill`; the answer, the encrypted EPUB with the license inside, is
   written as the book (`HttpDownloader::postToFile()`, through `.part`). An answer that is not a ZIP is deleted. It
   lies under a free name at first: an earlier loan of the same book (`opdsOlderCopy()`) stays with its key until the
   new one is unlocked, since it may still be good. Then the new file and its key take its place (`keepOpdsLoan()`),
   and the reading place and bookmarks stay.
5. **Unlock.** `LcpClient::unlock()` enrols the reader if the service does not know it (`/enroll`: the X25519 public
   key and the release key give a device id), then POSTs device id, user key and license to `/unlock`. 401: enrol again,
   once. 403: wrong passphrase, asked again. 422: a license profile the service cannot open; the new file is deleted.
   200: the wrapped key is opened (`lcp::unwrapContentKey()`) and written beside the book with the loan's end.
6. **The passphrase.** The user key (SHA-256 of the passphrase) that last opened a loan from a library is kept per
   provider, so the next loan from it opens without asking; a 403 with it asks again. The prompt is the license's own
   hint. Cancelling keeps a first loan, locked; downloading it again asks again. Beside an earlier loan the new file
   goes instead (`dropOpdsLoan()`), as it does after a failed unlock and when the screen is left at the passphrase.
7. **The cover** comes once the loan opens.

## Keys

- **The device key** is X25519, derived from the device secret (NVS `devid/secret`, D1) as
  `sha256("lcp-device-key:" || secret)`, clamped, and never stored: `lcp::deviceKeyPair()` makes it again for each
  unlock. Upstream stores a random key, obfuscated, on the card. A flash erase makes a new secret, so a new key pair,
  and the stored enrolment no longer matches the public key: the reader enrols again. Book keys are wrapped with the
  same secret, so they go with it too, as for every protected book.
- **The unwrap** is the service's scheme: `shared = X25519(device private, epk)`, `kek = HKDF-SHA256(shared, salt
  empty, info "lcp-key-wrap")`, `key = AES-256-GCM(kek, iv, ct, tag)`. The primitives are the SDK's `WolfsslCrypto`
  (`lib/PluginCrypto`, already linked for `/api/crypto`), behind the SDK's `Crypto` interface, so the host tests run
  them on OpenSSL. Two of wolfCrypt's rules are the reader's to meet: it refuses a peer key with the top bit set (RFC
  7748 says to ignore it, so the reader clears it), and as built here (no `WOLFSSL_ECDHX_SHARED_NOT_ZERO`) it returns
  an all-zero secret for a low-order key, which the reader refuses: whoever sends one knows that secret and could wrap a
  key the GCM tag accepts.
- **`/.crosspoint/lcp.json`** (`LcpStore`, [file-formats.md](../file-formats.md)) holds the enrolment and the user keys,
  obfuscated as the other credential files are; the web file endpoints refuse it.
- **The release key** comes from the repository secret `FREEINK_LCP_RELEASE_KEY`, set as a define by the release and
  release-candidate workflows. Without the secret a release build carries no key; so does every self-built firmware.

## What the service sees

The license (with the provider's encrypted content key and key check), the user key, the device's public key and
device id, and the release key. Never the catalog's login or address.

## Cost

C3 (`default`), with a key: +11,738 B flash against the OPDS 2.0 branch it builds on, no static RAM. Without a key LTO
drops the flow behind the gate (+1,328 B). X25519, HKDF and AES-GCM were in the image already.

## Limits

- No OPDS authentication documents, OAuth or indirect acquisition (a borrow link that leads to an OPDS entry rather
  than a license): libraries that need those are not reached.
- No return or renewal (the license status document). A loan ends when its key's end passes.
- `/fulfill` and `/unlock` go over `HttpDownloader::request()`, which has no Range chunks: on the C3 with Wi-Fi up, a
  large EPUB's 16 KB TLS records may not fit the heap. Upstream has the same shape.
