"""build-sd-fonts.py: the pinned downloads, the `format: otf` dispatch and the real sd-fonts.yaml's CJK entries.

    python3 lib/EpdFont/scripts/test_build_sd_fonts.py

Needs fontTools and PyYAML (requirements.txt). No network: the build test cuts the Noto Sans JP fixture.
"""

import importlib.util
import os
import re
import shutil
import sys
import tempfile
import time
import unittest
from pathlib import Path
from unittest import mock

import yaml

sys.dont_write_bytecode = True
SCRIPTS = Path(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, str(SCRIPTS))

import fontTools  # noqa: E402
from fontTools.ttLib import TTFont  # noqa: E402

import cjk_subset  # noqa: E402

REPO = SCRIPTS.parent.parent.parent
FIXTURE = REPO / "test" / "fixtures" / "fonts" / "NotoSansJP-Cff.otf"
OFL_NOTICE = "This Font Software is licensed under the SIL Open Font License, Version 1.1."

spec = importlib.util.spec_from_file_location("build_sd_fonts", SCRIPTS / "build-sd-fonts.py")
build_sd_fonts = importlib.util.module_from_spec(spec)
spec.loader.exec_module(build_sd_fonts)


class PinnedDownloads(unittest.TestCase):
    def test_a_cached_source_must_have_its_pinned_sha256(self):
        with tempfile.TemporaryDirectory() as tmp:
            dest = Path(tmp) / "x.otf"
            dest.write_bytes(b"font")
            url = "https://example.invalid/x.otf"
            self.assertEqual(build_sd_fonts.download_font(url, dest, build_sd_fonts.sha256_of(dest)), dest)
            with self.assertRaises(RuntimeError) as raised:
                build_sd_fonts.download_font(url, dest, "0" * 64)
            self.assertIn(url, str(raised.exception))


class OtfFamilies(unittest.TestCase):
    def test_an_otf_entry_is_built_by_cjk_subset(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            source = tmp / "source.otf"
            shutil.copy(FIXTURE, source)
            font = TTFont(str(source), recalcTimestamp=False)
            font["name"].setName(OFL_NOTICE, 13, 3, 1, 0x409)
            font.save(str(source), reorderTables=False)
            cmap = set(TTFont(str(source)).getBestCmap())
            unihan = tmp / "Unihan.zip"
            unihan.write_bytes(b"not read: family_set is patched")
            family = {"name": "TestSansJP", "format": "otf", "charset": "ja", "fontName": "Test Sans JP",
                      "source": {"path": str(source)}}
            with mock.patch.object(cjk_subset, "family_set", return_value=cmap):
                name, ok, message = build_sd_fonts.build_family(
                    family, tmp / "out", unihan=unihan, fonttools_pin=fontTools.version)
            self.assertEqual((name, ok), ("TestSansJP", True), message)
            self.assertIn("characters", message)
            self.assertTrue((tmp / "out" / "TestSansJP" / "TestSansJP-Regular.otf").is_file())


class SdFontsYaml(unittest.TestCase):
    def test_sd_fonts_yaml_pins_every_otf_family(self):
        text = (SCRIPTS / "sd-fonts.yaml").read_text(encoding="utf-8")
        config = yaml.safe_load(text)
        otf = [f for f in config["families"] if f.get("format") == "otf"]
        self.assertEqual([f["name"] for f in otf], ["NotoSansJP", "NotoSerifJP", "NotoSansSC", "NotoSerifSC",
                                                    "NotoSansTC", "NotoSerifTC", "NotoSansKR", "NotoSerifKR"])
        for f in otf:
            self.assertIn(f["charset"], cjk_subset.CHARSETS)
            self.assertIs(f["inDownloadAll"], False)
            self.assertLessEqual(len(f["description"]), 32)
            self.assertEqual(f["fontName"].replace(" ", ""), f["name"])
            self.assertRegex(f["source"]["url"],
                             r"^https://github\.com/notofonts/noto-cjk/raw/(Sans2\.004/Sans|Serif2\.003/Serif)/OTF/")
            self.assertRegex(f["source"]["sha256"], r"^[0-9a-f]{64}$")
        self.assertTrue(config["unihan"]["url"].endswith("/17.0.0/ucd/Unihan.zip"))
        self.assertRegex(config["unihan"]["sha256"], r"^[0-9a-f]{64}$")
        self.assertEqual(config["fonttools"], "4.63.0")
        # the bitmap entries, commented out or not (the source URLs name NotoSansCJKjp... and stay)
        self.assertNotRegex(text, r"(?m)^\s*#?\s*-?\s*name:\s*(NotoSansCJK|NotoSerifCJK|NotoSansHangul)\s*$")


TTF_SCRIPTS = ["Devanagari", "Bengali", "Gurmukhi", "Gujarati", "Oriya", "Tamil", "Telugu", "Kannada", "Malayalam",
               "Sinhala"]
TTF_PIN = ("https://raw.githubusercontent.com/notofonts/notofonts.github.io/"
           "5c82cef0a8f08806f932062e18c02be62be278f0/fonts/")


def ttf_entries():
    config = yaml.safe_load((SCRIPTS / "sd-fonts.yaml").read_text(encoding="utf-8"))
    return [f for f in config["families"] if f.get("format") == "ttf"]


class TtfFamilies(unittest.TestCase):
    def test_the_ttf_families_are_the_twenty_indic_ones_and_two_each_of_arabic_hebrew_and_myanmar(self):
        entries = ttf_entries()
        self.assertEqual(sorted(f["name"] for f in entries),
                         sorted([f"Noto{kind}{x}" for kind in ("Sans", "Serif") for x in TTF_SCRIPTS]
                                + ["NotoNaskhArabic", "NotoSansArabic", "NotoSansHebrew", "NotoSerifHebrew",
                                   "NotoSansMyanmar", "NotoSerifMyanmar"]))
        self.assertEqual(len(entries), 26)
        for f in entries:
            self.assertIs(f["inDownloadAll"], False, f["name"])
            self.assertTrue(f["description"], f["name"])
            kind = "NotoSans" if f["name"].startswith("NotoSans") else "NotoSerif"  # Naskh is a serif face
            for part in ("script", "latin"):
                self.assertEqual(sorted(f["merge"][part]), ["Bold", "Regular"], f["name"])
                for style, source in f["merge"][part].items():
                    self.assertRegex(source["sha256"], r"^[0-9a-f]{64}$", f"{f['name']} {part} {style}")
                    family = f["name"] if part == "script" else kind
                    self.assertTrue(source["url"].endswith(f"/{family}/unhinted/ttf/{family}-{style}.ttf"),
                                    source["url"])

    def test_ttf_sources_are_pinned_at_one_commit(self):
        for f in ttf_entries():
            for part in f["merge"].values():
                for source in part.values():
                    self.assertTrue(source["url"].startswith(TTF_PIN), source["url"])

    @unittest.skipUnless(fontTools.version == "4.63.0", "the merge is pinned to fontTools 4.63.0")
    def test_the_merge_keeps_glyph_ids_and_moves_latin_letters(self):
        import merge_noto_latin
        from fontTools.fontBuilder import FontBuilder
        from fontTools.pens.ttGlyphPen import TTGlyphPen

        def tiny(path, names, cmap, advance):
            fb = FontBuilder(1000, isTTF=True)
            fb.setupGlyphOrder([".notdef"] + names)
            fb.setupCharacterMap(cmap)
            pen = TTGlyphPen(None)
            pen.moveTo((0, 0))
            pen.lineTo((0, 100))
            pen.lineTo((100, 100))
            pen.closePath()
            glyph = pen.glyph()
            fb.setupGlyf({n: glyph for n in [".notdef"] + names})
            fb.setupHorizontalMetrics({n: (advance, 0) for n in [".notdef"] + names})
            fb.setupHorizontalHeader(ascent=800, descent=-200)
            fb.setupNameTable({"familyName": "T", "styleName": "Regular"})
            fb.setupOS2()
            fb.setupPost()
            fb.save(str(path))

        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            script, latin = tmp / "script.ttf", tmp / "latin.ttf"
            tiny(script, ["A", "ka"], {0x41: "A", 0x915: "ka"}, 500)
            tiny(latin, [chr(c) for c in range(0x41, 0x5B)], {c: chr(c) for c in range(0x41, 0x5B)}, 700)
            out = tmp / "out.ttf"
            merge_noto_latin.merge(script, latin, out)
            merged = TTFont(str(out))
            cmap = merged.getBestCmap()
            order = merged.getGlyphOrder()
            script_order = TTFont(str(script)).getGlyphOrder()
            self.assertEqual(order.index(cmap[0x915]), script_order.index("ka"))
            self.assertGreaterEqual(order.index(cmap[0x41]), len(script_order))
            self.assertEqual(merged["hmtx"][cmap[0x41]][0], 700)
            self.assertNotIn("vhea", merged)
            self.assertNotIn("vmtx", merged)
            first = out.read_bytes()
            time.sleep(1.1)  # head.modified was once stamped by the second
            merge_noto_latin.merge(script, latin, out)
            self.assertEqual(out.read_bytes(), first)


class IpaInTheLatinSubset(unittest.TestCase):
    def test_the_set_is_the_one_built_in_noto_sans_14_carries(self):
        # A definition drawn in one of these fonts loses no pronunciation the dictionary font would have drawn.
        import merge_noto_latin
        script = (SCRIPTS / "convert-builtin-fonts.sh").read_text(encoding="utf-8")
        block = re.search(r"NOTOSANS_IPA_INTERVALS=\((.*?)\)", script, re.S).group(1)
        builtin = set()
        for first, last in re.findall(r'"(0x[0-9A-Fa-f]+),(0x[0-9A-Fa-f]+)"', block):
            builtin.update(range(int(first, 16), int(last, 16) + 1))
        self.assertEqual(set(merge_noto_latin.IPA), builtin)

    @unittest.skipUnless(fontTools.version == "4.63.0", "the merge is pinned to fontTools 4.63.0")
    def test_the_merge_takes_ipa_from_the_latin_font_unless_the_script_font_maps_it(self):
        import merge_noto_latin

        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            script, latin, out = tmp / "script.ttf", tmp / "latin.ttf", tmp / "out.ttf"
            # The stress mark is the script font's own, as a space or a digit is.
            tiny_font(script, {0x1000: "ka", 0x02C8: "stress"}, 500)
            tiny_font(latin, {0x41: "A", 0x0259: "schwa", 0x028A: "upsilon", 0x02C8: "stress", 0x03B8: "theta"}, 700)
            merge_noto_latin.merge(script, latin, out)
            merged = TTFont(str(out))
            cmap = merged.getBestCmap()
            for cp in (0x0259, 0x028A, 0x03B8):
                self.assertEqual(merged["hmtx"][cmap[cp]][0], 700, f"U+{cp:04X}")
            self.assertEqual(merged["hmtx"][cmap[0x02C8]][0], 500)


def tiny_font(path, cmap, advance):
    """A TrueType font of square glyphs, each `advance` wide, named and mapped by `cmap`."""
    from fontTools.fontBuilder import FontBuilder
    from fontTools.pens.ttGlyphPen import TTGlyphPen

    names = [".notdef"] + list(cmap.values())
    fb = FontBuilder(1000, isTTF=True)
    fb.setupGlyphOrder(names)
    fb.setupCharacterMap(cmap)
    pen = TTGlyphPen(None)
    pen.moveTo((0, 0))
    pen.lineTo((0, 100))
    pen.lineTo((100, 100))
    pen.closePath()
    glyph = pen.glyph()
    fb.setupGlyf({n: glyph for n in names})
    fb.setupHorizontalMetrics({n: (advance, 0) for n in names})
    fb.setupHorizontalHeader(ascent=800, descent=-200)
    fb.setupNameTable({"familyName": "T", "styleName": "Regular"})
    fb.setupOS2()
    fb.setupPost()
    fb.save(str(path))


class ArabicMergeCheck(unittest.TestCase):
    def test_the_arabic_families_are_checked_as_arabic_right_to_left(self):
        import merge_noto_latin

        self.assertEqual(merge_noto_latin.LANGS["arabic"], ["ar", "fa", "ur", "ps", "sd", "ug", "ku", "ckb", "ks"])
        self.assertEqual(merge_noto_latin.script_of(chr(0x0628) + chr(0x0644) + chr(0x0627)), "Arab")
        self.assertEqual(merge_noto_latin.script_of(chr(0x0915)), "Deva")
        self.assertEqual(merge_noto_latin.direction_of("Arab"), "rtl")
        self.assertEqual(merge_noto_latin.direction_of("Deva"), "ltr")

    def test_each_family_finds_the_corpus_of_its_script(self):
        key = build_sd_fonts.corpus_key
        self.assertEqual({key("NotoNaskhArabic"), key("NotoSansArabic")}, {"arabic"})
        self.assertEqual(key("NotoSerifDevanagari"), "devanagari")
        self.assertEqual(key("NotoSansBengali"), "bengali")

    def test_the_arabic_corpus_names_u088f_and_pairs_shadda_with_every_vowel(self):
        spec = importlib.util.spec_from_file_location(
            "generate_corpus_arabic", REPO / "test" / "ot_shaper" / "generate_corpus_arabic.py")
        gen = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(gen)
        with tempfile.TemporaryDirectory() as tmp:
            sys.argv = ["generate_corpus_arabic.py", tmp]
            gen.main()
            lines = set((Path(tmp) / "arabic.txt").read_text(encoding="utf-8").splitlines())
        self.assertIn(chr(0x088F), lines)
        beh, shadda = chr(0x0628), chr(0x0651)
        for v in [chr(c) for c in range(0x064B, 0x0653) if c != 0x0651] + [chr(0x0670)]:
            self.assertIn(beh + shadda + v, lines)
            self.assertIn(beh + v + shadda, lines)


class HebrewMergeCheck(unittest.TestCase):
    def test_the_hebrew_families_are_checked_as_hebrew_right_to_left(self):
        import merge_noto_latin

        self.assertEqual(merge_noto_latin.LANGS["hebrew"], ["he", "yi"])
        self.assertEqual(merge_noto_latin.script_of(chr(0x05E9) + chr(0x05DC) + chr(0x05D5) + chr(0x05DD)), "Hebr")
        self.assertEqual(merge_noto_latin.script_of(chr(0xFB2A)), "Hebr")  # a presentation form
        self.assertEqual(merge_noto_latin.direction_of("Hebr"), "rtl")

    def test_each_hebrew_family_finds_the_hebrew_corpus(self):
        key = build_sd_fonts.corpus_key
        self.assertEqual({key("NotoSansHebrew"), key("NotoSerifHebrew")}, {"hebrew"})

    def test_the_hebrew_corpus_names_every_assigned_code_point_and_the_pointed_shin(self):
        spec = importlib.util.spec_from_file_location(
            "generate_corpus_hebrew", REPO / "test" / "ot_shaper" / "generate_corpus_hebrew.py")
        gen = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(gen)
        with tempfile.TemporaryDirectory() as tmp:
            sys.argv = ["generate_corpus_hebrew.py", tmp]
            gen.main()
            lines = set((Path(tmp) / "hebrew.txt").read_text(encoding="utf-8").splitlines())
        for c in gen.assigned():
            self.assertIn(c, lines)
        shin, shin_dot, qamats = chr(0x05E9), chr(0x05C1), chr(0x05B8)
        self.assertIn(shin + shin_dot + qamats, lines)
        self.assertIn(shin + qamats + shin_dot, lines)
        self.assertIn(chr(0x05D9) + chr(0x05D4) + chr(0x05D5) + chr(0x05D4), lines)  # the divine name


class MyanmarMergeCheck(unittest.TestCase):
    def test_the_myanmar_families_are_checked_as_myanmar_left_to_right(self):
        import merge_noto_latin

        self.assertEqual(merge_noto_latin.LANGS["myanmar"], ["my", "mnw", "ksw", "shn"])
        self.assertEqual(merge_noto_latin.script_of(chr(0x1019) + chr(0x103C) + chr(0x1014) + chr(0x103A)), "Mymr")
        self.assertEqual(merge_noto_latin.script_of(chr(0xA9E0)), "Mymr")  # Myanmar Extended-B
        self.assertEqual(merge_noto_latin.script_of(chr(0xAA60)), "Mymr")  # Myanmar Extended-A
        self.assertEqual(merge_noto_latin.script_of(chr(0x200C) + chr(0x1000)), "Mymr")
        self.assertEqual(merge_noto_latin.direction_of("Mymr"), "ltr")

    def test_each_myanmar_family_finds_the_myanmar_corpus(self):
        key = build_sd_fonts.corpus_key
        self.assertEqual({key("NotoSansMyanmar"), key("NotoSerifMyanmar")}, {"myanmar"})

    def test_the_myanmar_corpus_names_every_assigned_code_point_kinzi_and_a_stack(self):
        spec = importlib.util.spec_from_file_location(
            "generate_corpus_myanmar", REPO / "test" / "ot_shaper" / "generate_corpus_myanmar.py")
        gen = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(gen)
        with tempfile.TemporaryDirectory() as tmp:
            sys.argv = ["generate_corpus_myanmar.py", tmp]
            gen.main()
            lines = set((Path(tmp) / "myanmar.txt").read_text(encoding="utf-8").splitlines())
        for c in gen.assigned():
            self.assertIn(c, lines)
        ka, ga, kinzi, stacker = chr(0x1000), chr(0x1002), chr(0x1004) + chr(0x103A) + chr(0x1039), chr(0x1039)
        self.assertIn(kinzi + ka, lines)
        self.assertIn(ka + stacker + ga, lines)
        self.assertIn(ka + chr(0x103C) + chr(0x1031), lines)  # medial ra and e, both drawn before ka


class HostedFontsLicense(unittest.TestCase):
    def test_the_ofl_names_every_copyright_the_hosted_fonts_carry(self):
        fonts = REPO / "assets" / "sd-fonts"
        ofl = (fonts / "OFL.txt").read_text(encoding="utf-8")
        files = sorted(fonts.glob("*/*.otf"))
        self.assertEqual(len(files), 8)
        for path in files:
            font = TTFont(str(path))
            notice = font["name"].getDebugName(0)
            years = re.search(r"\d{4}-\d{4}", notice)
            self.assertIsNotNone(years, f"{path.name}: {notice}")
            self.assertIn(years.group(0), ofl, path.name)
        self.assertIn("Copyright 2022 The Noto Project Authors", ofl)

    def test_the_ofl_names_every_copyright_the_ttf_fonts_carry(self):
        fonts = REPO / "assets" / "sd-fonts"
        ofl = (fonts / "OFL.txt").read_text(encoding="utf-8")
        files = sorted(fonts.glob("*/*.ttf"))
        self.assertEqual(len(files), 52)
        for path in files:
            notice = TTFont(str(path))["name"].getDebugName(0)
            self.assertIn(notice.removesuffix("."), ofl, path.name)


if __name__ == "__main__":
    unittest.main()
