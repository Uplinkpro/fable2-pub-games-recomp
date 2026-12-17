"""Writes a Xenia Canary game patch that logs every fscommand through DbgPrint.

Usage: python tools/xenia-fscmd-patch.py <xenia folder> [--seed N]   (writes <xenia folder>/patches/...)

The game's GFx fscommand handler, sub_821400B8(handler, movie, command, args), starts with
`mflr r12`. The patch replaces that instruction with a branch to a code cave at the end of the
code section (0x824D0600-0x824E0000 is all zero in the loaded image), which calls the game's own
DbgPrint import ("[fscmd] %s|%s", command, args), restores r3-r6 and LR, runs `mflr r12` and
branches back. Xenia logs DbgPrint as "(DbgPrint) [fscmd] command|args", the same text the recomp's
hook in src/diag_hooks.cpp logs, so tools/fscmd-diff.py can compare the two logs.

--seed N (0-32767) adds a second patch that makes the Flash player's random numbers repeat
(scripts\\run-game.ps1 -Seed N does the same in the recomp):
- the startup seeding (sub_8247E318) uses N instead of the tick count: `li r3,N` in place of
  `bl sub_821D6910` at 0x8247E340;
- the cave re-seeds the generator on every fscommand with N + the number of fscommands so far,
  leaving out the ones whose number depends on frame timing: PauseSound|undefined (sent every
  frame), Profile|... and PlaySound|M_flitSpinImageNN (one per image a spinning Spinnerbox switch
  shows). The games draw random numbers every frame for their effects, so without this the state
  at a shuffle or roll would depend on frame timing; with PauseSound|undefined every frame, the
  state is reset each frame from a count both sides share.
The re-seeding repeats sub_8247E318: carry 362436, index 7, 8 words from an xorshift of the seed.

Only for the retail XBLA package: title 5841091D, module hash AEB4E27EC97D9314.
"""
import pathlib
import sys

HANDLER = 0x821400B8      # fscommand handler, first instruction `mflr r12`
DBGPRINT = 0x824CFB34     # import thunk for xboxkrnl DbgPrint
SEED_CALL = 0x8247E340    # bl sub_821D6910 (tick count) in sub_8247E318, the RNG seeding
GENERATOR = 0x8250336C    # Scaleform's global multiply-with-carry generator (Math.random)
CAVE = 0x824D0700         # inside the zero-filled tail of the code section
# Writable and unused: the last data page ends at 0x82520000 (0x82520000+ is read-only), the
# image is all zero from 0x82514E0C to there while the games run, and no code builds an address
# above 0x82517CA0. The code section can't hold it: the game's own stores there fault.
DATA = 0x8251FF00         # +0: seeding on (1/0), +4: current seed
FMT_ADDR = CAVE + 0x200
FMT = b'[fscmd] %s|%s'
MODULE_HASH = 'AEB4E27EC97D9314'


def d_form(op, rt, ra, d): return (op << 26) | (rt << 21) | (ra << 16) | (d & 0xFFFF)
def x_form(rs, ra, rb, xo): return (31 << 26) | (rs << 21) | (ra << 16) | (rb << 11) | (xo << 1)
def stwu(rs, d, ra): return d_form(37, rs, ra, d)
def stw(rs, d, ra): return d_form(36, rs, ra, d)
def lwz(rt, d, ra): return d_form(32, rt, ra, d)
def lbz(rt, d, ra): return d_form(34, rt, ra, d)
def addi(rt, ra, si): return d_form(14, rt, ra, si)
def addis(rt, ra, si): return d_form(15, rt, ra, si)
def ori(ra, rs, ui): return d_form(24, rs, ra, ui)
def cmpwi(ra, si): return d_form(11, 0, ra, si)       # cr0
def mr(ra, rs): return x_form(rs, ra, rs, 444)
def xor(ra, rs, rb): return x_form(rs, ra, rb, 316)
def add(rd, ra, rb): return x_form(rd, ra, rb, 266)
def rlwinm(ra, rs, sh, mb, me): return (21 << 26) | (rs << 21) | (ra << 16) | (sh << 11) | (mb << 6) | (me << 1)
def slwi(ra, rs, n): return rlwinm(ra, rs, n, 0, 31 - n)
def srwi(ra, rs, n): return rlwinm(ra, rs, 32 - n, n, 31)
def mtctr(rs): return (31 << 26) | (rs << 21) | (0x120 << 11) | (467 << 1)
def hi(a): return ((a + 0x8000) >> 16) & 0xFFFF
def lo(a): return a & 0xFFFF


MFLR_R0, MTLR_R0, MFLR_R12 = 0x7C0802A6, 0x7C0803A6, 0x7D8802A6


def assemble(base, items):
    """items: ints, ('label', name), or (kind, target) with kind in b/bl/beq/bne/bdnz."""
    labels, pc = {}, base
    for it in items:
        if isinstance(it, tuple) and it[0] == 'label':
            labels[it[1]] = pc
        else:
            pc += 4
    words, pc = [], base
    for it in items:
        if isinstance(it, tuple):
            kind, target = it
            if kind == 'label':
                continue
            t = labels.get(target, target)
            off = t - pc
            if kind in ('b', 'bl'):
                assert -(1 << 25) <= off < (1 << 25)
                w = (18 << 26) | (off & 0x03FFFFFC) | (1 if kind == 'bl' else 0)
            else:
                assert -(1 << 15) <= off < (1 << 15)
                bo, bi = {'beq': (12, 2), 'bne': (4, 2), 'bdnz': (16, 0)}[kind]
                w = (16 << 26) | (bo << 21) | (bi << 16) | (off & 0xFFFC)
        else:
            w = it
        words.append((pc, w))
        pc += 4
    return words


def build():
    nul = len(FMT)           # offset of the terminating NUL from the format string
    code = [
        stwu(1, -128, 1), MFLR_R0, stw(0, 96, 1),
        stw(3, 80, 1), stw(4, 84, 1), stw(5, 88, 1), stw(6, 92, 1),
        # --- re-seed the generator when the seed patch is on ---
        addis(7, 0, hi(DATA)), addi(7, 7, lo(DATA)),
        lwz(8, 0, 7), cmpwi(8, 0), ('beq', 'log'),
        addi(9, 0, 1),                                   # r9 = 1: counts as an event
        cmpwi(5, 0), ('beq', 'count'),
        # "Pro..." (Profile|Begin/End around Spinnerbox's sounds): timing-dependent, no count
        lbz(10, 0, 5), cmpwi(10, ord('P')), ('bne', 'flit'),
        lbz(10, 1, 5), cmpwi(10, ord('r')), ('bne', 'pause'),
        lbz(10, 2, 5), cmpwi(10, ord('o')), ('beq', 'nocount'),
        # "Pa???S..." with arguments "u...": PauseSound|undefined, sent every frame, no count
        ('label', 'pause'),
        lbz(10, 1, 5), cmpwi(10, ord('a')), ('bne', 'flit'),
        lbz(10, 5, 5), cmpwi(10, ord('S')), ('bne', 'flit'),
        cmpwi(6, 0), ('beq', 'count'),
        lbz(10, 0, 6), cmpwi(10, ord('u')), ('beq', 'nocount'),
        # arguments "M_fl??????I...": M_flitSpinImageNN, one per image a spinning switch shows
        ('label', 'flit'),
        cmpwi(6, 0), ('beq', 'count'),
        lbz(10, 0, 6), cmpwi(10, ord('M')), ('bne', 'count'),
        lbz(10, 1, 6), cmpwi(10, ord('_')), ('bne', 'count'),
        lbz(10, 2, 6), cmpwi(10, ord('f')), ('bne', 'count'),
        lbz(10, 3, 6), cmpwi(10, ord('l')), ('bne', 'count'),
        lbz(10, 10, 6), cmpwi(10, ord('I')), ('bne', 'count'),
        ('label', 'nocount'),
        addi(9, 0, 0),
        ('label', 'count'),
        lwz(8, 4, 7), add(8, 8, 9), stw(8, 4, 7),
        addis(11, 0, hi(GENERATOR)), addi(11, 11, lo(GENERATOR)),
        addi(10, 0, 7), stw(10, 36, 11),
        addis(10, 0, 5), ori(10, 10, 0x87C4), stw(10, 32, 11),   # carry 362436
        addi(10, 0, 8), mtctr(10),
        ('label', 'xorshift'),
        slwi(10, 8, 13), xor(8, 8, 10),
        srwi(10, 8, 17), xor(8, 8, 10),
        slwi(10, 8, 5), xor(8, 8, 10),
        stw(8, 0, 11), addi(11, 11, 4),
        ('bdnz', 'xorshift'),
        # --- log through DbgPrint ---
        ('label', 'log'),
        addis(3, 0, hi(FMT_ADDR)), addi(3, 3, lo(FMT_ADDR)),
        mr(4, 5), cmpwi(4, 0), ('bne', 'cmd_ok'), addi(4, 3, nul), ('label', 'cmd_ok'),
        mr(5, 6), cmpwi(5, 0), ('bne', 'args_ok'), addi(5, 3, nul), ('label', 'args_ok'),
        ('bl', DBGPRINT),
        lwz(0, 96, 1), MTLR_R0,
        lwz(3, 80, 1), lwz(4, 84, 1), lwz(5, 88, 1), lwz(6, 92, 1),
        addi(1, 1, 128),
        MFLR_R12,                                        # the instruction the branch replaced
        ('b', HANDLER + 4),
    ]
    words = assemble(CAVE, code)
    assert words[-1][0] < FMT_ADDR
    return words


def be32(addr, value):
    return ['    [[patch.be32]]', f'        address = 0x{addr:08X}', f'        value = 0x{value:08X}']


def main():
    seed = None
    if '--seed' in sys.argv:
        seed = int(sys.argv[sys.argv.index('--seed') + 1], 0)
        assert 0 <= seed <= 0x7FFF, 'seed must be 0-32767'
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
    for pc, w in build():
        lines += be32(pc, w)
    # Format string, NUL-terminated (the cave is zero-filled, but write the NUL anyway).
    for i, b in enumerate(FMT + b'\0'):
        lines += ['    [[patch.be8]]', f'        address = 0x{FMT_ADDR + i:08X}', f'        value = 0x{b:02X}']
    # Last: divert the handler's first instruction into the cave.
    lines += be32(HANDLER, assemble(HANDLER, [('b', CAVE)])[0][1])
    if seed is not None:
        lines += ['', '[[patch]]', '    name = "Fixed random seed"',
                  f'    desc = "Seeds the Flash player\'s random numbers with {seed} and re-seeds them on every fscommand (Phase 5 validation)."',
                  '    author = "fablepub-recomp"', '    is_enabled = true', '']
        lines += be32(SEED_CALL, addi(3, 0, seed)) + be32(DATA, 1) + be32(DATA + 4, seed)
    out.write_text('\n'.join(lines) + '\n', encoding='utf-8')
    print(out)


if __name__ == '__main__':
    main()
