# Licences of the firmware

**The source code of this project** is under the MIT License ([`LICENSE`](../LICENSE)), except the parts that name
another licence in their own files or in [`CREDITS.md`](../CREDITS.md).

**A firmware file (`firmware*.bin`, `full-install-*.bin`) as a whole is passed on under the GNU General Public License,
version 3** ([`GPL-3.0.txt`](GPL-3.0.txt)). It contains libraries that ask for it:

| Part of every firmware | Licence | Text |
|---|---|---|
| wolfSSL 5.7.2 (TLS and cryptography) | GPL-2.0-or-later | [`GPL-3.0.txt`](GPL-3.0.txt) |
| Arduino core for the ESP32 | LGPL-2.1-or-later | [`LGPL-2.1.txt`](LGPL-2.1.txt) |
| arduinoWebSockets 2.7.3 | LGPL-2.1-or-later | [`LGPL-2.1.txt`](LGPL-2.1.txt) |
| ESP-IDF, NimBLE-Arduino | Apache-2.0 | [`Apache-2.0.txt`](Apache-2.0.txt) |

In releases after 2.60 the firmware of the LilyGo T5S3 Pro also contains epdiy's waveform tables, under the LGPL-3.0
([`LGPL-3.0.txt`](LGPL-3.0.txt)). Its display driver SQUID, itself under the MIT License, sends them to the panel.

Version 3 and not 2, because the Apache License 2.0 is compatible only with version 3. The MIT, BSD and zlib licensed
parts, with their authors, are in `CREDITS.md`. A part that only some boards contain says so there.

You may use, study, change and pass on the firmware. If you pass on a firmware file, changed or not, pass on its source
under the same terms, and these texts with it. There is no warranty.

## Source of a firmware file

- **A release** is built from the tag of the same name in <https://github.com/jpirnay/witchhunt-reader>, by
  `.github/workflows/release.yml`. A pull request's build is built from the commit its comment names.
- **The SDK** is the commit of <https://github.com/jpirnay/freeink-sdk> that `freeink-sdk` points at in that tag. GitHub's
  "Source code" archives leave it out: clone with `git clone --recursive --branch <tag>`.
- **The libraries and the toolchain** are pinned in `platformio.ini`, which names where PlatformIO fetches each one from.
  What the build changes in them is in `scripts/patch_*.py`.
- **To build and install a changed firmware**, also one with another version of these libraries:
  [`docs/contributing/getting-started.md`](../docs/contributing/getting-started.md). The boards are not locked and need
  no key.

## Files that are not in the firmware

- The Hungarian hyphenation pack (`assets/sd-fonts/Hyphenation-Hungarian`) is under the GNU GPL, version 2
  ([`COPYING`](../assets/hyphenation-patterns/hu/COPYING)); its source is
  [`assets/hyphenation-patterns/hu`](../assets/hyphenation-patterns/hu/README.md).
- Fonts and the other hyphenation packs: `CREDITS.md`.

`scripts/licence_texts.py` puts this page, `CREDITS.md` and the texts into one `LICENSES.txt`, which every release and
the web flasher carry beside the firmware files.
