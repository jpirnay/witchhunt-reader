#!/usr/bin/env python3
"""Builds the display simulator against a freeink-sdk checkout, one executable per firmware env, and runs it.

usage: run_sim.py [--sdk <freeink-sdk root>] [--tag NAME] [--flavour a,b,...] [--single] [--test FILE.cpp]
                  [--build-only] [-- args for the simulator]

--sdk      the SDK checkout (default: this repository's freeink-sdk submodule). Read, never written.
--tag      names the build directory under build/ (default: "pin"). Give each SDK tree its own tag.
--flavour  the envs to build (default: all). A flavour is the set of -D flags one firmware env compiles the display
           library with (platformio.ini), and the drivers that env links; the SDK's runner lists them (FLAVOURS).
--single   also defines EINK_DISPLAY_SINGLE_BUFFER_MODE (no env of ours does; the SDK goes upstream).
--test     the test source (default: sim/main.cpp; the per-family smoke runs are sim/smoke_*.cpp).

The building is the SDK's: this script takes the flavours, the staging and the compiling from the runner of the SDK's
own simulator (libs/display/FreeInkDisplay/test/host/run_sim.py), and with it the panel models, the boards and the
stubs. They come from this repository's freeink-sdk submodule whatever --sdk names, so two SDK trees are judged by the
same models. sim/ here holds the app's harness: its Sim.h and Ops.h come first on the include path and stand in for the
SDK's.

The app variants a build offers depend on the SDK's API, read from its header: lendScratch() (freeink-sdk #27) gives
A2, A3a and target; restoreDisplayedFrame() (freeink-sdk #32) gives A7, A3 and target's overlay call.

SANITIZERS: compiler flags to build with, such as "-fsanitize=address,undefined" (default: none, the walks are many).
"""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import argparse
import importlib.util
import os
import subprocess
import sys

HERE = Path(__file__).resolve().parent
DEFAULT_SDK = HERE.parents[1] / "freeink-sdk"
SDK_RUNNER = DEFAULT_SDK / "libs/display/FreeInkDisplay/test/host/run_sim.py"


def sdk_runner():
    """The SDK simulator's run_sim.py as a module."""
    if not SDK_RUNNER.exists():
        sys.exit(f"no display simulator at {SDK_RUNNER.parent}: check out the freeink-sdk submodule "
                 "(git submodule update --init freeink-sdk)")
    spec = importlib.util.spec_from_file_location("sdk_run_sim", SDK_RUNNER)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    module.SANITIZERS = os.environ.get("SANITIZERS", "").split()
    return module


SDK = sdk_runner()
FLAVOURS = SDK.FLAVOURS


def missing_driver(sdk: Path, flavour: str) -> str:
    """A driver this flavour needs and the tree does not have: an SDK from before SQUID cannot build lilygo."""
    for driver in FLAVOURS[flavour][1]:
        if not (sdk / SDK.LIB / f"src/driver/{driver}Driver.cpp").exists():
            return f"{driver}Driver.cpp"
    return ""


def stage(sdk: Path, tag: str) -> Path:
    root = HERE / "build" / tag
    SDK.stage(sdk, root)
    return root


def build(root: Path, flavour: str, single: bool, test: Path) -> Path:
    """The executable for one flavour of the tree staged under root."""
    forgotten = SDK.forgotten_variables(root) if flavour == "lilygo" else ""
    if forgotten:
        raise RuntimeError(f"SquidDriver.cpp keeps {forgotten}, which the SDK's stubs/lilygo/SquidDriver.cpp does not "
                           "put back between cases")
    cxx = os.environ.get("CXX", "c++")
    one = SDK.Build(root, flavour, single, harness=HERE / "sim")
    one.exe = one.out / (test.stem + (".exe" if os.name == "nt" else ""))
    with ThreadPoolExecutor() as pool:
        errors = [e for e in pool.map(lambda source: SDK.compile_object(cxx, one, source), one.sources) if e]
    error = errors[0] if errors else SDK.link(cxx, one, test)
    if error:
        raise RuntimeError(error)
    return one.exe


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
    sdk = Path(args.sdk).resolve()
    root = stage(sdk, args.tag)
    status = 0
    for flavour in args.flavour.split(","):
        missing = missing_driver(sdk, flavour)
        if missing:
            sys.exit(f"run_sim.py: {sdk} has no {missing}, which flavour {flavour} is built from")
        try:
            exe = build(root, flavour, args.single, Path(args.test).resolve())
        except RuntimeError as error:
            sys.exit(f"run_sim.py: {error}")
        if args.build_only:
            continue
        status |= subprocess.run([str(exe), *args.rest]).returncode
    return status


if __name__ == "__main__":
    sys.exit(main())
