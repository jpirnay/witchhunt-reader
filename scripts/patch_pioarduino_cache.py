"""Keep pioarduino's rebuilt Arduino core per chip, so a C3 build and an S3 build do not undo each other.

Ported from CrossPoint Reader: #3242 (Uri Tauber, the per-chip cache check) and #4214 (Arthur Tazhitdinov, the
component lists in the cache key).

pioarduino (55.03.311 to 61.04.00) decides "a custom core is installed" from one global file. An env without
custom_sdkconfig (every S3 env here: USB Drive needs the prebuilt TinyUSB) then reinstalls the whole framework, about
1 GB, and the next C3 build rebuilds its core again. This pre: script patches the platform's
builder/frameworks/arduino.py on disk so that the check is per chip (<chip>/sdkconfig.orig), and keeps the request
each chip was rebuilt for in <chip>/sdkconfig.crosspoint: an unchanged request reuses that chip's libraries, a changed
one rebuilds only that chip.

It also cuts one table of the rebuilt core that has no Kconfig option (PSA_KEY_SLOTS below).

A worktree on an older branch (no custom_sdkconfig for the C3) still reinstalls the framework when it builds the C3
after a rebuilt core: that is pioarduino's own reinstall path, not this script's. `python3 scripts/patch_pioarduino_cache.py
--self-test` checks the key rules.
"""

import hashlib
import importlib.util
import re
import sys
from pathlib import Path


COMPONENT_OPTIONS = ("custom_component_add", "custom_component_remove")

# The number of persistent PSA keys held in RAM. ESP-IDF 6 starts mbedTLS's PSA crypto at every boot, Wi-Fi or not, and
# that takes 44 bytes of heap for each, for good: 1,408 with the default of 32. Nothing in the firmware stores a key
# there (Wi-Fi's are volatile keys, which have a table of their own that comes and goes); 0 would fail the start.
PSA_KEY_SLOTS = ("MBEDTLS_PSA_KEY_SLOT_COUNT", "1")


def cache_matches(requested, cached_request):
    return bool(requested.strip()) and requested.strip() == cached_request.strip()


def build_cache_request(requested, memory_fingerprint, component_options):
    # Component changes apply only while the core is rebuilt, so they are part of the key.
    if not requested.strip():
        return ""
    # One entry per line, as pioarduino parses these options.
    components = "".join(
        f"\n{name}=" + ",".join(line.strip() for line in value.splitlines() if line.strip())
        for name, value in component_options
        if value.strip()
    )
    return requested.strip() + memory_fingerprint + components


def with_psa_key_slots(header):
    """ESP-IDF's mbedtls/esp_config.h with the definition above in it, whichever value a run before put there."""
    name, value = PSA_KEY_SLOTS
    line = f"#define {name} {value} // patch_pioarduino_cache.py\n"
    header = re.sub(rf"^#define {name} .*\n", "", header, flags=re.MULTILINE)
    head, end, rest = header.rpartition("#endif /* ESP_CONFIG_H */")
    if not end:
        raise RuntimeError("Unsupported mbedtls/esp_config.h")
    return head + line + end + rest


if "--self-test" in sys.argv:
    assert cache_matches("CONFIG_A=y\nCONFIG_B=n", "CONFIG_A=y\nCONFIG_B=n")
    assert not cache_matches("CONFIG_A=y", "CONFIG_A=y\nCONFIG_B=n")
    def removing(value, requested="CONFIG_A=y"):
        return build_cache_request(requested, "fp", [("custom_component_remove", value)])

    assert removing("") == "CONFIG_A=yfp"
    assert removing("a/b", requested="") == ""
    assert removing("\n  a/b\n") == removing("a/b")
    assert removing("a/b") != removing("a/b\nc/d")
    assert removing("a/b\nc/d") != removing("a/b c/d")
    patched = with_psa_key_slots("#define A\n#endif /* ESP_CONFIG_H */\n")
    assert patched.count("MBEDTLS_PSA_KEY_SLOT_COUNT 1 ") == 1 and patched.endswith("\n#endif /* ESP_CONFIG_H */\n")
    assert with_psa_key_slots(patched) == patched
    assert with_psa_key_slots(patched.replace("COUNT 1 ", "COUNT 4 ")) == patched
    raise SystemExit(0)


Import("env")  # noqa: F821 -- provided by PlatformIO

platform = env.PioPlatform()
builder = Path(platform.get_dir()) / "builder" / "frameworks" / "arduino.py"
source = builder.read_text(encoding="utf-8")
# The package already stores libraries per chip; only its cache-presence check is global.
old_check = '''flag_any_custom_sdkconfig = (FRAMEWORK_LIB_DIR is not None and 
                            exists(str(Path(FRAMEWORK_LIB_DIR) / "sdkconfig")))'''
new_check = '''flag_any_custom_sdkconfig = (
    FRAMEWORK_LIB_DIR is not None
    and exists(str(Path(FRAMEWORK_LIB_DIR) / chip_variant / "sdkconfig.orig"))
)'''

# pioarduino 55.03.39 removed trailing whitespace from the same expression.
if old_check not in source:
    old_check = old_check.replace("and \n", "and\n")

if old_check in source:
    builder.write_text(source.replace(old_check, new_check, 1), encoding="utf-8")
elif new_check not in source:
    raise RuntimeError("Unsupported pioarduino cache check")

requested = env.GetProjectOption("custom_sdkconfig", "")
board = env.BoardConfig()
mcu = board.get("build.mcu", "esp32")
chip_variant = board.get("build.chip_variant", "").lower() or mcu
component_spec = importlib.util.spec_from_file_location(
    "crosspoint_pio_components", builder.with_name("component_manager.py")
)
components = importlib.util.module_from_spec(component_spec)
component_spec.loader.exec_module(components)
fingerprint_fn = getattr(components, "board_memory_fingerprint", None)
memory_fingerprint = fingerprint_fn(env, board) if fingerprint_fn else ""
cache_request = build_cache_request(
    requested,
    memory_fingerprint,
    [(name, env.GetProjectOption(name, "")) for name in COMPONENT_OPTIONS] + [PSA_KEY_SLOTS],
)
framework_libs = Path(platform.get_package_dir("framework-arduinoespressif32-libs"))
target_sdkconfig = framework_libs / chip_variant / "sdkconfig"
original_sdkconfig = framework_libs / chip_variant / "sdkconfig.orig"
request_file = framework_libs / chip_variant / "sdkconfig.crosspoint"

rebuild = bool(requested.strip())
if original_sdkconfig.is_file():
    cached_request = (
        request_file.read_text(encoding="utf-8") if request_file.is_file() else ""
    )
    if cache_matches(cache_request, cached_request):
        rebuild = False
        marker = "# TASMOTA__" + hashlib.md5(
            (requested.strip() + mcu + memory_fingerprint).encode("utf-8")
        ).hexdigest()[:16]
        defaults = Path(env.subst("$PROJECT_DIR")) / "sdkconfig.defaults"
        lines = (
            defaults.read_text(encoding="utf-8").splitlines()
            if defaults.exists()
            else []
        )
        if not lines or lines[0] != marker:
            defaults.write_text(
                "\n".join([marker, *lines[1:]]) + "\n", encoding="utf-8"
            )
            print(f"Restored cached Arduino framework for {mcu}")
    elif requested.strip():
        # Recompile only this chip from its original template after config changes.
        original_sdkconfig.replace(target_sdkconfig)
    # With no custom request, retain .orig so upstream reinstalls prebuilt archives.

# For the pre: scripts after this one: this run compiles the ESP-IDF, and a nested `pio run` then builds the firmware.
# pioarduino itself says so (ARDUINO_LIB_COMPILE_FLAG=Build) only once the pre: scripts are through.
env.Replace(CP_REBUILDS_CORE=rebuild)

if rebuild:
    header = Path(platform.get_package_dir("framework-espidf")) / "components/mbedtls/port/include/mbedtls/esp_config.h"
    source = header.read_text(encoding="utf-8")
    if with_psa_key_slots(source) != source:
        header.write_text(with_psa_key_slots(source), encoding="utf-8")

    # Before SCons builds the ESP-IDF archives, pioarduino has ninja make their generated sources, and ninja builds many
    # of the archives on the way, without this project's build_flags. SCons builds them again, unless its records of an
    # earlier rebuild still fit: then it takes ninja's for its own, and the core differs from the one a fresh checkout
    # (CI) builds, down to the function names in sections.ld. SCons has not read the records yet; without them it fetches
    # the other envs' objects from the build cache.
    records = Path(env.subst("$PROJECT_DIR")) / (env.subst("$BUILD_CACHE_DIR") or env.subst("$BUILD_DIR"))
    for file in records.glob(".sconsign*.dblite"):
        file.unlink()
        print(f"Reset SCons build records for the core rebuild: {file}")

if rebuild and not board.get("build.esp-idf.sdkconfig_path", ""):
    # Resolved Kconfig values override sdkconfig.defaults, even across SDK upgrades.
    # Only reset the generated file for this environment; explicit paths are user-owned.
    resolved = Path(env.subst("$PROJECT_DIR")) / f"sdkconfig.{env.subst('$PIOENV')}"
    if resolved.is_file() and "# Automatically generated file. DO NOT EDIT." in (
        resolved.read_text(encoding="utf-8").splitlines()[:5]
    ):
        resolved.unlink()
        print(f"Reset generated SDK configuration: {resolved.name}")

# Skeleton-only targets install their framework directory during the core build.
if request_file.parent.is_dir():
    request_file.write_text(cache_request + "\n", encoding="utf-8")
