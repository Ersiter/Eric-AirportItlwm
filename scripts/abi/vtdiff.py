#!/usr/bin/env python3
"""vtdiff.py <dirA> <dirB> [class...]: slot-level diff of two kextvtab.py dumps (symbols only; a slot whose target has
no symbol in the kext, written '@0x..', counts as an unnamed LOCAL slot and equals any other unnamed slot)."""
import difflib
import os
import sys

a, b = sys.argv[1], sys.argv[2]
classes = sys.argv[3:]


def load(p):
    out = [l.rstrip('\n').split('\t')[2] for l in open(p) if not l.startswith('#')]
    while out and out[0] == '-':
        out = out[1:]
    while out and out[-1] == '-':
        out = out[:-1]
    return ['<local>' if s.startswith('@') else s for s in out]


if not classes:
    classes = sorted(set(f[:-len('.vtable.txt')] for f in os.listdir(a)) & set(f[:-len('.vtable.txt')] for f in os.listdir(b)))
for c in classes:
    pa, pb = os.path.join(a, c + '.vtable.txt'), os.path.join(b, c + '.vtable.txt')
    if not (os.path.exists(pa) and os.path.exists(pb)):
        print('## %s: only in %s' % (c, a if os.path.exists(pa) else b))
        continue
    x, y = load(pa), load(pb)
    sm = difflib.SequenceMatcher(None, x, y, autojunk=False)
    ops = [o for o in sm.get_opcodes() if o[0] != 'equal']
    print('## %s: %d -> %d slots%s' % (c, len(x), len(y), '' if ops else '  (identical symbols)'))
    for tag, i1, i2, j1, j2 in ops:
        print('   %s  old[%d:%d]  new[%d:%d]' % (tag, i1, i2, j1, j2))
        for s in x[i1:i2][:12]:
            print('      - %s' % s)
        for s in y[j1:j2][:12]:
            print('      + %s' % s)
        if i2 - i1 > 12 or j2 - j1 > 12:
            print('      ...')
