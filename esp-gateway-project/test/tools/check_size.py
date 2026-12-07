#!/usr/bin/env python3
"""
Fail if the firmware image is close to filling its app partition (1 MB flash, no OTA).

    check_size.py BUILD_DIR [--max-percent 95]

Reads the app partition size from the built partition table binary and compares the
application image (BUILD_DIR/<project>.bin) against it.
"""
import argparse
import glob
import os
import struct
import sys

APP_TYPE = 0x00


def app_partitions(path):
    data = open(path, 'rb').read()
    parts = []
    for off in range(0, len(data), 32):
        entry = data[off:off + 32]
        if len(entry) < 32 or entry[:2] != b'\xaa\x50':
            break
        ptype, subtype, offset, size = struct.unpack('<BBII', entry[2:12])
        label = entry[12:28].rstrip(b'\0').decode(errors='replace')
        if ptype == APP_TYPE:
            parts.append((label, offset, size))
    return parts


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('build_dir')
    ap.add_argument('--max-percent', type=float, default=95.0)
    a = ap.parse_args()

    tables = glob.glob(os.path.join(a.build_dir, 'partition*.bin')) + \
        glob.glob(os.path.join(a.build_dir, 'partition_table', '*.bin'))
    images = [p for p in glob.glob(os.path.join(a.build_dir, '*.bin'))
              if not os.path.basename(p).startswith('partition')]
    if len(tables) != 1 or len(images) != 1:
        sys.exit('check_size: expected one partition table and one app image in %s, found %s and %s'
                 % (a.build_dir, tables, images))

    parts = app_partitions(tables[0])
    if not parts:
        sys.exit('check_size: no app partition in ' + tables[0])
    label, _, limit = min(parts, key=lambda p: p[2])
    size = os.path.getsize(images[0])
    pct = 100.0 * size / limit
    print('%s: %d bytes = %.1f%% of the %d-byte "%s" partition (%d bytes free, limit %.0f%%)'
          % (os.path.basename(images[0]), size, pct, limit, label, limit - size, a.max_percent))
    if pct > a.max_percent:
        sys.exit('check_size: image exceeds %.0f%% of the app partition' % a.max_percent)


if __name__ == '__main__':
    main()
