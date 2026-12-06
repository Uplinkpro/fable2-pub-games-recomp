"""Scan generated ReXGlue code for functions that write callee-saved GPRs (r14-r31)
without saving them first. Compiled PowerPC code never does that, so each hit is a
function-boundary error, a setjmp/longjmp-style routine, or hand-written assembly.

Usage: python tools/nvscan.py generated/default [sub_XXXXXXXX ...]
With function names, prints each one's save/write summary instead of the global report.
"""
import os, re, sys
from collections import defaultdict

FUNC_RE = re.compile(r'^DEFINE_REX_FUNC\((\w+)\)')
ASM_RE = re.compile(r'^\s*// (\S+)\s*(.*)$')
SAVE_HELPER_RE = re.compile(r'__savegprlr_(\d+)\(')
STORE_PREFIXES = ('st',)
NON_WRITING = ('cmp', 'mt', 'tw', 'td', 'b', 'dcb', 'icb', 'sync', 'eieio', 'isync', 'nop')


def parse(gen_dir):
    funcs = {}
    for name in sorted(os.listdir(gen_dir)):
        if not re.match(r'.*_recomp\.\d+\.cpp$', name):
            continue
        cur = None
        with open(os.path.join(gen_dir, name), encoding='utf-8', errors='replace') as fh:
            for line in fh:
                m = FUNC_RE.match(line)
                if m:
                    cur = m.group(1)
                    funcs[cur] = {'asm': [], 'save_from': None, 'file': name}
                    continue
                if cur is None:
                    continue
                s = SAVE_HELPER_RE.search(line)
                if s:
                    n = int(s.group(1))
                    f = funcs[cur]
                    f['save_from'] = n if f['save_from'] is None else min(f['save_from'], n)
                a = ASM_RE.match(line)
                if a:
                    funcs[cur]['asm'].append((a.group(1), a.group(2)))
    return funcs


def analyse(f):
    saved = set()
    if f['save_from'] is not None:
        saved.update(range(f['save_from'], 32))
    written = []
    for op, args in f['asm']:
        ops = [x.strip() for x in args.split(',')]
        if op.startswith(STORE_PREFIXES):
            # stw rS,d(r1) / std rS,d(r1) / stmw rS,d(r1) save callee-saved regs.
            if len(ops) >= 2 and ops[1].endswith('(r1)'):
                r = re.match(r'r(\d+)$', ops[0])
                if r:
                    n = int(r.group(1))
                    if op.startswith('stmw'):
                        saved.update(range(n, 32))
                    elif n >= 14:
                        saved.add(n)
            continue
        if op.startswith(NON_WRITING) or not ops or not ops[0]:
            continue
        r = re.match(r'r(\d+)$', ops[0])
        if r and int(r.group(1)) >= 14:
            n = int(r.group(1))
            if n not in saved:
                written.append((n, op, args))
    return saved, written


def main():
    gen_dir = sys.argv[1]
    funcs = parse(gen_dir)
    if len(sys.argv) > 2:
        for name in sys.argv[2:]:
            f = funcs.get(name)
            if not f:
                print(name, 'not found')
                continue
            saved, written = analyse(f)
            print(f"{name} ({f['file']}, {len(f['asm'])} instrs) saves r{min(saved) if saved else '-'}..r31"
                  f" {'(none)' if not saved else ''}; unsaved writes: "
                  + (', '.join(sorted({f'r{n}' for n, _, _ in written})) or 'none'))
            for n, op, args in written[:6]:
                print(f'    {op} {args}')
        return
    hits = defaultdict(list)
    for name, f in funcs.items():
        saved, written = analyse(f)
        if written:
            regs = sorted({n for n, _, _ in written})
            hits[tuple(regs)].append((name, len(f['asm']), written[0]))
    total = sum(len(v) for v in hits.values())
    print(f'{len(funcs)} functions scanned, {total} write callee-saved GPRs without saving them')
    for regs, items in sorted(hits.items(), key=lambda kv: -len(kv[1])):
        print(f"  regs {','.join(f'r{n}' for n in regs)}: {len(items)} functions")
        for name, size, (n, op, args) in items[:8]:
            print(f'      {name} ({size} instrs) first: {op} {args}')


if __name__ == '__main__':
    main()
