# Checks, for a build with the C3's Bluetooth LE pool ([ble_c3] in platformio.ini, lib/hal/HalBlePool.cpp), that the
# controller's OSI table in the IDF this build compiles has the layout the pool patches: OSI_MAGIC_VALUE 0xFADEBEAD,
# OSI_VERSION 0x0001000B, and _malloc, _malloc_internal and _free right after the first 27 function pointers. The
# firmware checks the magic and version again when the controller registers its table; this catches an IDF upgrade
# that moved the fields without changing the version, before it reaches a device. Stops the build on a mismatch.
import os
import re

Import("env")  # noqa: F821

EXPECT_MAGIC = "0xFADEBEAD"
EXPECT_VERSION = "0x0001000B"
EXPECT_BEFORE = 27
EXPECT_NEXT = ["_malloc", "_malloc_internal", "_free"]


def _fail(message):
    print("check_bt_osi: " + message)
    env.Exit(1)  # noqa: F821


def _check():
    platform = env.PioPlatform()  # noqa: F821
    idf = platform.get_package_dir("framework-espidf")
    if not idf:
        _fail("no framework-espidf package: the C3 BLE pool needs the rebuilt core (docs/design/c3-core-rebuild.md)")
        return
    path = os.path.join(idf, "components", "bt", "controller", "esp32c3", "bt.c")
    try:
        with open(path, encoding="utf-8", errors="replace") as source:
            text = source.read()
    except OSError as error:
        _fail(f"cannot read {path}: {error}")
        return

    magic = re.search(r"#define\s+OSI_MAGIC_VALUE\s+(0x[0-9A-Fa-f]+)", text)
    version = re.search(r"#define\s+OSI_VERSION\s+(0x[0-9A-Fa-f]+)", text)
    if not magic or magic.group(1).upper() != EXPECT_MAGIC.upper():
        _fail(f"{path}: OSI_MAGIC_VALUE is {magic.group(1) if magic else 'missing'}, the pool expects {EXPECT_MAGIC}")
        return
    if not version or version.group(1).upper() != EXPECT_VERSION.upper():
        _fail(f"{path}: OSI_VERSION is {version.group(1) if version else 'missing'}, the pool expects {EXPECT_VERSION}")
        return

    body = re.search(r"struct\s+osi_funcs_t\s*\{(.*?)\n\};", text, re.S)
    if not body:
        _fail(f"{path}: struct osi_funcs_t not found")
        return
    # One member per line: the two uint32_t fields, then function pointers, each named "(* _name)" or "(*_name)".
    members = re.findall(r"\(\s*\*\s*(\w+)\s*\)", body.group(1))
    if members[EXPECT_BEFORE:EXPECT_BEFORE + len(EXPECT_NEXT)] != EXPECT_NEXT:
        _fail(f"{path}: osi_funcs_t members {EXPECT_BEFORE}.. are {members[EXPECT_BEFORE:EXPECT_BEFORE + 3]}, "
              f"the pool expects {EXPECT_NEXT} (lib/hal/HalBlePool.cpp OsiHead)")
        return
    print(f"check_bt_osi: {os.path.relpath(path, idf)} OSI {EXPECT_VERSION}, _malloc at function {EXPECT_BEFORE}: ok")


_check()
