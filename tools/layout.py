"""Offline LSC3206233 SPI layout validation; never writes to devices."""
import hashlib
from pathlib import Path

PARTITIONS = (('UBOOT',0x32000),('ENV',0x1000),('ENVBK',0x1000),('DTB',0xc000),('KERNEL',0x180000),('ROOTFS',0x100000),('CONFIG',0x40000),('APP',0x500000))

def inspect(data):
    if len(data) != 0x800000:
        raise ValueError('Expected exactly 8 MiB')
    offset = 0
    result = []
    for name, size in PARTITIONS:
        result.append((name, offset, size, hashlib.sha256(data[offset:offset+size]).hexdigest()))
        offset += size
    return result

if __name__ == '__main__':
    import argparse
    parser = argparse.ArgumentParser()
    parser.add_argument('image', type=Path)
    args = parser.parse_args()
    for row in inspect(args.image.read_bytes()):
        print(*row)
