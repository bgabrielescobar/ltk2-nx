"""Check format rejection and coverage gates that protect subsequent recompilation work."""
import struct
import sys
import unittest
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from analyze import parse_dol, union_size
from generate import parse_stats


class PreflightTests(unittest.TestCase):
    def dol(self):
        data = bytearray(0x108)
        for offset, value in ((0, 0x100), (0x48, 0x80003100), (0x90, 8), (0xE0, 0x80003100)):
            struct.pack_into(">I", data, offset, value)
        return data

    def test_reject_truncation(self):
        with self.assertRaises(ValueError):
            parse_dol(b"\0" * 255)
        with self.assertRaises(ValueError):
            parse_dol(self.dol()[:-1])

    def test_entry_must_be_code(self):
        data = self.dol()
        struct.pack_into(">I", data, 0xE0, 0x80003200)
        with self.assertRaises(ValueError):
            parse_dol(data)

    def test_valid_layout_and_overlapping_symbol_union(self):
        self.assertEqual(parse_dol(self.dol())["entry"], 0x80003100)
        self.assertEqual(union_size([(0, 10), (5, 15), (20, 24)]), 19)

    def test_incomplete_translation_is_visible_even_when_tool_exits_zero(self):
        stats = parse_stats("functions 2752, instructions 234966, invalid 0, indirect jumps 120, unresolved 1, spin loops 49")
        self.assertEqual(stats["unresolved"], 1)
        with self.assertRaises(ValueError):
            parse_stats("success")


if __name__ == "__main__":
    unittest.main()
