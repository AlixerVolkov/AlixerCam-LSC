"""Validate SquashFS APP header and partition size offline."""
import struct
from pathlib import Path
LIMIT = 0x500000

def check(data):
    if len(data) < 96 or len(data) > LIMIT:
        raise ValueError('Invalid APP length')
    magic, _, _, block, _, comp, _, _, _, major, minor = struct.unpack_from('<5I6H', data)
    used = struct.unpack_from('<Q', data, 40)[0]
    if magic != 0x73717368 or (major, minor) != (4, 0) or comp != 4 or block != 131072:
        raise ValueError('Unexpected SquashFS format')
    if not 96 <= used <= len(data):
        raise ValueError('Invalid bytes_used')
    return {'bytes_used': used, 'partition_free': LIMIT-used}

if __name__ == '__main__':
    import argparse
    p = argparse.ArgumentParser()
    p.add_argument('app', type=Path)
    print(check(p.parse_args().app.read_bytes()))
