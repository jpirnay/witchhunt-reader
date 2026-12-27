# Protected content (DRM)

Status: D1 (the reader opens protected books, #821), the listing the Adobe plugin needs (#828), D3 (`/api/crypto` for
the Adobe plugin, #857) and D2 (a protected book's cache enciphered at rest, #880;
[design/cache-cipher.md](../design/cache-cipher.md)) are merged and have run on devices. Open: a real Adobe account end
to end, three changes that are decided and not built (books from Adobe Digital Editions, the plugin's licence key
enciphered at rest, a protected book's covers kept plain), D2's device leads, and LCP: the client is in, the release key is not.

Owner decisions:
- Adobe ADEPT is supported. It is what Libby, Onleihe and the other loan services mostly use, and what shops such as
  Thalia sell as "Adobe DRM", so the Plugin Hub's `protected-content` plugin is meant to run here.
- No second library: decryption runs on our own `ZipFile` and our own uzlib inflate (`lib/InflateReader`), never on
  the SDK's vendored miniz or its own zip reader.
- `/api/files` lists folders as upstream does.
- `/api/crypto` runs the Adobe plugin's crypto on the device, on all boards, with the RSA private-key code the flow
  does not use cut away. The alternative, a JavaScript crypto library in the browser's plugin host (no firmware
  flash), was declined: it would be a second crypto implementation beside our wolfSSL.

## What is in master

Background for the items below. The endpoints are in [webserver-endpoints.md](../webserver-endpoints.md)
(`POST /api/book-key`, `POST /api/crypto`), the plugin side in [sd-plugins.md](../sd-plugins.md).

- D1 (#821): `ZipFile` decrypts beneath our uzlib (`METHOD_ENCRYPTED` stats, a registry of two protected archives),
  `lib/BookProtection` (`encryption.xml` into `<cache>/protect.bin`, AES on the chip's peripheral, Adobe's
  `aes128-cbc-uncompressed`), upstream's book key and device secret (`<book>.epub.key`, NVS `devid/secret`),
  `HalClock::loanNow()` (NVS `cptime/floor`), the reader's messages, `POST /api/book-key`, `deviceId`. Cost on the C3:
  +18,114 B flash, +312 B static RAM. The key and the plugin's licence (`<book>.epub.rights`, which it derives the key
  from again after a flash erase) move and go with their book (`SidecarFiles`, #858), as upstream's do.
  The loan floor rises only from a clock that came from NTP or the hardware RTC (or was saved from one), never from a
  hotspot client's browser time: NVS `halclock/clienttime` marks such a time until the next NTP sync, since it also
  reaches the RTC and the epochs saved at sleep. An NTP sync sets the floor to its own time, lowering one a wrong clock
  left in the future (`clock_authority::raisedLoanFloor()`, `loanFloorAfterNtp()`, test/clock_authority).
- #828: `/api/files` lists a dot folder named by its path whatever **Show Hidden Files** says.
- D3 (#857): `POST /api/crypto` (upstream's handler, #3114, on the SDK's `WolfsslCrypto`, only that file built:
  `lib/PluginCrypto`), `api.crypto` in the plugin host, wolfSSL with its RSA private-key paths, password-based
  encryption, 3DES and RC2 back in, and a source patch (`CROSSPOINT_SP_RSA_PUBLIC_ONLY` in `scripts/patch_wolfssl.py`,
  gated on wolfSSL 5.7.2) that keeps SP math's 2048 to 4096-bit RSA code for public-key operations only. Cost against
  master b1a0fe019: C3 +38,212 B flash, +8 B static RAM (map unchanged at 50 code and 44 rodata pages, 19.3 KB left in
  the last code page); X4 Pro +35,084 B. The Plugins page marks `protected-content` "partly runs here" and offers it.
- D2 (#880): [design/cache-cipher.md](../design/cache-cipher.md).

Measured on devices (records in `~/.local/state/witchhunt-device-backups/`, scripts in
`~/.local/state/witchhunt-work/protected-content/`):
- Reading (Moby-Dick chapter 1, the owner's settings): Adobe-shaped and LCP-shaped copies give the plain book's page
  dumps byte for byte on the X4 Pro and the X3, covers decrypt, a copy with no key shows its message. First open (the
  manifest) 2.3 s Adobe, 0.26 s LCP on the X4 Pro; 2.95 s and 0.37 s on the X3; a cached reopen about 60 ms. Chapter
  build as LCP 5.94 s against 5.88 s plain (X4 Pro); 4,631 ms Adobe, 4,499 ms LCP, 4,493 ms plain (X3), the X3's
  lowest free heap no lower than the plain book's.
- `/api/crypto` (`crypto_check.py`, every op against OpenSSL): 18 of 18 on the Murphy and on the X3. X3: RSA-1024
  `keygen` 0.54 to 0.88 s, `sign` 467 ms, `rsadec` 466 ms, `pubencrypt` to RSA-4096 153 ms, `pkcs12` (RC2 and 3DES
  bags) 225 ms, no watchdog reset, about 110 KB of heap free during the ops. TLS after the trim, through the relay, on
  both boards: `adeactivate.adobe.com` (ECDHE-RSA) and `raw.githubusercontent.com` verify (`insecure=0`).
- The plugin end to end against a mock ADEPT service (Murphy, `adept-mock/adept_mock.mjs`: the plugin's page in jsdom,
  its relay calls to Adobe's and the distributor's hosts answered in process, its download turned into an upload): 22
  checks pass. The device encrypts the sign-in to the authentication certificate, makes both key pairs and wraps their
  private halves, opens the RC2/3DES PKCS#12, signs Activate, InitLicenseService and Fulfill (each signature verified
  over the request's canonical SHA-1), unwraps the content key with `rsadec`, and the plugin stores it with the loan
  end. The loan opens on the reader, its pages byte-identical to the plain copy's.

Tools: `tools/make_protected_epub.py in.epub out.epub --key <hex> [--scheme lcp]` makes Adobe-shaped and LCP-shaped
books; the test books and their keys are in `~/.local/state/witchhunt-work/protected-content/`. Host tests:
`test/book_protection`, `test/cache_cipher`, `EpubProtectedPipelineTest`, `ZipEncryptedEntryTest`; web:
`plugin_host_test` (`api.crypto`), `plugins_catalog_test`. A device run leaves the device secret and probably the loan
floor in NVS; firmware that does not use them ignores both.

## Open

1. **A real account end to end.** Needs the owner's Adobe ID; Adobe's free sample eBook library still hands out `.acsm`
   loan tokens (fulfilled by DTS ByteBooks' content server), so no library card is needed. Only with the owner's go:
   an activation may take one of the account's device slots. What a real run settles:
   - the distributors' fulfilment hosts must chain to a root in our bundle (`lib/SecureNet/include/CrossPointRoots.pem`).
     A shop's or library's `.acsm` names its host (`operatorURL`), so this can be checked from the file alone, before
     any activation (Thalia, Onleihe, OverDrive: unknown yet);
   - whether Adobe's signing bundle needs 3DES (about 4.5 KB on the C3) as well as RC2;
   - an `aes128-cbc` entry whose plaintext is not a DEFLATE stream fails here (the manifest build, or an image's read);
     DeDRM's `ineptepub.py` takes such an entry as it is. How often real books do this is not known.
2. **Books downloaded with Adobe Digital Editions: support them (decided 2026-11-23).** Their licence is inside the
   EPUB (`META-INF/rights.xml`). The plugin derives a key only from a `<book>.epub.rights` beside the book, so such a
   book does not open until that file is there; fetching the `.acsm` again from the shop works today. Plan: the
   firmware writes `<book>.epub.rights` from the book's `rights.xml` when the book has none (a `ZipFile` read;
   `SidecarFiles` already moves the file with its book). The other route, the plugin doing it through `/download` and
   `writeFile`, would change Plugin Hub's code, not ours. Next step: where the firmware notices such a book (the
   protection's first open, which already reads `encryption.xml`, is the candidate) and a host test with an
   ADE-shaped book from `tools/make_protected_epub.py`.
3. **The plugin's licence key at rest: encipher it (decided 2026-11-23).** The plugin keeps the Adobe account's
   licence private key in plain base64 in `content.key` in its folder and reads it back with `/download`, so while
   File Transfer runs any client on the network can read it too, as on upstream. Decided: the key is enciphered at
   rest with ChaCha20 under a key bound to the device, as the cache is ([design/cache-cipher.md](../design/cache-cipher.md)),
   so `/download` hands any client only ciphertext that is useless off this device. To design: how the plugin then
   uses the key. The key only feeds `rsadec` in `POST /api/crypto`, so the device can decipher it there and the
   plaintext never leaves it; that changes upstream's plugin flow, and how it reaches the plugin is open.
4. **Covers of a protected book stay plain (decided 2026-11-23).** Today Home's covers and thumbnails of a protected
   book lie in its enciphered cache folder like everything else there, so a card moved to another reader shows the
   placeholder cover ([design/cache-cipher.md](../design/cache-cipher.md), "What stays plain"). Decided: the cover and
   thumbnails stay outside the cipher, as screenshots and `sleep_frame.bin` do. Next step: exempt the files
   `BookCache::isCoverImage()` names (the cover and thumbnail BMPs, the cached raw cover) from the folder rule in
   `HalStorage`, and decide whether covers an older build enciphered are made again.
5. **D2 leads, device work.** On the Murphy the plain copy built about 65 ms slower with #880 than without it,
   while the cipher never runs for it and the X3 shows no such difference (5,812 against 5,824 ms); code placement in
   the S3's flash cache is the guess, not proven. The C3's AES peripheral (D1 uses it, through `esp_aes`) was not
   tried as the cache cipher.

Renewing a loan needs the plugin host's job queue, which is not here: [plugins.md](plugins.md), the survey's
leftovers. Fetching the book again works.

## LCP

The client for Free-Ink's service (`lcp.freeink.org`) is in: loans from OPDS catalogs fulfilled, unlocked and opened
as protected books ([design/lcp-loans.md](../design/lcp-loans.md)). Open:

- The release key: enrolment needs one, and only builds that carry it borrow. Asked of Free-Ink whether this
  firmware's release builds may use the service; the key goes into the repository secret `FREEINK_LCP_RELEASE_KEY`.
- A loan end to end against the live service, on a C3 and an S3 board: nothing has run against it yet. The
  request bodies are JSON sent as `application/json`; upstream sends the same bodies as form-encoded.
- `/fulfill` on the C3: the answer comes without Range chunks, and a large EPUB's TLS records may not fit the heap
  with Wi-Fi up.
- Return and renewal (the license status document), OPDS authentication documents, indirect acquisition.

## What is kept elsewhere

The SDK fork branch `feat/content-protection-seams` (4e418ce, an injectable pull inflater and entry index for
`ProtectedBook`, on 36cdcc8, a GCC 15 fix for the ContentProtection host tests) is pushed but unused here; it is an
offer to Free-Ink.

## A book encrypted in another way counts as a plain one

Planned for: 2.61. `META-INF/encryption.xml` names how each file of a book is encrypted. The reader knows AES-128 and
AES-256 in CBC mode; any other method is passed over, as an obfuscated font is. A book whose chapters are encrypted in
another way is then opened as a plain one, and its chapters are read as they stand, encrypted. No message says that the
book is protected. Found by reading the code; not tried, and no such book was reported.

- Where: `EncryptionXmlParser::startElement()`, the `EncryptionMethod` element, and `probeManifest()`
  (`lib/BookProtection`).
- Next step: pass over only the two known ways to obfuscate a font (the IDPF's and Adobe's, `BookFonts.cpp`). With any
  other method on a chapter the book is protected and cannot be read here, and the screen says so. On a font or a
  picture alone it should still open. See with a test book what the screen shows today.

## Deleting and replacing a protected book has run with plain books only

A book's reading state is kept when its folder is written anew (#1370). That ran on a Murphy with unprotected books.
Next step: the same run with a book from `tools/make_protected_epub.py`.

## A card error while the key is read says the key is missing or another reader's

Planned for: 2.61. If the card gives an error while a protected book's key is read, the screen says that this reader has
no key for the book, or that the key is another reader's or damaged. Both texts send the reader to fetch the book again,
where opening it once more may do. Found by reading the code.

- Where: `bookkey::read()` (`lib/BookProtection/BookKey.cpp`) answers 0 for no key, a card error and a damaged key alike.
  `openBook()` (`BookSession.cpp`) then asks `Storage.exists()`, which is false for a card error too.
- Next step: read the key file so that an error is told apart from a missing file (`RecordFile::read()` or
  `Storage.lookUp()`), and show the text for a card error. A damaged key keeps the text it has.
