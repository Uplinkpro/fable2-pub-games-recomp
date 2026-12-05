"""Summarise SWF/GFX files: header, ActionScript bytes, and host-call strings."""
import sys, zlib, struct, re

TAGS = {12: 'DoAction', 59: 'DoInitAction', 82: 'DoABC', 72: 'DoABC(old)', 39: 'DefineSprite',
        1000: 'GFx_ExporterInfo', 1001: 'GFx_DefineExternalImage', 1009: 'GFx_DefineExternalImage2'}

for path in sys.argv[1:]:
    raw = open(path, 'rb').read()
    magic, ver = raw[:3], raw[3]
    body = raw[8:]
    if magic in (b'CWS', b'CFX'):
        body = zlib.decompress(body)
    nbits = body[0] >> 3
    rect_bytes = (5 + nbits * 4 + 7) // 8
    p = rect_bytes + 4
    sizes = {}

    def walk(buf, p, end):
        while p < end:
            hdr = struct.unpack('<H', buf[p:p + 2])[0]
            code, ln = hdr >> 6, hdr & 0x3F
            p += 2
            if ln == 0x3F:
                ln = struct.unpack('<I', buf[p:p + 4])[0]
                p += 4
            if code == 39:
                walk(buf, p + 4, p + ln)
            name = TAGS.get(code, None)
            if name:
                sizes[name] = sizes.get(name, 0) + ln
            if code == 0 and end == len(buf):
                break
            p += ln

    try:
        walk(body, p, len(body))
    except Exception as e:
        sizes['parse_error'] = str(e)
    calls = sorted(set(m.decode() for m in re.findall(rb'(?:fscommand|ExternalInterface|_global\.gfx\w*|gfx\w+)', body)))
    print(f"{path.split(chr(92))[-1]:<28} magic={magic.decode()} v{ver} size={len(body)} {sizes}")
    if calls:
        print('   host hooks:', ', '.join(calls[:12]))
