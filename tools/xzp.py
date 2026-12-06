"""List or extract files from an XUI package (.xzp, magic 'XUIZ').

Usage: python tools/xzp.py <file.xzp> [extract_dir [name_filter]]
"""
import os, struct, sys


def parse(data):
    if data[:4] != b'XUIZ':
        raise ValueError('not an XUIZ package')
    # Header: magic, flags/version u32, unknown u32, unknown u32, data offset u32 (all big-endian),
    # then u16 entry count followed by entries: u32 size, u32 offset, u8 name length, UTF-16BE name.
    hdr_size = struct.unpack('>I', data[0x10:0x14])[0]
    count = struct.unpack('>H', data[0x14:0x16])[0]
    p = 0x16
    entries = []
    for _ in range(count):
        size, off, nlen = struct.unpack('>IIB', data[p:p + 9])
        p += 9
        name = data[p:p + nlen * 2].decode('utf-16-be')
        p += nlen * 2
        entries.append((name, size, off))
    base = 0x16 + hdr_size
    return entries, base


def main():
    data = open(sys.argv[1], 'rb').read()
    entries, base = parse(data)
    out = sys.argv[2] if len(sys.argv) > 2 else None
    filt = sys.argv[3].lower() if len(sys.argv) > 3 else ''
    for name, size, off in entries:
        if filt and filt not in name.lower():
            continue
        print(f'{size:>9}  {name}')
        if out:
            dest = os.path.join(out, name.replace('\\', os.sep))
            os.makedirs(os.path.dirname(dest), exist_ok=True)
            with open(dest, 'wb') as fh:
                fh.write(data[base + off:base + off + size])


if __name__ == '__main__':
    main()
