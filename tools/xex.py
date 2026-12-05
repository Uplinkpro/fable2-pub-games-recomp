"""Read the plaintext XEX2 header: optional headers, imports, static libs, page map."""
import struct, sys

d = open(sys.argv[1], 'rb').read()
u32 = lambda o: struct.unpack('>I', d[o:o + 4])[0]
u16 = lambda o: struct.unpack('>H', d[o:o + 2])[0]

print('magic', d[:4], 'module_flags %08X' % u32(4), 'pe_off %X' % u32(8), 'sec_off %X' % u32(0x10))
count = u32(0x14)
opts = {}
for i in range(count):
    k, v = u32(0x18 + i * 8), u32(0x1C + i * 8)
    opts[k] = v

NAMES = {0x2FF: 'resource_info', 0x3FF: 'file_format', 0x5BFF: 'delta_patch', 0x80FF: 'bounding_path',
         0x10001: 'orig_base', 0x10100: 'entry_point', 0x10201: 'image_base', 0x103FF: 'imports',
         0x18002: 'checksum_ts', 0x183FF: 'orig_pe_name', 0x200FF: 'static_libs', 0x20104: 'tls_info',
         0x20200: 'stack_size', 0x20301: 'fs_cache', 0x20401: 'heap_size', 0x28002: 'page_heap',
         0x30000: 'system_flags', 0x40006: 'exec_info', 0x40201: 'title_workspace', 0x40310: 'ratings',
         0x40404: 'lan_key', 0x405FF: 'logo', 0x406FF: 'multidisc', 0x407FF: 'alt_title_ids',
         0x40801: 'extra_title_mem', 0xE10402: 'exports_by_name'}
for k, v in opts.items():
    print('  opt %08X %-16s %08X' % (k, NAMES.get(k, '?'), v))

if 0x3FF in opts:
    o = opts[0x3FF]
    print('file_format: encryption=%d compression=%d' % (u16(o + 4), u16(o + 6)))
if 0x183FF in opts:
    o = opts[0x183FF]
    print('orig_pe_name:', d[o + 4:o + u32(o)].split(b'\0')[0].decode())
if 0x40006 in opts:
    o = opts[0x40006]
    print('exec_info: media_id %08X version %08X base %08X title_id %08X disc %d/%d' %
          (u32(o), u32(o + 4), u32(o + 8), u32(o + 12), d[o + 18], d[o + 19]))
if 0x200FF in opts:
    o = opts[0x200FF]
    n = (u32(o) - 4) // 16
    print('static libs:')
    for i in range(n):
        e = o + 4 + i * 16
        name = d[e:e + 8].split(b'\0')[0].decode()
        maj, mnr, bld, qfe = u16(e + 8), u16(e + 10), u16(e + 12), u16(e + 14)
        print('   %-10s %d.%d.%d.%d' % (name, maj, mnr, bld, qfe & 0xFF))
if 0x103FF in opts:
    o = opts[0x103FF]
    strsize, libcount = u32(o + 4), u32(o + 8)
    strs = d[o + 12:o + 12 + strsize].split(b'\0')
    strs = [s.decode() for s in strs if s]
    p = o + 12 + strsize
    print('imports:')
    for i in range(libcount):
        size = u32(p)
        ver = u32(p + 0x1C)
        name_idx, recs = u16(p + 0x24), u16(p + 0x26)
        print('   %-14s version %08X  %d records' % (strs[name_idx], ver, recs))
        p += size
for k in (0x10100, 0x10201, 0x20200, 0x20401, 0x40201, 0x30000):
    if k in opts:
        print('%s = %08X' % (NAMES[k], opts[k]))

s = u32(0x10)
img_size = u32(s + 4)
flags = u32(s + 0x10C)
load = u32(s + 0x110)
pages = u32(s + 0x180)
page_size = 0x1000 if flags & 0x10000000 else 0x10000
print('security: image_size %X load_addr %08X image_flags %08X page_size %X descriptors %d' %
      (img_size, load, flags, page_size, pages))
TYPES = {1: 'code', 2: 'data', 3: 'rodata'}
addr = load
totals = {}
for i in range(pages):
    info = u32(s + 0x184 + i * 24)
    n, t = info >> 4, info & 0xF
    print('   %08X-%08X %-6s %d pages' % (addr, addr + n * page_size, TYPES.get(t, t), n))
    totals[TYPES.get(t, t)] = totals.get(TYPES.get(t, t), 0) + n * page_size
    addr += n * page_size
print('totals:', {k: '%.2f MB' % (v / 1048576) for k, v in totals.items()})
