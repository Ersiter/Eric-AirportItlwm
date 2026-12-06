#!/usr/bin/env python3
"""kextvtab.py <kext Mach-O (thin or fat)> <out dir> [class-regex]
Reads the C++ vtables of a standalone x86_64 kext (MH_KEXT_BUNDLE with classic relocations, as shipped in
/System/Library/Extensions and in Apple's Kernel Debug Kit) and writes one <Class>.vtable.txt per class in the layout of
WTLKcAbi's dump: '# Class: N slots (0xBYTES bytes)' then 'slot<TAB>offset<TAB>symbol', slots 0 and 1 being the
offset-to-top and RTTI entries ('-'), a '-' meaning an empty slot. A slot is resolved from the relocation at its address:
an external relocation names an imported symbol, a local one (or a plain stored address) is looked up among this kext's
own symbols. Prints '<Class> <slots> <sha256 of the symbols>' lines, so builds can be compared without WTLKcAbi.
"""
import bisect
import hashlib
import os
import re
import struct
import sys

path, outdir = sys.argv[1], sys.argv[2]
want = re.compile(sys.argv[3]) if len(sys.argv) > 3 else None
data = open(path, 'rb').read()

# fat -> x86_64 slice
if struct.unpack('>I', data[:4])[0] == 0xcafebabe:
    n = struct.unpack('>I', data[4:8])[0]
    for i in range(n):
        cpu, _sub, off, size, _al = struct.unpack('>5I', data[8 + 20 * i:28 + 20 * i])
        if cpu == 0x01000007:
            data = data[off:off + size]
            break
    else:
        raise SystemExit('no x86_64 slice')
magic, cputype, _s, filetype, ncmds, _sz, _fl, _r = struct.unpack_from('<8I', data)
assert magic == 0xfeedfacf and cputype == 0x01000007, 'not an x86_64 Mach-O'

segs, symtab, dysym = [], None, None
p = 32
for _ in range(ncmds):
    cmd, cs = struct.unpack_from('<II', data, p)
    if cmd == 0x19:
        name = data[p + 8:p + 24].split(b'\0')[0].decode()
        vmaddr, vmsize, fileoff, filesize = struct.unpack_from('<4Q', data, p + 24)
        segs.append((name, vmaddr, vmsize, fileoff, filesize))
    elif cmd == 0x2:
        symtab = struct.unpack_from('<4I', data, p + 8)
    elif cmd == 0xb:
        dysym = struct.unpack_from('<18I', data, p + 8)
    p += cs
assert segs and symtab and dysym, 'missing segments or symbol tables'
symoff, nsyms, stroff, strsize = symtab


def cstr(off):
    end = data.index(b'\0', stroff + off)
    return data[stroff + off:end].decode('utf-8', 'replace')


syms = []                       # (value, name, type) for defined symbols
by_index = []
for i in range(nsyms):
    n_strx, n_type, n_sect, _desc, n_value = struct.unpack_from('<IBBHQ', data, symoff + 16 * i)
    name = cstr(n_strx)
    by_index.append(name)
    if not (n_type & 0xe0) and (n_type & 0x0e) == 0x0e and n_value and name:        # N_SECT, not a debug (stab) entry
        syms.append((n_value, name))
syms.sort()
addrs = [a for a, _ in syms]
by_addr = {}
for a, nm in syms:
    by_addr.setdefault(a, nm)


def file_off(va):
    for _n, vmaddr, vmsize, fileoff, filesize in segs:
        if vmaddr <= va < vmaddr + min(vmsize, filesize or vmsize):
            return fileoff + va - vmaddr
    return None


# relocations: classic relocation_info {int32 address; uint32 symbolnum:24 pcrel:1 length:2 extern:1 type:4}
extrelo, nextrel, locrelo, nlocrel = dysym[14], dysym[15], dysym[16], dysym[17]
base_candidates = [segs[0][1]] + [s[1] for s in segs if s[0] in ('__DATA', '__DATA_CONST', '__DATA_DIRTY')]
ext = {}
loc = {}
for i in range(nextrel):
    r_addr, packed = struct.unpack_from('<iI', data, extrelo + 8 * i)
    ext[r_addr] = packed & 0xffffff
for i in range(nlocrel):
    r_addr, packed = struct.unpack_from('<iI', data, locrelo + 8 * i)
    loc[r_addr] = packed & 0xffffff


def pick_base():
    """The relocation base is the first segment's address or the first writable one's; take the one under which the
    first vtable's slots resolve to symbols."""
    probe = [(a, nm) for a, nm in syms if nm.startswith('__ZTV')][:5]
    for base in base_candidates:
        score = 0
        for a, _nm in probe:
            for k in range(2, 8):
                rel = a + 8 * k - base
                if rel in ext or rel in loc:
                    score += 1
        if score:
            return base
    return base_candidates[0]


base = pick_base()


def slot_symbol(va):
    rel = va - base
    if rel in ext:
        idx = ext[rel]
        return by_index[idx] if idx < len(by_index) else '?'
    fo = file_off(va)
    if fo is None:
        return '-'
    val = struct.unpack_from('<Q', data, fo)[0]
    if rel in loc or val:
        return by_addr.get(val) or ('@0x%x' % val)
    return '-'


os.makedirs(outdir, exist_ok=True)
vtabs = [(a, nm) for a, nm in syms if nm.startswith('__ZTV')]
printed = 0
for a, nm in vtabs:
    cls = nm[5:]
    m = re.match(r'(\d+)(\w+)', cls)
    if not m:
        continue
    cname = m.group(2)[:int(m.group(1))]
    if want and not want.search(cname):
        continue
    nxt = addrs[bisect.bisect_right(addrs, a)] if bisect.bisect_right(addrs, a) < len(addrs) else a + 16
    total = (nxt - a) // 8
    rows = []
    for k in range(total):
        rows.append(slot_symbol(a + 8 * k) if k >= 2 else '-')
    while len(rows) > 2 and rows[-1] == '-':
        rows.pop()
    body = [s for s in rows[2:]]
    h = hashlib.sha256(('\n'.join(body) + '\n').encode()).hexdigest()
    with open(os.path.join(outdir, cname + '.vtable.txt'), 'w') as f:
        f.write('# %s: %d slots (0x%x bytes)\n' % (cname, len(rows), 8 * len(rows)))
        for k, s in enumerate(rows):
            f.write('%d\t0x%x\t%s\n' % (k, 8 * k, s))
    print('%s %d %s' % (cname, len(body), h))
    printed += 1
print('# classes', printed, 'relocation base 0x%x' % base, 'ext', len(ext), 'loc', len(loc), file=sys.stderr)
