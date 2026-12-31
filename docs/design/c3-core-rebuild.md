# The C3 core rebuild and its trim — design

> **Status.** Shipped for every ESP32-C3 env (X4 and X3: `default`, `gh_release`, `gh_release_rc`, `slim`, the
> `bench*` envs). The S3 envs keep pioarduino's prebuilt core. Config: `[firmware_tuned]` in `platformio.ini`.
> Scripts: `scripts/patch_pioarduino_cache.py` (the per-chip cache), `scripts/iram_budget.py` and
> `tools/iram-budget/` (the linker script generated against the rebuilt libraries),
> `scripts/patch_arduino_ble_controller.py` (the flash-only Bluetooth controller's archive).

## What it is

pioarduino links the Arduino core's ESP-IDF libraries prebuilt, compiled with Espressif's default configuration. An
env with `custom_sdkconfig` makes it rebuild those libraries from source with the options given there
(`builder/frameworks/arduino.py`, platforms 55.03.311 to 61.04.00: only `custom_sdkconfig` sets the rebuild flag;
`custom_component_remove` applies only inside the rebuild). Until this change `[firmware_tuned]` spelled the option
`custom_sdk_config`, so every C3 build linked the prebuilt core and none of the block's options took effect.

The options, grouped (`platformio.ini` has the reason for each):

- **Task stacks** (ours, July 2026): esp_timer 8,192 → 4,096 B, the FreeRTOS timer service 4,096 → 2,560 B.
- **Network features the firmware never turns on** (CrossPoint #4212, Arthur Tazhitdinov): IPv6, PPP, IPv4 NAT and
  forwarding, Wi-Fi FTM, 802.11k/v/r and MBO, the hotspot's WPA3 and SAE-PK, mDNS browsing, protocomm security 1 and 2.
- **Ours on top of #4212**: enterprise (EAP) Wi-Fi and the GCMP cipher. No screen asks for an EAP identity, and
  Arduino's WiFi library compiles its EAP calls only with the option set.
- **mbedTLS** (#4212): Camellia, every curve but P-256, SHA-384 and SHA-512. mbedTLS serves only Wi-Fi crypto; TLS is wolfSSL.
- **mbedTLS's table of persistent keys** (ours, with ESP-IDF 6, which starts the PSA crypto at every boot): 32 → 1 entry,
  a definition in the ESP-IDF's `mbedtls/esp_config.h` put there by `scripts/patch_pioarduino_cache.py`, because no
  Kconfig option sets it. Nothing in the firmware stores a key there.
- **Arduino wrappers the firmware never includes** (CrossPoint #3857, Uri Tauber), and the unused components
  (cloud, Zigbee, Modbus, modem) removed from the rebuild.
- **The Bluetooth LE controller** (ours, 2026-11-29), the one the C3's BLE remote will start
  (`docs/future_work/ble-keyboards.md`), as `spike/ble-c3-rebuild-gate` measured it on the X3:
  - `CONFIG_BT_CTRL_RUN_IN_FLASH_ONLY=y`: the controller's code in flash instead of ROM and IRAM. It needs
    `libbtdm_app_flash.a`, which pioarduino's prebuilt link list does not name:
    `scripts/patch_arduino_ble_controller.py` (CrossPoint #3785, Tuan Q. Nguyen with Justin Mitchell) swaps
    `-lbtdm_app` for it from the IDF package and drops the three BT ROM linker scripts that a flash-only IDF build
    leaves out. It stops the build when the core's sdkconfig lacks the option, the archive is missing or the link list
    names no `btdm_app`.
  - NimBLE as a central for one HID remote, #3785's `[ble_page_turner]` sizes: no peripheral or broadcaster role, one
    connection, four bonds, a 23 B MTU, a 4 KB host task, 12 + 12 message blocks, 8 ACL buffers.
  - The controller cut down for that central: two activities (a scan and the link), a 20-device scan-duplicate cache
    without the mesh filter, advertising-report flow control at 50 with a loss threshold of 10, no advertising, no
    direct test mode. Up alone at Home on the X3 it took 27.1 KB of heap, against 30.4 KB with #3785's four activities
    and the IDF's defaults for the rest.

  The keys live in `[firmware_tuned]` and not in one env: the core is rebuilt once per chip from the env's
  `custom_sdkconfig` plus the component lists (`scripts/patch_pioarduino_cache.py`, `<chip>/sdkconfig.crosspoint`), so
  two C3 envs that asked for different sets would rebuild the core in turn.

Kept on purpose: WPA3-SAE, H2E and OWE for joining networks; P-256 and ECDSA; the `network_provisioning` component (Arduino's WiFi library
includes its headers). `[base]` still keeps `lib_ignore = BLE` (excluding Arduino's Bluedroid wrapper), while
`[ble_c3]` sets `-DFREEINK_CAP_BLE_HID_HOST=1` and links `BleKeyboardHost` and `NimBLE-Arduino` in `default`,
`gh_release`, and `gh_release_rc` (only `slim` and `bench*` omit BLE).

Every option was checked in the generated `framework-arduinoespressif32-libs/esp32c3/sdkconfig` against the prebuilt
one (platform 61.04.00 puts the chip's prebuilt `sdkconfig` back when the rebuild ends; the generated one stays as
`framework-arduinoespressif32-libs/sdkconfig`): the values that differ are the options above, their dependents (`WPA_*`, `PPP_SUPPORT`, the removed components'
own keys) and the flash mode and size, which now follow the board (DIO, 16 MB) instead of the lib builder's QIO, 4 MB.

## Measured

Builds, 2026-11-27, master cf5992f90 against this change, same worktree:

| | `default` master | `default` rebuilt | delta | `gh_release` delta |
|---|---|---|---|---|
| `Flash:` | 6,160,751 | 6,015,995 | **−144,756** | −144,976 (6,024,479 → 5,879,503) |
| `RAM:` (static) | 60,636 | 57,540 | −3,096 | −3,112 |
| `.iram0.text` | 70,190 | 70,250 | +60 | |
| `.dram0.bss` | 42,016 | 38,960 | −3,056 | |

Master built in a second worktree with this change's PlatformIO core (6.1.19) came to 6,160,951 B (`default`) and
6,024,703 B (`gh_release`): −144,956 and −145,200 B against it. Between worktrees, the library folders' hashed names
change the link order, and with it a few hundred bytes of call relaxation; the compile commands are otherwise identical.
The S3 envs' compile commands are identical to master's, and the T5S3 image is byte-identical but for its timestamps.

The flash comes out of `liblwip.a` (−53 KB of text), `libwpa_supplicant.a` (−30 KB), `libmbedcrypto.a` (−28 KB with
rodata), `libnet80211.a` (−11 KB), mDNS (−7 KB) and the merged string pool (−5 KB). At one font-cache MMU page per
64 KB of app, that is about two pages back on the C3.

X3 (70:AF:09:5F:8A:84), both builds in app1, free / largest block from `CMD:STATE` and the session-end lines:

| | master | rebuilt | delta |
|---|---|---|---|
| Home after a boot (three boots, identical) | 70,844 / 51,188 | 79,584 / 61,428 | +8,740 / +10,240 |
| `/test/alice-illustrated.epub`, spine 3 page 2 | 63,828 / 57,332 | 72,688 / 61,428 | +8,860 / +4,096 |
| KOReader Sync, before the TLS handshake | 78,628 / 69,620 | 89,256 / 61,428 | +10,628 / −8,192 |
| KOReader Sync, lowest free during the handshake | 66,828 | 77,556 | +10,728 |
| File Transfer on the home network (`/api/status`) | 109,624 / 69,620 | 120,108 / 114,676 | +10,484 / +45,056 |
| Hotspot (`/api/status`) | 104,204 / 98,292 | 114,064 / 106,484 | +9,860 / +8,192 |

So about +9 KB of heap at every boot: 3.1 KB of static RAM and 5.6 KB of the two stacks. The largest block before a
TLS handshake came out 8 KB smaller, still far above the 26,624 B the handshake asks for; elsewhere it grew.

Run on the rebuilt build, all passed: Wi-Fi join (WPA2, 3.0 s), `/api/status` by IP and by `crosspoint.local`, a
1 MiB upload and download over HTTP twice (byte-identical; 215 against 216 KB/s up, 663-676 against 684-688 KB/s
down), KOReader Sync authentication (TLS 1.3, P-256), NTP via Clock settings, the hotspot joined from a Linux host
with a 1 MiB round trip (140 against 142 KB/s up, 231 against 248 down, one run each). The X4 did not run it.

### The Bluetooth options (2026-11-29)

Master 3dd228856 against this change, one worktree and one core directory, the change's core rebuilt there:

| | `default` master | `default` with BT keys | `gh_release` master | `gh_release` with BT keys |
|---|---|---|---|---|
| `Flash:` | 6,018,171 | 6,018,171 | 5,881,993 | 5,881,993 |
| `RAM:` (static) | 57,532 | 57,532 | 56,892 | 56,892 |
| `.iram0.text` | 70,248 | 70,248 | 70,248 | 70,248 |
| left in the 6,553,600 B slot | 535,429 | 535,429 | 671,607 | 671,607 |

The image does not change until BLE code links: `.iram0.text`, `.flash.text` and `.dram0.data` are byte-identical to
master's, `.flash.rodata` differs in the `__TIME__` strings alone. `gh_release`, `gh_release_rc` and `slim` built
next on the same core, with no rebuild between them. The map loads `libbt.a` and `libbtdm_app_flash.a` (from the IDF
package) and takes no member from either; the ELF's symbol table loses the 868 absolute symbols of the dropped BT ROM
scripts and gains none. The generated sdkconfig differs from master's only in the keys above and their dependents (NimBLE's GATT
services, gone with the peripheral role; its ACL buffer count, which follows the transport's); no Wi-Fi, coexistence
or PHY key changed. The rebuilt `sections.ld` is master's but for its build path: the C3's controller fragment
(`components/bt/controller/linker_rw_bt_controller.lf`) has no flash-only branch, so
`ld/esp32c3-iram-budget/sections.ld`, regenerated, came out byte-identical. The S3 is untouched: the X4 Pro's `Flash:`
6,195,521 and `RAM:` 92,260 match master's, and so do its loaded sections, byte for byte.

## ESP-IDF 6.1.1 (pioarduino 61.04.00, 2026-12-31)

The options were checked one by one against ESP-IDF 6.1.1's Kconfig and the rebuilt `sdkconfig`. What changed:

- **Gone**: the curves `SECP192R1`, `SECP224R1`, `SECP192K1` and `SECP224K1` (mbedTLS 4 has none of them), and
  `GCM_SUPPORT_NON_AES_CIPHER`, which was kept for ARIA-GCM.
- **New**: `CONFIG_MBEDTLS_SHA384_C=n`, because SHA-384 no longer follows SHA-512.
- **Held at the old value**: NimBLE's first message pool (`MSYS_1_BLOCK_SIZE` 256; the new core has 512) and its L2CAP
  channels (`L2CAP_COC_MAX_NUM` 0; the new core has 1). The S3 boards link the prebuilt core, so
  `scripts/s3_nimble_psram.h` does the same for them.
- **FreeRTOS and the ring buffers** are in flash by the core's own default; `tools/iram-budget/SAFETY.md` has what is
  kept in IRAM and why.

## What it does not do

- **The Wi-Fi IRAM options were already off.** The prebuilt C3 core has `CONFIG_ESP_WIFI_IRAM_OPT` and
  `CONFIG_ESP_WIFI_RX_IRAM_OPT` unset, so the "25-30 KB" that `[firmware_tuned]` used to promise for them was in every
  build already. The block's old total of 32-37 KB was never measured; +9 KB is.
- **ROM libc** (`CONFIG_LIBC_OPTIMIZED_MISALIGNED_ACCESS=n`, CrossPoint #3397 with its link fix-up
  `patch_arduino_rom_libc.py`): measured at 840 B of IRAM. Left out: it swaps the `memcpy`/`memmove`/`memcmp`/`str*`
  family for ROM versions that are slower on misaligned data, in our glyph and framebuffer paths, unbenchmarked.
- **The old `sdkconfig.defaults`.** The repository tracked one (2026-04 to 06: interrupt watchdog 10 s, mbedTLS TLS
  buffers, a 2,440 B TCP send buffer, a 16-entry TCP/IP mailbox). With the prebuilt core it was never read; the
  rebuild overwrites it with its generated file. It is untracked now (`.gitignore` has `/sdkconfig.*`) and its
  settings are not carried over: each would change behaviour that has run unchanged since.
- **The S3 boards.** Their envs extend `base`: the rebuild omits the prebuilt TinyUSB component graph that USB Drive
  links against (`docs/usb-mass-storage.md`), and every S3 board we ship has USB Drive. Their images are unchanged.

## Working with it

- **First build of an option set** rebuilds the core: under a minute on 32 cores with the IDF objects already in the
  build cache (2026-11-27), 28-38 min in the 2026-09-10 trial. A cold CI runner pays it once per cache key. `scripts/patch_pioarduino_cache.py` (CrossPoint #3242, #4214) keeps the
  result per chip: it patches the platform's `arduino.py` so that "a custom core is installed" is decided per chip
  (`<chip>/sdkconfig.orig`), and records each chip's request in `<chip>/sdkconfig.crosspoint`. An S3 build then
  leaves the C3 core alone. The CI cache keys hash the script.
- **A change of options changes the core's `sections.ld`.** `scripts/iram_budget.py` compares its sha256 with the
  one `ld/esp32c3-iram-budget/sections.ld` was generated from and stops the build. Regenerate with
  `tools/iram-budget/gen_sections_ld.py` (its docstring), then build again. Its `--check` reproduces the rebuilt core's
  file line for line. Both leave two things out of the hash (`source_text` in the generator, which the hook calls):
  the file's `Generated from:` line, which in a rebuilt core names the `.pio` directory of the build that made it, so
  it differs per worktree and per CI runner; and empty lines. A core rebuilt on Windows has an `sdkconfig.h` with CRLF
  line ends, and the template's preprocessing (`-C` keeps comments) breaks each line of that header's comment twice:
  its `sections.ld` has three more empty lines than Linux's and is otherwise the same (2026-12-01, `default`).
- **The rebuild run itself is not checked.** pioarduino's hybrid compile sets `ARDUINO_LIB_COMPILE_FLAG=Build`,
  compiles the IDF libraries with the prebuilt core still installed, copies them in, and links the firmware in a child
  `pio run`. `scripts/iram_budget.py` stands aside in that outer run (on a cold cache its check would stop the rebuild
  before it starts, as on the first CI run of #950) and checks the child, which links against the rebuilt core. A cold
  `pio check` takes the same outer run and analyses our sources with the project's flags (from pioarduino's
  integration dump).
- **A rebuild on top of an earlier one gave a slightly different core** (until 2026-12-31): a few compiler-made function
  names in `sections.ld` (`prvInitialiseNewStreamBuffer` with or without `.isra.0`) and 80 B of flash. pioarduino first
  has ninja make the generated sources, and ninja builds many of the IDF archives on the way; SCons then builds them
  again, with this project's `build_flags` in them (`-fno-ipa-sra` among others). With its records of an earlier
  rebuild in `.cache/`, SCons took ninja's archives for its own (their members are named `*.c.obj`, not `*.c.o`).
  `scripts/patch_pioarduino_cache.py` deletes those records before a rebuild, so every rebuild gives the core a fresh
  checkout and CI build. A CI check that fails names the sha it found.
- **A worktree on an older branch** (no `custom_sdkconfig` for the C3) that builds a C3 env next makes pioarduino
  reinstall the whole framework, about 1 GB, and the next build of this branch rebuilds the core. That is pioarduino's
  own reinstall path. To work on both without that, give one of them its own core directory
  (`PLATFORMIO_CORE_DIR`) with its own copy of the platform and the three framework packages.
- **The penv's PlatformIO core must be the outer one's version** (6.2.2; pioarduino 61.04.00 needs 6.2.0 or later).
  The rebuild runs a nested `pio run` from `~/.platformio/penv`; when the two cores want different `tool-scons`
  versions it fails at once with `No module named 'SCons.Tool.FortranCommon'` (seen with 6.1.19 outside and 6.2.0 in
  the penv). CI pins it (`ci.yml`, "Pin pioarduino core inside the platform penv").
- **An interrupted rebuild** can leave `.dummy/`, `CMakeLists.txt`, `sdkconfig.default`, `sdkconfig.defaults`,
  `managed_components/` and `dependencies.lock` in the project; delete them and `.pio/build/<env>`.
- **The fast C3 bootloader** (`bootloader/esp32c3/`) stays valid: the rebuild keeps the core's ESP-IDF version, which is
  all `scripts/c3_bootloader.py` requires, and changes nothing the bootloader shares with the app.
- **`lib_ignore = BLE` does not take `bt` out of the rebuild.** It drops the component from the rebuild run's own link
  (`[ESP-IDF] Ignoring components based on lib_ignore: bt`, platform 61.04.00 `builder/frameworks/espidf.py:3067`)
  and its 56 include paths from the Arduino build (`[ComponentManager] Ignored library: bt`). The rebuild still
  compiles every component (each library is a dependency of the project's linker script, `espidf.py:3038-3039`) and
  copies every archive into the core (`copy_idf_component_archives()`), so `libbt.a` follows the Bluetooth keys whichever C3 env
  builds first: after this change's rebuild `libbt.a` was new, and its `ble_svc_ans.c.o` (a GATT service of the
  peripheral role) held no symbols. A BLE build needs the include paths back: a library in `lib_deps` whose name says
  BLE or NimBLE keeps them (`component_manager.py:682-707`), as `[ble_s3]` does.
