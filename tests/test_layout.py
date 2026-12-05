import unittest
from tools.layout import inspect

class LayoutTests(unittest.TestCase):
    def test_layout(self):
        rows = inspect(bytes(0x800000))
        self.assertEqual(len(rows), 8)
        self.assertEqual(rows[-1][:3], ('APP', 0x300000, 0x500000))
        self.assertEqual(sum(r[2] for r in rows), 0x800000)
    def test_invalid_size(self):
        with self.assertRaises(ValueError):
            inspect(b'')
