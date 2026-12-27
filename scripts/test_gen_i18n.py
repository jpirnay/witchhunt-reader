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
    """A language may have 32,767 bytes of text. Pull requests that each stay within that can go past it together, and
    then master does not build: say so while there is still room."""

    @staticmethod
    def pack(text_bytes, code="EL", family="Language-Greek"):
        """A pack whose one text takes text_bytes, its NUL included. Greek letters take two bytes each."""
        text = "\u03b1" * ((text_bytes - 1) // 2) + "x" * ((text_bytes - 1) % 2)
        payload, entries = gen_i18n.pack_payload(["STR_A"], [text], ["one"])
        return family, code.lower() + ".cplang", gen_i18n.build_pack_file(code, "\u0395\u03bb", payload, entries)

    def test_room_counts_bytes_not_letters(self):
        self.assertEqual(gen_i18n.pack_room(self.pack(32_767)[2]), 0)
        self.assertEqual(gen_i18n.pack_room(self.pack(32_000)[2]), 767)

    def test_a_language_short_of_room_is_named_with_the_bytes_left(self):
        lines = gen_i18n.low_room_warnings([self.pack(32_767 - 499), self.pack(100, "DE", "Language-German")], {
            "Language-Greek": "greek.yaml", "Language-German": "german.yaml"})
        self.assertEqual(len(lines), 1)
        self.assertTrue(lines[0].startswith("  WARNING: greek.yaml has room for 499 more bytes"), lines[0])

    def test_enough_room_says_nothing(self):
        self.assertEqual(gen_i18n.low_room_warnings([self.pack(32_767 - 500)], {"Language-Greek": "greek.yaml"}), [])

    def test_github_shows_it_at_the_file(self):
        line, = gen_i18n.low_room_warnings([self.pack(32_767)], {"Language-Greek": "greek.yaml"}, github=True)
        self.assertTrue(line.startswith("::warning file=lib/I18n/translations/greek.yaml,line=1::greek.yaml has room for 0 "),
                        line)

    def test_past_the_limit_the_error_says_by_how_much(self):
        with mock.patch.object(gen_i18n, "MAX_BLOB_BYTES", 1000), self.assertRaises(ValueError) as caught:
            gen_i18n.language_packs(TRANSLATIONS)
        self.assertRegex(str(caught.exception), r"^\w+\.yaml has \d+ bytes of text too many")



if __name__ == "__main__":
    unittest.main()
