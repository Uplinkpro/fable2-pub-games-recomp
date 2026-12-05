"""Minimal read-only STFS (LIVE/PIRS/CON) reader: header info, file list, extraction."""
import struct, sys, os

BLOCK = 0x1000

class Stfs:
    def __init__(self, path):
        self.f = open(path, 'rb')
        h = self.f.read(0xA000)
        self.h = h
        self.magic = h[0:4]
        self.header_size = struct.unpack('>I', h[0x340:0x344])[0]
        self.content_type = struct.unpack('>I', h[0x344:0x348])[0]
        self.media_id = struct.unpack('>I', h[0x354:0x358])[0]
        self.version = struct.unpack('>I', h[0x358:0x35C])[0]
        self.base_version = struct.unpack('>I', h[0x35C:0x360])[0]
        self.title_id = struct.unpack('>I', h[0x360:0x364])[0]
        self.descriptor_type = struct.unpack('>I', h[0x3A9:0x3AD])[0]
        self.display_name = h[0x411:0x411 + 0x80].decode('utf-16-be', 'ignore').split('\x00')[0]
        self.title_name = h[0x1691:0x1691 + 0x80].decode('utf-16-be', 'ignore').split('\x00')[0]
        vd = h[0x379:0x379 + 0x24]
        self.block_sep = vd[2]
        self.ft_block_count = struct.unpack('<H', vd[3:5])[0]
        self.ft_block = int.from_bytes(vd[5:8], 'little')
        self.total_alloc = struct.unpack('>I', vd[0x1C:0x20])[0]
        self.sex = (~self.block_sep) & 1          # 0 = female (1 table), 1 = male (2 tables)
        self.step = (0xAB, 0x718F) if self.sex == 0 else (0xAC, 0x723A)
        self.first_hash = (self.header_size + 0xFFF) & 0xFFFFF000

    def backing(self, b):
        s = self.sex
        r = (((b + 0xAA) // 0xAA) << s) + b
        if b < 0xAA:
            return r
        if b < 0x70E4:
            return r + (((b + 0x70E4) // 0x70E4) << s)
        return (1 << s) + r + (((b + 0x70E4) // 0x70E4) << s)

    def addr(self, b):
        return (self.backing(b) << 12) + self.first_hash

    def l0_hash_block(self, b):
        if b < 0xAA:
            return 0
        n = (b // 0xAA) * self.step[0]
        n += ((b // 0x70E4) + 1) << self.sex
        if b // 0x70E4 == 0:
            return n
        return n + (1 << self.sex)

    def next_block(self, b):
        a = (self.l0_hash_block(b) << 12) + self.first_hash + (b % 0xAA) * 0x18
        if self.sex == 1:
            a += (self.block_sep & 2) << 0xB  # top-level-only approximation
        self.f.seek(a + 0x15)
        return int.from_bytes(self.f.read(3), 'big')

    def read_block(self, b):
        self.f.seek(self.addr(b))
        return self.f.read(BLOCK)

    def chain(self, start, count, consecutive):
        b = start
        for i in range(count):
            yield b
            b = b + 1 if consecutive else self.next_block(b)

    def entries(self):
        out = []
        for b in self.chain(self.ft_block, self.ft_block_count, False):
            data = self.read_block(b)
            for i in range(0, BLOCK, 0x40):
                e = data[i:i + 0x40]
                flags = e[0x28]
                nlen = flags & 0x3F
                if nlen == 0:
                    continue
                out.append(dict(
                    name=e[:nlen].decode('ascii', 'replace'),
                    is_dir=bool(flags & 0x80), consecutive=bool(flags & 0x40),
                    blocks=int.from_bytes(e[0x29:0x2C], 'little'),
                    start=int.from_bytes(e[0x2F:0x32], 'little'),
                    parent=struct.unpack('>h', e[0x32:0x34])[0],
                    size=struct.unpack('>I', e[0x34:0x38])[0]))
        return out

    def path_of(self, ents, idx):
        parts = []
        while idx != -1:
            parts.append(ents[idx]['name'])
            idx = ents[idx]['parent']
        return '/'.join(reversed(parts))

    def extract(self, e, dest):
        remaining = e['size']
        with open(dest, 'wb') as o:
            for b in self.chain(e['start'], e['blocks'], e['consecutive']):
                d = self.read_block(b)[:min(BLOCK, remaining)]
                o.write(d)
                remaining -= len(d)
                if remaining <= 0:
                    break


if __name__ == '__main__':
    s = Stfs(sys.argv[1])
    print(f"magic={s.magic!r} title_id={s.title_id:08X} content_type={s.content_type:08X} "
          f"version={s.version:08X} media_id={s.media_id:08X} descriptor={s.descriptor_type}")
    print(f"display_name={s.display_name!r} title_name={s.title_name!r}")
    print(f"header_size={s.header_size:#x} block_sep={s.block_sep} sex={s.sex} "
          f"ft_block={s.ft_block} ft_count={s.ft_block_count} alloc_blocks={s.total_alloc}")
    ents = s.entries()
    for i, e in enumerate(ents):
        kind = 'DIR ' if e['is_dir'] else 'FILE'
        print(f"{kind} {e['size']:>10}  consec={int(e['consecutive'])} start={e['start']:>6}  {s.path_of(ents, i)}")
    if len(sys.argv) > 3:
        want, dest = sys.argv[2], sys.argv[3]
        for i, e in enumerate(ents):
            if s.path_of(ents, i).lower() == want.lower():
                s.extract(e, dest)
                print('extracted', want, '->', dest)
