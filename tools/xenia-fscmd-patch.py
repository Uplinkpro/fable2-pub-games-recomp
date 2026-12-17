"""Writes a Xenia Canary game patch that logs every fscommand through DbgPrint.

Usage: python tools/xenia-fscmd-patch.py <xenia folder>   (writes <xenia folder>/patches/...)

The game's GFx fscommand handler, sub_821400B8(handler, movie, command, args), starts with
`mflr r12`. The patch replaces that instruction with a branch to a code cave at the end of the
code section (0x824D0600-0x824E0000 is all zero in the loaded image), which calls the game's own
DbgPrint import ("[fscmd] %s|%s", command, args), restores r3-r6 and LR, runs `mflr r12` and
branches back. Xenia logs DbgPrint as "(DbgPrint) [fscmd] command|args", the same text the recomp's
hook in src/diag_hooks.cpp logs, so tools/fscmd-diff.py can compare the two logs.

Only for the retail XBLA package: title 5841091D, module hash AEB4E27EC97D9314.
"""
import pathlib
import sys

HANDLER = 0x821400B8      # fscommand handler, first instruction `mflr r12`
DBGPRINT = 0x824CFB34     # import thunk for xboxkrnl DbgPrint
CAVE = 0x824D0700         # inside the zero-filled tail of the code section
FMT = b'[fscmd] %s|%s'
MODULE_HASH = 'AEB4E27EC97D9314'


def d_form(op, rt, ra, d):
    return (op << 26) | (rt << 21) | (ra << 16) | (d & 0xFFFF)


def stwu(rs, d, ra): return d_form(37, rs, ra, d)
def stw(rs, d, ra): return d_form(36, rs, ra, d)
def lwz(rt, d, ra): return d_form(32, rt, ra, d)
def addi(rt, ra, si): return d_form(14, rt, ra, si)
def addis(rt, ra, si): return d_form(15, rt, ra, si)
def cmpwi0(ra): return d_form(11, 0, ra, 0)          # cmpwi cr0, ra, 0
def mr(ra, rs): return (31 << 26) | (rs << 21) | (ra << 16) | (rs << 11) | (444 << 1)


MFLR_R0, MTLR_R0, MFLR_R12 = 0x7C0802A6, 0x7C0803A6, 0x7D8802A6


def branch(pc, target, link=False):
    off = target - pc
    assert -(1 << 25) <= off < (1 << 25) and off % 4 == 0
    return (18 << 26) | (off & 0x03FFFFFC) | (1 if link else 0)


def bne_skip_one():          # bne cr0, +8 (skip the next instruction)
    return (16 << 26) | (4 << 21) | (2 << 16) | 8


def build():
    fmt_addr = CAVE + 0x80
    hi = ((fmt_addr + 0x8000) >> 16) & 0xFFFF
    lo = fmt_addr & 0xFFFF
    nul = len(FMT)           # offset of the terminating NUL from the format string
    code = [
        stwu(1, -128, 1),
        MFLR_R0,
        stw(0, 96, 1),
        stw(3, 80, 1), stw(4, 84, 1), stw(5, 88, 1), stw(6, 92, 1),
        addis(3, 0, hi), addi(3, 3, lo),            # r3 = format
        mr(4, 5), cmpwi0(4), bne_skip_one(), addi(4, 3, nul),   # r4 = command or ""
        mr(5, 6), cmpwi0(5), bne_skip_one(), addi(5, 3, nul),   # r5 = args or ""
        None,                                        # bl DbgPrint
        lwz(0, 96, 1), MTLR_R0,
        lwz(3, 80, 1), lwz(4, 84, 1), lwz(5, 88, 1), lwz(6, 92, 1),
        addi(1, 1, 128),
        MFLR_R12,                                    # the instruction the branch replaced
        None,                                        # b HANDLER + 4
    ]
    words = []
    for i, w in enumerate(code):
        pc = CAVE + 4 * i
        if w is None:
            w = branch(pc, DBGPRINT, link=True) if i < len(code) - 1 else branch(pc, HANDLER + 4)
        words.append((pc, w))
    assert CAVE + 4 * len(code) <= fmt_addr
    return words, fmt_addr


def main():
    words, fmt_addr = build()
    out = pathlib.Path(sys.argv[1]) / 'patches' / '5841091D - Fable II Pub Games (fscommand log).patch.toml'
    out.parent.mkdir(parents=True, exist_ok=True)
    lines = [
        'title_name = "Fable II Pub Games"',
        'title_id = "5841091D"',
        f'hash = "{MODULE_HASH}"',
        '',
        '[[patch]]',
        '    name = "Log fscommands through DbgPrint"',
        '    desc = "Phase 5 validation: logs every fscommand as (DbgPrint) [fscmd] command|args."',
        '    author = "fablepub-recomp"',
        '    is_enabled = true',
        '',
    ]
    for pc, w in words:
        lines += ['    [[patch.be32]]', f'        address = 0x{pc:08X}', f'        value = 0x{w:08X}']
    # Format string, NUL-terminated (the cave is zero-filled, but write the NUL anyway).
    for i, b in enumerate(FMT + b'\0'):
        lines += ['    [[patch.be8]]', f'        address = 0x{fmt_addr + i:08X}', f'        value = 0x{b:02X}']
    # Last: divert the handler's first instruction into the cave.
    lines += ['    [[patch.be32]]', f'        address = 0x{HANDLER:08X}', f'        value = 0x{branch(HANDLER, CAVE):08X}']
    out.write_text('\n'.join(lines) + '\n', encoding='utf-8')
    print(out)


if __name__ == '__main__':
    main()
