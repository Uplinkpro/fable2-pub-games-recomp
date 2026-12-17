"""Compares the fscommand streams of a recomp run and a Xenia run (Phase 5 validation).

Usage: python tools/fscmd-diff.py <recomp.log> <xenia.log> [--drop REGEX] [--all] [--fold]

Reads the "[fscmd] command|args" lines that src/diag_hooks.cpp logs in the recomp and that
tools/xenia-fscmd-patch.py makes Xenia log through DbgPrint and prints a unified diff. The games
send "PauseSound|undefined" every frame, so where it falls between other commands depends on frame
timing: it is left out unless --all is given. --fold also folds runs of the same line into one.
Exit code 0 when the streams match, 1 when they differ.
"""
import argparse
import difflib
import re
import sys

LINE = re.compile(r'\[fscmd\] (.*)$')


def read(path, drop):
    out = []
    with open(path, encoding='utf-8', errors='replace') as f:
        for raw in f:
            m = LINE.search(raw.rstrip('\r\n'))
            if not m:
                continue
            cmd = m.group(1).rstrip()
            if drop and drop.search(cmd):
                continue
            out.append(cmd)
    return out


def fold(cmds):
    out = []
    for c in cmds:
        if out and out[-1][0] == c:
            out[-1][1] += 1
        else:
            out.append([c, 1])
    return [c for c, _ in out]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('recomp')
    ap.add_argument('xenia')
    ap.add_argument('--drop', help='regex of further command lines to ignore')
    ap.add_argument('--all', action='store_true', help='keep the per-frame PauseSound|undefined')
    ap.add_argument('--fold', action='store_true', help='fold runs of the same line into one')
    a = ap.parse_args()
    patterns = ([] if a.all else [r'^PauseSound\|undefined$']) + ([a.drop] if a.drop else [])
    drop = re.compile('|'.join(f'(?:{p})' for p in patterns)) if patterns else None
    r, x = read(a.recomp, drop), read(a.xenia, drop)
    if a.fold:
        r, x = fold(r), fold(x)
    print(f'recomp: {len(r)} commands, xenia: {len(x)} commands')
    diff = list(difflib.unified_diff(x, r, 'xenia', 'recomp', n=3, lineterm=''))
    if not diff:
        print('identical')
        return 0
    print('\n'.join(diff))
    return 1


if __name__ == '__main__':
    sys.exit(main())
