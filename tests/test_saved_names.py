import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import check_saved_names as saved  # noqa: E402


class SavedNames(unittest.TestCase):
    def test_table_and_chest_references_are_independent(self):
        value = "Руда".encode()
        key = saved.text_id(value)
        data = b"SV2C\x02\x00" + saved.TABLE + struct.pack("<IQI", 1, key, len(value)) + value
        self.assertEqual(saved.text_ids(data), {key})
        prefix = bytes.fromhex("20010009517714f1")
        block = prefix + struct.pack("<Q", key) + prefix + struct.pack("<Q", 123)
        block += bytes.fromhex("20010001517714f1")
        self.assertEqual(list(saved.references(block)), [key, 123, 0])
        with self.assertRaises(ValueError):
            saved.text_ids(data[:-1])
        with self.assertRaises(struct.error):
            list(saved.references(prefix))
