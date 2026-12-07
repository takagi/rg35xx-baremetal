#!/usr/bin/env python3
"""Read, change and write the vendor U-Boot's environment (the card's 3rd partition).

The environment is a single copy in the first 128KB of the partition: a CRC32 of bytes 4..0x20000, stored
little-endian in bytes 0..4, then NAME=VALUE strings each ending in a NUL, the last followed by a second NUL, and
zeros to the end. U-Boot ignores the whole environment if the CRC is wrong.

    python3 scripts/make_env.py /dev/sdX3 --print
    python3 scripts/make_env.py /dev/sdX3 --set bootdelay=1 -o env.img
    dd if=env.img of=/dev/sdX3 conv=fsync

Variables keep their order; a new one goes at the end. The input may be the partition itself or an image of it.
"""
import argparse
import struct
import sys
import zlib

ENV_SIZE = 0x20000


def read_env(path):
    with open(path, 'rb') as f:
        data = f.read(ENV_SIZE)
    if len(data) != ENV_SIZE:
        sys.exit(f'{path}: only {len(data)} bytes, an environment is {ENV_SIZE}')
    stored = struct.unpack('<I', data[:4])[0]
    if stored != zlib.crc32(data[4:]) & 0xffffffff:
        print(f'{path}: warning: bad CRC, U-Boot would ignore this environment', file=sys.stderr)
    pairs = []
    for entry in data[4:].split(b'\0\0', 1)[0].split(b'\0'):
        if entry:
            name, _, value = entry.partition(b'=')
            pairs.append([name.decode(), value.decode()])
    return pairs


def write_env(path, pairs):
    body = b''.join(f'{name}={value}'.encode() + b'\0' for name, value in pairs) + b'\0'
    if len(body) > ENV_SIZE - 4:
        sys.exit(f'environment is {len(body)} bytes, more than fits in {ENV_SIZE - 4}')
    body = body.ljust(ENV_SIZE - 4, b'\0')
    with open(path, 'wb') as f:
        f.write(struct.pack('<I', zlib.crc32(body) & 0xffffffff) + body)


def main():
    p = argparse.ArgumentParser(description="Read, change and write the vendor U-Boot's environment.")
    p.add_argument('input', help='env partition or image')
    p.add_argument('--print', action='store_true', help='list the variables')
    p.add_argument('--set', action='append', default=[], metavar='NAME=VALUE')
    p.add_argument('--unset', action='append', default=[], metavar='NAME')
    p.add_argument('-o', '--output', help='where to write the changed environment')
    args = p.parse_args()

    pairs = read_env(args.input)
    for item in args.set:
        name, eq, value = item.partition('=')
        if not eq or not name:
            sys.exit(f'--set {item}: expected NAME=VALUE')
        for pair in pairs:
            if pair[0] == name:
                pair[1] = value
                break
        else:
            pairs.append([name, value])
    for name in args.unset:
        pairs = [pair for pair in pairs if pair[0] != name]

    if args.print or not args.output:
        for name, value in pairs:
            print(f'{name}={value}')
    if args.output:
        write_env(args.output, pairs)
    elif args.set or args.unset:
        print('(not written: give -o)', file=sys.stderr)


if __name__ == '__main__':
    main()
