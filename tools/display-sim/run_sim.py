#!/usr/bin/env python3
"""Builds the display simulator against a freeink-sdk checkout, one executable per firmware env, and runs it.

usage: run_sim.py [--sdk <freeink-sdk root>] [--tag NAME] [--flavour a,b,...] [--single] [--test FILE.cpp]
                  [--build-only] [-- args for the simulator]

--sdk      the SDK checkout (default: this repository's freeink-sdk submodule). Read, never written.
--tag      names the build directory under build/ (default: "pin"). Give each SDK tree its own tag.
--flavour  the envs to build (default: all). A flavour is the set of -D flags one firmware env compiles the display
           library with (platformio.ini), and the drivers that env links.
--single   also defines EINK_DISPLAY_SINGLE_BUFFER_MODE (no env of ours does; the SDK goes upstream).
--test     the test source (default: sim/main.cpp; the per-family smoke runs are sim/smoke_*.cpp).

Laid out after freeink-sdk's libs/display/FreeInkDisplay/test/host/run_pro.py: the library's sources are copied
beside the stubs (they stand in for Arduino, BoardConfig, the SPI bus and, for the T5S3, LovyanGFX) and compiled for
the host. The copy is made again whenever the SDK's files change.

The panel models, the boards and the stubs are the SDK's simulator's (freeink-sdk's
libs/display/FreeInkDisplay/test/host/sim), taken from this repository's freeink-sdk submodule whatever --sdk names, so
two SDK trees are judged by the same models. sim/ here holds the app's harness: its Sim.h and Ops.h come first on the
include path and stand in for the SDK's.

The app variants a build offers depend on the SDK's API, read from its header: lendScratch() (freeink-sdk #27) gives
A2, A3a and target; restoreDisplayedFrame() (step S6, not written yet) gives target its overlay call.
"""
from pathlib import Path
import argparse
import hashlib
import os
import shutil
import subprocess
import sys

HERE = Path(__file__).resolve().parent
DEFAULT_SDK = HERE.parents[1] / "freeink-sdk"
LIB = "libs/display/FreeInkDisplay"
SDK_SIM = DEFAULT_SDK / LIB / "test/host/sim"  # Model.h, models/, boards/, KeptBuffers.h
STUBS = SDK_SIM / "stubs"
T5S3 = "libs/hardware/BoardT5S3"
PSRAM = "-DBOARD_HAS_PSRAM=1"
X4_FAMILY = ("Ssd1677", "Uc8179", "Uc8279X4")
# Per env: the defines platformio.ini compiles the library with, and the drivers BoardConfig.h links for it.
FLAVOURS = {
    "c3": (["-DFREEINK_DEVICE_X4=1", "-DFREEINK_DEVICE_X3=1", "-DFREEINK_X4_OVERCLOCK_SPI"],
           X4_FAMILY + ("Uc8253X3", "Uc8279")),
    "x4pro": (["-DFREEINK_DEVICE_X4PRO=1", PSRAM], X4_FAMILY),
    "x4c": (["-DFREEINK_DEVICE_X4CLASSIC=1", PSRAM], X4_FAMILY),
    "picco": (["-DFREEINK_DEVICE_PICCO=1", PSRAM], ("Ssd1677", "Ssd2677")),
    "sticky": (["-DFREEINK_DEVICE_STICKY=1", PSRAM], ("Ssd1677", "Ssd2677")),
    "murphy": (["-DFREEINK_DEVICE_MURPHY=1", "-DFREEINK_MURPHY_GRAY=1", PSRAM], ("Uc8253Murphy",)),
    "eego_a4": (["-DFREEINK_DEVICE_EEGO_A4=1", PSRAM], ("Uc8279cA4",)),
    "lilygo": (["-DFREEINK_DEVICE_LILYGO=1", "-DFREEINK_LGFX_EPD_CONFIG=lilygoT5S3LgfxConfig", PSRAM],
               ("LgfxEpd",)),
}


def sdk_files(sdk: Path):
    """(source, path under the build root) for every SDK file the simulator compiles."""
    lib = sdk / LIB
    for folder in ("src/driver", "src/lut"):
        for item in sorted((lib / folder).glob("*")):
            if item.is_file():
                yield item, Path(folder) / item.name
    for item in sorted((lib / "include").glob("*.h")):
        yield item, Path("include") / item.name
    yield lib / "src/FreeInkDisplay.cpp", Path("src/FreeInkDisplay.cpp")
    # The T5S3's real waveform tables (stubs/lilygo_extra.cpp compiles them); the header goes beside the library's.
    yield sdk / T5S3 / "include/ED047TC2Waveform.h", Path("include/ED047TC2Waveform.h")
    yield sdk / T5S3 / "src/ED047TC2Waveform.cpp", Path("t5s3/ED047TC2Waveform.cpp")


def stage(sdk: Path, root: Path) -> None:
    """Copies the SDK's files under root; copies them again (and drops the objects) when they changed."""
    if not (sdk / LIB / "src/FreeInkDisplay.cpp").exists():
        sys.exit(f"run_sim.py: no {LIB} under {sdk} (an empty submodule? git submodule update --init freeink-sdk)")
    files = list(sdk_files(sdk))
    h = hashlib.sha1()
    for source, rel in files:
        h.update(str(rel).encode())
        h.update(source.read_bytes())
    digest = h.hexdigest()
    stamp = root / "sdk.stamp"
    if stamp.exists() and stamp.read_text() == digest:
        return
    if root.exists():
        shutil.rmtree(root)
    for source, rel in files:
        (root / rel).parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source, root / rel)
    (root / "src/bus").mkdir(parents=True, exist_ok=True)
    stamp.write_text(digest)


def features(root: Path) -> list:
    """The SDK API the app variants need, read from the staged header."""
    header = (root / "include/FreeInkDisplay.h").read_text(errors="replace")
    flags = []
    if "lendScratch(" in header:
        flags.append("-DSIM_HAS_SCRATCH_LEND=1")
    if "restoreDisplayedFrame(" in header:
        flags.append("-DSIM_HAS_RESTORE_DISPLAYED_FRAME=1")
    return flags


def tree_digest(*folders: Path) -> str:
    h = hashlib.sha1()
    for folder in folders:
        for item in sorted(folder.rglob("*")):
            if item.is_file() and item.suffix in (".h", ".hpp"):
                h.update(item.read_bytes())
    return h.hexdigest()


def compile_object(cxx, flags, source: Path, obj: Path, headers: str) -> None:
    stamp = obj.with_suffix(".stamp")
    digest = hashlib.sha1((" ".join(flags) + headers + source.read_text(errors="replace")).encode()).hexdigest()
    if obj.exists() and stamp.exists() and stamp.read_text() == digest:
        return
    subprocess.run([cxx, *flags, "-c", str(source), "-o", str(obj)], check=True)
    stamp.write_text(digest)


def build(sdk: Path, tag: str, flavour: str, single: bool, test: Path) -> Path:
    if not (SDK_SIM / "Model.h").exists():
        sys.exit(f"no display simulator models at {SDK_SIM}: check out the freeink-sdk submodule "
                 "(git submodule update --init freeink-sdk) at a commit with them (freeink-sdk #47 or later)")
    defines, drivers = FLAVOURS[flavour]
    root = HERE / "build" / tag
    stage(sdk, root)
    out = root / ("obj-" + flavour + ("-single" if single else ""))
    out.mkdir(parents=True, exist_ok=True)
    cxx = os.environ.get("CXX", "c++")
    flags = ["-std=c++17", "-O1", "-g", "-w", "-DARDUINO=1", f"-DSIM_FLAVOUR_{flavour.upper()}=1", *defines,
             *[f"-DSIM_DRIVER_{name.upper()}=1" for name in drivers], *features(root), "-I" + str(STUBS),
             "-I" + str(root), "-I" + str(root / "include"), "-I" + str(HERE / "sim"), "-I" + str(SDK_SIM),
             "-I" + str(root / "src")]
    if single:
        flags.append("-DEINK_DISPLAY_SINGLE_BUFFER_MODE=1")
    # The recording bus replaces the real one, as in run_pro.py.
    stub, staged = STUBS / "EpdBus.h", root / "src/bus/EpdBus.h"
    if not staged.exists() or staged.read_bytes() != stub.read_bytes():
        shutil.copy2(stub, staged)
    sources = [root / "src/FreeInkDisplay.cpp"] + [root / f"src/driver/{name}Driver.cpp" for name in drivers]
    extra = STUBS / f"{flavour}_extra.cpp"
    if extra.exists():
        sources.append(extra)
    objects = []
    headers = tree_digest(STUBS, root / "include", root / "src", root / "t5s3")
    for source in sources:
        obj = out / (source.stem + ".o")
        compile_object(cxx, flags, source, obj, headers)
        objects.append(str(obj))
    # The test is compiled every time: it includes the models.
    exe = out / ("sim" + (".exe" if os.name == "nt" else ""))
    subprocess.run([cxx, *flags, str(test), *objects, "-o", str(exe)], check=True)
    return exe


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--sdk", default=str(DEFAULT_SDK))
    parser.add_argument("--tag", default="pin")
    parser.add_argument("--flavour", default=",".join(FLAVOURS))
    parser.add_argument("--single", action="store_true")
    parser.add_argument("--test", default=str(HERE / "sim/main.cpp"))
    parser.add_argument("--build-only", action="store_true")
    parser.add_argument("rest", nargs="*")
    args = parser.parse_args()
    status = 0
    for flavour in args.flavour.split(","):
        exe = build(Path(args.sdk), args.tag, flavour, args.single, Path(args.test))
        if args.build_only:
            continue
        status |= subprocess.run([str(exe), *args.rest]).returncode
    return status


if __name__ == "__main__":
    sys.exit(main())
