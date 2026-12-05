import struct
import unittest
from tools.check_app import check

class AppTests(unittest.TestCase):
    def test_header(self):
        data = bytearray(4096)
        struct.pack_into('<5I6H', data, 0, 0x73717368, 1, 0, 131072, 0, 4, 17, 0, 1, 4, 0)
        struct.pack_into('<Q', data, 40, 4096)
        self.assertEqual(check(data)['bytes_used'], 4096)
    def test_invalid(self):
        with self.assertRaises(ValueError):
            check(bytes(96))
