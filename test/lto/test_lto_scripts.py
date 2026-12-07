"""Host checks for the link-time optimisation scripts: scripts/lto.py (which sources compile how),
scripts/lto_link.py (the link flags) and the objdump reading in scripts/check_no_float.py.
docs/design/lto.md has the reasons behind each case.

    python3 -m unittest discover -s test/lto -v
"""

import importlib.util
import os
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[2]


def load(name):
    """A script from scripts/, loaded outside SCons: its Import("env") raises NameError and the SCons part is skipped."""
    spec = importlib.util.spec_from_file_location("lto_test_" + name, ROOT / "scripts" / (name + ".py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


lto = load("lto")
lto_link = load("lto_link")
check_no_float = load("check_no_float")

PROJECT = os.path.join(os.sep, "p")
FLAGS = ["-Os"] + lto.LTO_COMPILE_FLAGS


def source(*parts):
    return os.path.join(PROJECT, *parts)


class SourceFlagsTests(unittest.TestCase):
    def test_an_excluded_library_compiles_as_without_lto(self):
        path = source(".pio", "libdeps", "default", "NimBLE-Arduino", "src", "NimBLEDevice.cpp")
        self.assertEqual(lto.source_flags(path, PROJECT, ["NimBLE-Arduino"], [], FLAGS), ["-Os", "-fno-lto"])

    def test_only_a_whole_folder_name_excludes(self):
        path = source("lib", "OtShaperTools", "x.cpp")
        self.assertIsNone(lto.source_flags(path, PROJECT, ["OtShaper"], [], FLAGS))

    def test_a_float_free_source_keeps_its_machine_code(self):
        entries = ["lib/EpdFont/ttf/", "src/main.cpp"]
        for path in (source("lib", "EpdFont", "ttf", "TtfFace.cpp"), source("src", "main.cpp")):
            self.assertEqual(lto.source_flags(path, PROJECT, [], entries, FLAGS), FLAGS + ["-ffat-lto-objects"])

    def test_a_float_free_file_entry_takes_that_file_only(self):
        self.assertIsNone(lto.source_flags(source("src", "mainx.cpp"), PROJECT, [], ["src/main.cpp"], FLAGS))

    def test_any_other_source_keeps_the_env_flags(self):
        self.assertIsNone(lto.source_flags(source("lib", "Epub", "Epub.cpp"), PROJECT, ["OtShaper"], [], FLAGS))

    def test_the_float_free_list_is_check_no_float_s(self):
        entries = lto.float_free_entries(str(ROOT))
        self.assertEqual(entries, list(check_no_float.FLOAT_FREE))
        self.assertIn("src/main.cpp", entries)

    def test_options(self):
        self.assertEqual(lto.option_names("\n  NimBLE-Arduino\n  OtShaper\n"), ["NimBLE-Arduino", "OtShaper"])
        self.assertTrue(lto.option_enabled(" yes "))
        self.assertFalse(lto.option_enabled("no"))


class LinkFlagsTests(unittest.TestCase):
    def test_the_link_drops_fno_lto_and_repeats_the_code_generation_flags(self):
        out = lto_link.link_flags(
            ["-fno-lto", "-Os", "-Wl,--gc-sections"],
            ["-Os", "-flto=auto", "-ffat-lto-objects", "-ggdb", "-fno-jump-tables", "-mlongcalls",
             ("-include", "x.h"), "-fdiagnostics-color=always", "-Wall", "-DX=1"],
            "-flto=auto",
        )
        self.assertEqual(out, ["-Os", "-Wl,--gc-sections", "-flto=auto", "-ggdb", "-fno-jump-tables", "-mlongcalls"])


class ObjdumpReadingTests(unittest.TestCase):
    MACHINE_CODE = (
        "x.cpp.o:     file format elf32-littleriscv\n\n"
        "SYMBOL TABLE:\n"
        "00000000 l    df *ABS*\t00000000 x.cpp\n"
        "00000000         *UND*\t00000000 __addsf3\n"
        "00000000         *UND*\t00000000 _ZN3Foo3barEv\n"
        "00000000 g     F .text._Z3bazv\t0000000a _Z3bazv\n"
    )

    def test_undefined_symbols_are_the_und_lines(self):
        self.assertEqual(check_no_float.undefined_symbols(self.MACHINE_CODE), {"__addsf3", "_ZN3Foo3barEv"})

    def test_a_bytecode_only_object_is_refused(self):
        slim = self.MACHINE_CODE + "00000001       O *COM*\t00000001 __gnu_lto_slim\n"
        with self.assertRaises(check_no_float.BytecodeOnly):
            check_no_float.undefined_symbols(slim)


if __name__ == "__main__":
    unittest.main()
