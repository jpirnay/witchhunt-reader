# Audio playback (the Murphy's headphone jack, Bluetooth)

Status: **decided 2026-12-31: not now.** [SCOPE.md](../../SCOPE.md) rules out audio players and audiobooks, and stays as
it is. This page keeps what an investigation found, so that nobody measures it again. No firmware code was written, and
nothing below has played a sound on a reader.

The occasion was [CrossFade](https://github.com/crossfade-reader/crossfade-reader) (read at `e9ba7e241`, 1.0.2), a
CrossPoint fork that plays music, audiobooks, podcasts and radio over USB-C and Bluetooth LE Audio. We have two possible
outputs for the same player: the Murphy M3's headphone jack, and Bluetooth on the S3 boards. The X3 and X4 are out:
CrossFade's audio needs an ESP32-S3 with PSRAM.

In short: the jack is a medium piece of work and fits in the Murphy's flash without AAC. Bluetooth is a large one, fits
no board today, and does not work with ordinary Bluetooth headsets.

## What it costs in flash

Measured 2026-12-31 by linking CrossFade's sources into our `murphy` env (master `80876b1a9`, with link-time
optimisation). Each row is what it adds to the row above it. No player screens are included.

| Part | Flash | Static internal RAM |
| --- | ---: | ---: |
| Player core: MP3 and FLAC decoders, playback speed, tags, music index, engine, I2S output with the codec's setup | 133,108 B | 3.8 KB |
| Bluetooth LE Audio: the link and the LC3 encoder | 343,352 B | 18.8 KB, 7.3 KB of it IRAM |
| AAC (`.m4a`, `.m4b`): Espressif's `esp_audio_codec` | 119,268 B | 1.8 KB, all IRAM |

- FLAC is 40 to 57 KB of the first row (its named functions in the linked image, its object file on its own).
- The screens are an estimate: 20 to 40 KB. For comparison, in the same image the file browser's own functions take
  26.9 KB, the OPDS browser's 14.6 KB and the weather screen's 7.3 KB.
- CrossFade's `CF_DEV_TOOLS` was off, so its radio and its Wi-Fi beside the earbuds are not in the Bluetooth row.

What each board has left of its 6,553,600 B slot, from CI's development builds of the same commit (the `Flash:` line;
the image file is about 5 KB larger):

| Board | Free |
| --- | ---: |
| Murphy M3 | 244,695 B |
| LilyGo T5S3 | 270,483 B |
| BOOX Picco | 291,131 B |
| X4 Pro | 302,887 B |
| EEGO A4 | 310,091 B |
| X4 Classic | 355,062 B |

So on the Murphy the player core and screens fit, and AAC on top does not: core and AAC are 7,681 B over before any
screen. The core and Bluetooth together are 476,460 B (about 10 KB of that is the I2S driver, which Bluetooth does not
need), so every board is over by more than 100 KB before any screen. CrossFade's own images are over 10 MB.

## The Murphy's headphone jack

**Hardware.** An ES8388 codec on the touch panel's I2C bus, fed over I2S (`MURPHY_AUDIO` in the SDK's `BoardConfig.h`).
The jack is the only output: no speaker, no amplifier. The SD card is on SDMMC and does not share a bus with the panel.

**What exists.** The SDK's `AudioManager` sets the codec up, sets its volume and plays WAV files. As far as we know its
I2S path has never run on a Murphy, so whether it sounds right is the first thing to find out. Our firmware only powers
the codec down at boot (`AudioManager::parkCodec()`, called in `lib/hal/HalPowerManager.cpp`).

**What can be taken over.** CrossFade is under the MIT licence. Its `lib/AudioCore` (decoders, tags, index, resampling)
and `src/audio/AudioEngine.cpp` compiled in our tree with one changed clock call. It has no I2S output:
`src/audio/AudioOutput.cpp` is a shared half (ring buffer, fades, feeder) and a USB half, and the USB half is what an
I2S output replaces (about 110 lines in the measurement).

**What has to be built.**

- The screens: choosing a file, the player, a sleep timer, and the position kept per file.
- Playback that holds off light sleep and the lower CPU clock, and that ends cleanly at deep sleep, USB Drive and the
  restart after Wi-Fi.
- `HalI2cBus::Lock` around the codec's register writes: `AudioManager` takes no lock, and touch uses the same bus.
- A deep buffer in PSRAM. CrossFade holds 8 s, because a book's own card access kept its decoder waiting for 2.5 s.

**Next step, if it is taken up.** Play one WAV file through `AudioManager` on a Murphy, then the player core with MP3
only. Add FLAC when there is a wish for it.

## Bluetooth

**Ordinary headsets cannot work.** The ESP32-S3 has no Bluetooth Classic, which is what most headsets use for music.
Only devices with LE Audio can play, and some need it switched on in their maker's app first. CrossFade's users report
[JBL Live Flex 4](https://github.com/crossfade-reader/crossfade-reader/issues/3) and
[B&W Px8 S2](https://github.com/crossfade-reader/crossfade-reader/issues/6) playing, and
[Sony WF-1000XM6](https://github.com/crossfade-reader/crossfade-reader/issues/5) not playing yet (one earbud connects at
a time). Headphones that are one device with two channels get a mono mix.

**How CrossFade does it.** The S3's controller has no isochronous channels, which LE Audio needs. CrossFade adds them in
application code: it calls into Espressif's closed controller library through its internal function tables and ROM
routines, and schedules the radio packets itself (`src/leaudio`, about 15,000 lines, with a good `README.md`). This is
tied to one exact library, checked by its SHA-256 at build time; with any other, its radio refuses to start. The S3
library (`libbtdm_app.a`, `513488f0…`) is the same file in the ESP-IDF 5.5.5 core we build with and in the 6.1.1 core.

**What it costs besides flash.**

- Internal RAM: the static 18.8 KB above, about 19.5 KB more while the link is up, and CrossFade starts no stream with
  less than 20 KB free or no free block of 8 KB. How much our S3 boards have free with a book open was not measured.
- CPU: CrossFade's logs give 3.7 to 3.9 ms of encoding per earbud for each 10 ms of sound at 240 MHz. Two earbuds are
  about three quarters of one core, before decoding, and the clock cannot go down while it plays.
- The Bluetooth remote and the earbuds cannot run together there. In the form measured here, Wi-Fi ends the link too.
- Our link-time optimisation: the link has interrupt code in IRAM, and LTO can pull flash code into such functions
  ([../design/lto.md](../design/lto.md)). It would have to be a library in `custom_lto_exclude`, or be checked.

**What would have to change first.** Flash: more than 100 KB on the board with the most room, and more on the others.
Without FLAC, without the link's diagnostic texts (about 78 KB of string literals in the sources) and without the LC3
tables for sample rates it does not use, it might come close to fitting; that was not tried. The larger levers are in
[font-flash.md](font-flash.md).

## AAC's licence

CrossFade's AAC decoder is Espressif's prebuilt `esp_audio_codec`, which its licence allows for Espressif chips only.
Our firmware files as a whole are under the GPL-3.0 ([LICENSES/README.md](../../LICENSES/README.md)), and a limit of
that kind does not look compatible with it. AAC would need another decoder, whose size nobody has measured. The other parts raise no such question:
minimp3 (CC0), dr_flac (public domain or MIT-0), Sonic and liblc3 (Apache 2.0).

## Not looked at

USB-C audio. CrossFade plays to wired USB-C earphones and has run that on the Picco. It needs the USB host stack, which
takes the port away from the serial log and USB Drive until a restart. Its flash cost here was not measured.
