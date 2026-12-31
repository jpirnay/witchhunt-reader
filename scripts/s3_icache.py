"""
PlatformIO post-configuration hook: the link side of the ESP32-S3's 32 KB instruction cache (CP_S3_ICACHE_32KB in
platformio.ini's [s3]; src/platform/S3InstructionCache.cpp says what the size touches). Does nothing without the flag.

- `-T memory.ld` becomes a copy of the core's own, written into the build folder, whose IRAM starts after a 32 KB cache
  instead of a 16 KB one. The line is matched whole: a core that writes it otherwise stops the build.
- The app's call of the ROM function that sets the cache goes to our wrapper.
- After the link the ELF is checked: IRAM starts at 0x40378000 and the wrapper is in it. An image with code in the
  cache's second half, or with that half in the heap, would start and then fail at random.

A post: script, because the framework's builder writes LINKFLAGS after the pre: scripts have run.
"""

import os
import re
import subprocess

IRAM_16KB = "iram0_0_seg (RX) : org = (0x40370000 + 0x4000), len = "
LENGTH_16KB = "+ 0x8000 - 0x4000)"
IRAM_START = 0x40378000
WRAPPED = "rom_config_instruction_cache_mode"


def memory_ld_32kb(text):
    """The core's memory.ld with IRAM behind a 32 KB cache, or None if it is not the one this was written for."""
    lines = text.splitlines(keepends=True)
    hits = [i for i, line in enumerate(lines) if line.strip().startswith(IRAM_16KB)]
    if len(hits) != 1 or lines[hits[0]].count(LENGTH_16KB) != 1:
        return None
    line = lines[hits[0]]
    lines[hits[0]] = line.replace("+ 0x4000), len", "+ 0x8000), len").replace(LENGTH_16KB, "+ 0x8000 - 0x8000)")
    return "".join(lines)


def check_symbols(nm_output):
    """What is wrong with the linked image, or None."""
    address = {}
    for line in nm_output.splitlines():
        m = re.match(r"([0-9a-f]+) \w (\S+)$", line)
        if m:
            address[m.group(2)] = int(m.group(1), 16)
    if address.get("_iram_start") != IRAM_START:
        return "IRAM starts at %#x, not %#x" % (address.get("_iram_start", 0), IRAM_START)
    wrapper = address.get("__wrap_" + WRAPPED, 0)
    if not IRAM_START <= wrapper < address.get("_iram_end", 0):
        return "the wrapper of %s is not in IRAM (%#x)" % (WRAPPED, wrapper)
    return None


try:
    Import("env")  # noqa: F821 -- provided by PlatformIO
except NameError:
    env = None


def is_on(env):
    defines = {}
    for d in env.get("CPPDEFINES", []):
        name, value = (d[0], d[1]) if isinstance(d, (tuple, list)) and len(d) > 1 else (d, 1)
        defines[str(name)] = str(value)
    return defines.get("CP_S3_ICACHE_32KB", "0") != "0"


if env is not None and env.BoardConfig().get("build.mcu", "") == "esp32s3" and is_on(env):
    libs = env.PioPlatform().get_package_dir("framework-arduinoespressif32-libs")
    original = os.path.join(libs, "esp32s3", "ld", "memory.ld")
    with open(original, encoding="utf-8") as f:
        text = memory_ld_32kb(f.read())
    if text is None:
        print("s3_icache: ERROR: %s does not hold the IRAM line this script knows" % original)
        env.Exit(1)
    ours = os.path.join(env.subst("$BUILD_DIR"), "memory_icache32k.ld")
    os.makedirs(os.path.dirname(ours), exist_ok=True)
    if not os.path.exists(ours) or open(ours, encoding="utf-8").read() != text:
        with open(ours, "w", encoding="utf-8", newline="\n") as f:
            f.write(text)

    flags = list(env["LINKFLAGS"])
    at = [i + 1 for i in range(len(flags) - 1) if flags[i] == "-T" and flags[i + 1] == "memory.ld"]
    if len(at) != 1:
        print("s3_icache: ERROR: expected one `-T memory.ld` in LINKFLAGS, found %d" % len(at))
        env.Exit(1)
    flags[at[0]] = ours
    env.Replace(LINKFLAGS=flags + ["-Wl,--wrap=" + WRAPPED])
    env.Depends("$BUILD_DIR/${PROGNAME}.elf", ours)

    nm = env.WhereIs(env.subst("$CC"))
    nm = os.path.join(os.path.dirname(nm), os.path.basename(nm).replace("gcc", "nm"))

    def check_elf(target, source, env):
        out = subprocess.run([nm, target[0].get_abspath()], check=True, capture_output=True, text=True).stdout
        wrong = check_symbols(out)
        if wrong:
            print("s3_icache: ERROR: %s" % wrong)
            return 1
        print("s3_icache: 32 KB instruction cache, IRAM from %#x" % IRAM_START)
        return 0

    env.AddPostAction("$BUILD_DIR/${PROGNAME}.elf", env.VerboseAction(check_elf, "Checking the 32 KB cache's layout"))
