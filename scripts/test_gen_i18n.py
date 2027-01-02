"""The language packs gen_i18n.py writes for the card (.cplang), and the key-hash check that guards them.

    python3 scripts/test_gen_i18n.py

ctest runs it too (test/i18n_lang_pack). Reads the repository's own translations; writes only to a temporary folder.
"""

import struct
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
import gen_i18n  # noqa: E402

TRANSLATIONS = str(Path(__file__).resolve().parent.parent / "lib" / "I18n" / "translations")


class KeyHashes(unittest.TestCase):
    def test_hash_is_fnv1a_of_the_name(self):
        self.assertEqual(gen_i18n.key_hash(""), 0x811C9DC5)
        self.assertEqual(gen_i18n.key_hash("STR_SETTINGS_TITLE"), 0xE88925E1)

    def test_two_names_with_one_hash_fail(self):
        # A real FNV-1a collision: a pack could not tell these two keys' strings apart.
        self.assertEqual(gen_i18n.key_hash("STR_T132789"), gen_i18n.key_hash("STR_T729192"))
        with self.assertRaises(ValueError) as caught:
            gen_i18n.check_key_hashes(["STR_A", "STR_T132789", "STR_T729192"])
        self.assertIn("STR_T132789 and STR_T729192", str(caught.exception))

    def test_the_shipped_keys_do_not_collide(self):
        _, _, keys, _, _ = gen_i18n.load_translations(TRANSLATIONS)
        gen_i18n.check_key_hashes(keys)

    def test_the_layout_stamp_follows_the_key_order(self):
        a = gen_i18n.key_layout_stamp(["STR_A", "STR_B"])
        self.assertNotEqual(a, gen_i18n.key_layout_stamp(["STR_B", "STR_A"]))
        self.assertNotEqual(a, gen_i18n.key_layout_stamp(["STR_A", "STR_B", "STR_C"]))


class Packs(unittest.TestCase):
    def test_a_pack_reads_back_as_written(self):
        keys = ["STR_A", "STR_B", "STR_C", "STR_D"]
        payload, entries = gen_i18n.pack_payload(keys, ["Eins", "B", "", "Vier ü"], ["One", "B", "Three", "Four"])
        # B equals English and C is empty: both read as English, so neither is in the pack.
        self.assertEqual(entries, 2)
        data = gen_i18n.build_pack_file("DE", "Deutsch", payload, entries)
        header, values, ext = gen_i18n.read_pack_file(data)
        self.assertEqual(header["code"], "de")
        self.assertEqual(header["name"], "Deutsch")
        self.assertEqual(values, {gen_i18n.key_hash("STR_A"): "Eins", gen_i18n.key_hash("STR_D"): "Vier ü"})
        self.assertEqual(ext, b"")

    def test_the_header_is_the_documented_one(self):
        payload, entries = gen_i18n.pack_payload(["STR_A"], ["x"], ["y"])
        data = gen_i18n.build_pack_file("fr", "Français", payload, entries, extension=b"\x01" * 100)
        magic, version, _, count, code = struct.unpack_from("<4sBBH4s", data)
        self.assertEqual((magic, version, count, code), (b"CPLG", 1, 1, b"fr\x00\x00"))
        (plen, rawlen, elen, erawlen) = struct.unpack_from("<IIII", data, 16)
        self.assertEqual(rawlen, len(payload))
        self.assertEqual(erawlen, 100)
        self.assertEqual(64 + plen + elen, len(data))
        self.assertEqual(gen_i18n.read_pack_file(data)[2], b"\x01" * 100)

    def test_a_changed_byte_is_refused(self):
        payload, entries = gen_i18n.pack_payload(["STR_A"], ["xyz"], ["y"])
        data = bytearray(gen_i18n.build_pack_file("de", "Deutsch", payload, entries))
        data[-2] ^= 1
        with self.assertRaises(ValueError):
            gen_i18n.read_pack_file(bytes(data))

    def test_family_names(self):
        self.assertEqual(gen_i18n.pack_family_name("german"), "Language-German")
        self.assertEqual(gen_i18n.pack_family_name("portuguese_br"), "Language-PortugueseBR")
        self.assertEqual(gen_i18n.pack_family_name("chinese_simplified"), "Language-ChineseSimplified")

    def test_every_language_but_english_gets_a_pack_and_rewrites_only_what_changed(self):
        packs = gen_i18n.language_packs(TRANSLATIONS)
        names = {family for family, _, _ in packs}
        self.assertIn("Language-German", names)
        self.assertNotIn("Language-English", names)
        with tempfile.TemporaryDirectory() as tmp:
            self.assertEqual(len(gen_i18n.write_language_packs(TRANSLATIONS, tmp)), len(packs))
            self.assertEqual(gen_i18n.write_language_packs(TRANSLATIONS, tmp), [])
            self.assertEqual(gen_i18n.stale_language_packs(TRANSLATIONS, tmp), [])
            german = Path(tmp) / "Language-German" / "de.cplang"
            german.write_bytes(german.read_bytes()[:-1])
            self.assertEqual(gen_i18n.stale_language_packs(TRANSLATIONS, tmp), ["Language-German/de.cplang"])


class Room(unittest.TestCase):
    """How much text a language may have: in all, and in the texts that the releases up to 2.60 know, which read the
    same packs with a smaller limit. Pull requests that each stay within a limit can go past it together, and then master
    does not build: say so while there is still room."""

    OLD, NEW = "STR_OLD", "STR_NEW"
    RELEASED = {gen_i18n.key_hash(OLD)}
    YAML = {"Language-Greek": "greek.yaml", "Language-German": "german.yaml", "Language-Japanese": "japanese.yaml"}

    @staticmethod
    def text(size):
        """A text that takes `size` bytes, its NUL included. Greek letters take two bytes each."""
        return "\u03b1" * ((size - 1) // 2) + "x" * ((size - 1) % 2)

    def pack(self, old, new=0, code="EL", family="Language-Greek"):
        """A pack with `old` bytes of text under a key the releases know and `new` under one they do not."""
        values = [self.text(size) if size else "" for size in (old, new)]
        payload, entries = gen_i18n.pack_payload([self.OLD, self.NEW], values, ["one", "two"])
        return family, code.lower() + ".cplang", gen_i18n.build_pack_file(code, "\u0395\u03bb", payload, entries)

    def warnings(self, *packs, github=False):
        return gen_i18n.low_room_warnings(list(packs), self.YAML, self.RELEASED, github)

    def test_room_counts_bytes_not_letters(self):
        self.assertEqual(gen_i18n.pack_room(self.pack(32_000)[2], self.RELEASED), (28_000, 767))

    def test_a_key_newer_than_the_releases_counts_only_in_all(self):
        self.assertEqual(gen_i18n.pack_room(self.pack(32_767, 20_000)[2], self.RELEASED), (7_233, 0))
        self.assertEqual(gen_i18n.pack_room(self.pack(100, 59_900)[2], self.RELEASED), (0, 32_667))

    def test_a_language_with_faces_in_the_slot_has_less_room(self):
        pack = self.pack(1_000, 37_001, "JA", "Language-Japanese")
        self.assertEqual(gen_i18n.pack_room(pack[2], self.RELEASED), (-1, 31_767))

    def test_the_languages_with_faces_are_the_font_scripts(self):
        sys.path.insert(0, str(Path(TRANSLATIONS).parents[1] / "EpdFont" / "scripts"))
        import ui_font_coverage
        self.assertEqual(gen_i18n.CJK_LANGUAGES, set(ui_font_coverage.CJK_UI_LANGUAGES))

    def test_a_language_short_of_room_is_named_with_the_bytes_left(self):
        line, = self.warnings(self.pack(1_000, 58_501), self.pack(100, 0, "DE", "Language-German"))
        self.assertTrue(line.startswith("  WARNING: greek.yaml has room for 499 more bytes of text, of 60,000"), line)

    def test_a_language_short_of_room_in_the_releases_is_named_with_the_bytes_left(self):
        line, = self.warnings(self.pack(32_767 - 499, 20_000))
        self.assertTrue(line.startswith("  WARNING: greek.yaml has room for 499 more bytes, of 32,767, in the texts that"
                                        " 2.60 and earlier know"), line)

    def test_enough_room_says_nothing(self):
        self.assertEqual(self.warnings(self.pack(32_767 - 500, 26_000)), [])

    def test_github_shows_it_at_the_file(self):
        line, = self.warnings(self.pack(32_767), github=True)
        self.assertTrue(line.startswith("::warning file=lib/I18n/translations/greek.yaml,line=1::greek.yaml has room for 0 "),
                        line)

    def test_past_the_limit_the_error_says_by_how_much(self):
        with mock.patch.object(gen_i18n, "MAX_TEXT_BYTES", 1000), self.assertRaises(ValueError) as caught:
            gen_i18n.language_packs(TRANSLATIONS)
        self.assertRegex(str(caught.exception), r"^\w+\.yaml has [\d,]+ bytes of text too many: a reader holds 1,000")

    def test_past_the_releases_limit_the_error_says_by_how_much(self):
        with mock.patch.object(gen_i18n, "RELEASED_MAX_TEXT_BYTES", 1000), self.assertRaises(ValueError) as caught:
            gen_i18n.language_packs(TRANSLATIONS)
        self.assertRegex(str(caught.exception), r"^\w+\.yaml has [\d,]+ bytes too many in the texts that 2\.60 and")

    def test_every_released_key_is_read(self):
        # 1,027 keys at 2.60. Each that is still in the YAML files must be told from a newer one.
        released = gen_i18n.load_released_hashes(TRANSLATIONS)
        self.assertEqual(len(released), 1027)
        self.assertIn(gen_i18n.key_hash("STR_SETTINGS_TITLE"), released)
        self.assertNotIn(gen_i18n.key_hash("STR_FONT_WEIGHT"), released)


if __name__ == "__main__":
    unittest.main()
