#!/usr/bin/env python3
"""vtcheck.py <our vt dir (kextvtab of our Debug kext)> <apple vt dir (kextvtab of IO80211Family)> <apple Skywalk vt dir> Ours=Apple ...

Slot-exact check of our classes against Apple's vtables of one macOS build. For each 'Ours=Apple' pair (our class and the Apple
class it derives from), every slot of Apple's table must, in our table, either hold the same symbol (inherited) or hold our
own override whose method name and parameters equal Apple's at that slot. Reports every misaligned slot; exit status 1 if any.
A slot Apple's dump could not name ('@0x...') is skipped."""
import os
import re
import sys

args = sys.argv[1:]
allow_inherited_drift = False
if '--allow-inherited-drift' in args:
    allow_inherited_drift = True
    args.remove('--allow-inherited-drift')
tahoe_25d = '--tahoe-25d2140' in args
if tahoe_25d:
    args.remove('--tahoe-25d2140')
ours_dir, apple_dir, sky_dir = args[:3]
pairs = [a.split('=') for a in args[3:]]


def load(p):
    out = [l.rstrip('\n').split('\t')[2] for l in open(p) if not l.startswith('#')]
    while out and out[0] == '-':
        out = out[1:]
    while out and out[-1] == '-':
        out = out[:-1]
    if not out:
        print(f"Empty vtable: {p}", file=sys.stderr)
        sys.exit(2)
    return out


def rest(sym):
    m = re.match(r'__ZN?K?(\d+)(.*)', sym)
    if not m:
        return sym
    n = int(m.group(1))
    cls = m.group(2)[:n]
    tail = m.group(2)[n:]
    # Expand Itanium C++ ABI back-reference S_ to the enclosing class name
    # so overrides like AirportItlwm::probe(IOService*, int*) match IOService::probe(S_*, int*).
    return tail.replace('S_', f'{n}{cls}')


def klass(sym):
    m = re.match(r'__ZNK?(\d+)(.*)', sym)
    return m.group(2)[:int(m.group(1))] if m else ''


def method_name(sym):
    m = re.match(r'__ZNK?(\d+)(.*)', sym)
    if not m:
        return ''
    rest_str = m.group(2)[int(m.group(1)):]
    m2 = re.match(r'(\d+)(\w+)', rest_str)
    return m2.group(2)[:int(m2.group(1))] if m2 else ''


def is_inherited_decl_drift(asym, osym):
    """True when neither slot is an AirportItlwm* override and both refer to the
    same Apple inherited method name (differing only in const, intermediate base
    class, or typedef) or a MacKernelSDK _RESERVED placeholder."""
    if klass(osym).startswith('AirportItlwm') or klass(asym).startswith('AirportItlwm'):
        return False
    am, om = method_name(asym), method_name(osym)
    if am and om and am == om:
        return True
    if om.startswith('_RESERVED'):
        return True
    return False


def apple_table(cls):
    for d in (apple_dir, sky_dir):
        p = os.path.join(d, cls + '.vtable.txt')
        if os.path.exists(p):
            slots = load(p)
            # fb3e756's 25D2140 layout, cross-checked against its booted kext.
            # Transform the independent 25E246 baseline, never the candidate.
            if tahoe_25d and cls == 'IO80211Controller':
                i = slots.index('__ZN17IO80211Controller22enableVirtualInterfaceEP23IO80211VirtualInterface')
                slots[i:i] = [
                    '__ZN17IO80211Controller21getDEVICE_ORIENTATIONEP23IO80211SkywalkInterfaceP29apple80211_device_orientation',
                    '__ZN17IO80211Controller21setDEVICE_ORIENTATIONEP23IO80211SkywalkInterfaceP29apple80211_device_orientation',
                    '__ZN17IO80211Controller18getACCESSORY_STATEEP23IO80211SkywalkInterfaceP32apple80211_device_accessory_info',
                    '__ZN17IO80211Controller18setACCESSORY_STATEEP23IO80211SkywalkInterfaceP32apple80211_device_accessory_info',
                    '__ZN17IO80211Controller21getPOWERTABLE_VERSIONEP23IO80211SkywalkInterfaceP34apple80211_powertable_version_data',
                ]
            if tahoe_25d and cls in ('IO80211AWDLProtocol', 'IO80211SapProtocol', 'IO80211VirtualInterface'):
                i = slots.index('__ZN23IO80211VirtualInterface14p2pMulticastTxEjb')
                if slots[i + 1] != '__ZN23IO80211VirtualInterface22signalMulticastPacketsEjj':
                    raise SystemExit('unexpected 25E246 multicast layout')
                del slots[i:i + 2]
            return slots
    raise SystemExit('no Apple table for ' + cls)


bad = 0
for ours, apple in pairs:
    o = load(os.path.join(ours_dir, ours + '.vtable.txt'))
    a = apple_table(apple)
    mis, skipped, inherited_ok, override_ok, drift = [], 0, 0, 0, 0
    for i, asym in enumerate(a):
        if i >= len(o):
            mis.append((i, asym, '<missing: our table ends at %d>' % len(o)))
            continue
        osym = o[i]
        if asym.startswith('@'):
            skipped += 1
            continue
        mine = klass(osym).startswith('AirportItlwm')
        if osym == asym:
            inherited_ok += 1
        elif (mine or '_itl27' in osym) and (asym == '___cxa_pure_virtual' or rest(osym) == rest(asym)):
            override_ok += 1
        elif allow_inherited_drift and is_inherited_decl_drift(asym, osym):
            drift += 1
        else:
            mis.append((i, asym, osym))
    extra = len(o) - len(a)
    drift_note = (', inherited drift %d' % drift) if drift else ''
    print('%s (on %s): our %d slots, Apple %d; inherited ok %d, overrides ok %d, skipped %d, our extra %d%s, MISALIGNED %d' %
          (ours, apple, len(o), len(a), inherited_ok, override_ok, skipped, extra, drift_note, len(mis)))
    for i, asym, osym in mis[:15]:
        print('    slot %d: Apple %s | ours %s' % (i, asym[:90], osym[:90]))
    bad += len(mis)
sys.exit(1 if bad else 0)
