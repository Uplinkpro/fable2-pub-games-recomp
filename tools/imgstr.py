"""Search a dumped guest image (base 0x82000000) for strings and the code that references them.

Usage: python tools/imgstr.py <image.bin> <regex> [--refs]
Finds ASCII and UTF-16BE strings matching the regex; with --refs, also finds
`lis rX,hi` + `addi/ori rY,rX,lo` pairs in the code section that build each string's address.
"""
import re, struct, sys

BASE = 0x82000000
CODE = (0x820A0000, 0x824D05FC)


def find_strings(img, pattern):
    rx = re.compile(pattern, re.I)
    out = []
    for m in re.finditer(rb'[\x20-\x7e]{4,}', img):
        s = m.group().decode('latin1')
        if rx.search(s):
            out.append((BASE + m.start(), 'ascii', s))
    for m in re.finditer(rb'(?:\x00[\x20-\x7e]){4,}', img):
        s = m.group().decode('utf-16-be')
        if rx.search(s):
            out.append((BASE + m.start(), 'utf16', s))
    return sorted(out)


def find_refs(img, target):
    hi = (target + 0x8000) >> 16 & 0xFFFF  # addi is signed
    lo = target & 0xFFFF
    refs = []
    start, end = CODE[0] - BASE, CODE[1] - BASE
    lis_regs = {}
    for off in range(start, end, 4):
        ins = struct.unpack('>I', img[off:off + 4])[0]
        op = ins >> 26
        if op == 15 and (ins >> 16) & 0x1F == 0:  # lis rD,imm  (addis rD,0,imm)
            if ins & 0xFFFF == hi:
                lis_regs[(ins >> 21) & 0x1F] = off
        elif op in (14, 24):  # addi / ori rD,rA,imm
            ra = (ins >> 16) & 0x1F
            if ra in lis_regs and ins & 0xFFFF == lo and off - lis_regs[ra] < 0x80:
                refs.append(BASE + off)
        elif op in (32, 34, 36, 38, 40, 44, 48, 50):  # lwz/lbz/stw/stb/lhz/sth/lfs/lfd with d(rA)
            ra = (ins >> 16) & 0x1F
            if ra in lis_regs and ins & 0xFFFF == lo and off - lis_regs[ra] < 0x80:
                refs.append(BASE + off)
    return refs


def main():
    img = open(sys.argv[1], 'rb').read()
    hits = find_strings(img, sys.argv[2])
    for addr, kind, s in hits[:80]:
        line = f'{addr:08X} {kind:5} {s[:100]!r}'
        if '--refs' in sys.argv:
            refs = find_refs(img, addr)
            line += '  refs: ' + (' '.join(f'{r:08X}' for r in refs[:6]) or '-')
        print(line)


if __name__ == '__main__':
    main()
