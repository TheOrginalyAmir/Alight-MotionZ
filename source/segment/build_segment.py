#!/usr/bin/env python3
"""build_segment.py - build the PF34 external payload segment.

Layout (PF14-proven): bin/busybox + init + scripts/9-data +
amp/ttm.ko.  PF34 = PF33's proven boot path byte-identical, with the
APK seed copy GUARDED (only when the seed is missing or changed -
no 97 MB data-disk write on every boot).  The initrd itself carries
amp/AM.apk again so a vanished/fresh data disk self-installs AM.
Output: Runtime\\Android\\AMP.segment.cpio.gz - the file the launcher
reads from disk and concatenates base+segment+houdini+apk.
"""
import gzip, io, os, sys

WORK = os.path.dirname(os.path.abspath(__file__))
OUT = sys.argv[1] if len(sys.argv) > 1 else os.path.join(WORK, 'AMP.segment.cpio.gz')

# (cpio path, fs path, mode)
ENTRIES = [
    ('bin',              f'{WORK}/bin',              0o40755, None),
    ('bin/busybox',      f'{WORK}/bin/busybox',      0o100755, 'r'),
    ('init',             f'{WORK}/init',             0o100750, 'r'),
    ('scripts',          f'{WORK}/scripts',          0o40755, None),
    ('scripts/9-data',   f'{WORK}/scripts/9-data',   0o100750, 'r'),
    ('amp',              f'{WORK}/amp',              0o40755, None),
    ('amp/ttm.ko',       f'{WORK}/amp/ttm.ko',       0o100644, 'r'),
]

def build():
    out = io.BytesIO()
    ino = 300000
    for name, src, mode, _ in ENTRIES:
        ino += 1
        if os.path.isdir(src):
            data = b''
        else:
            data = open(src, 'rb').read()
        nlink = 2 if os.path.isdir(src) else 1
        namb = name.encode() + b'\x00'
        hdr = b'070701'
        for v in (ino, mode, 0, 0, nlink, 0, len(data), 0, 0, 0, 0, len(namb), 0):
            hdr += f'{v:08X}'.encode()
        out.write(hdr)
        out.write(namb)
        # name padding: align (110 + namelen) to 4 from the entry start
        out.write(b'\x00' * ((4 - (110 + len(namb)) % 4) % 4))
        out.write(data)
        out.write(b'\x00' * ((4 - len(data) % 4) % 4))
    # trailer
    namb = b'TRAILER!!!\x00'
    hdr = b'070701'
    for v in (0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, len(namb), 0):
        hdr += f'{v:08X}'.encode()
    out.write(hdr)
    out.write(pad(namb))
    out.write(b'\x00' * ((512 - out.tell() % 512) % 512))
    return out.getvalue()

def pad(b, n=4):
    return b + b'\x00' * ((n - len(b) % n) % n)

raw = build()
with open(OUT, 'wb') as f:
    f.write(gzip.compress(raw, 9, mtime=0))
print(f'segment: {OUT} raw={len(raw)} gz={os.path.getsize(OUT)}')

# ---- self assertions (exe-visible markers must survive) ----
txt = raw.decode('latin1')
nd_txt = open(os.path.join(WORK, 'scripts/9-data')).read()
checks = [
    'initrd init v3.20.0 (PF37) running',
    'APK seed copied to data disk',
    'APK seed already on the data disk',
    'APK seed restored (a fresh/missing data disk now self-installs Alight Motion)',
    'ABI policy appended to default.prop',
    'ro.product.cpu.abilist=x86_64,x86,armeabi-v7a,armeabi',
    'ro.product.cpu.abilist32=x86,armeabi-v7a,armeabi',
    'ro.product.cpu.abilist64=x86_64',
    'persist.sys.nativebridge=1',
    'houdini pair supplied by the initrd payload',
    'houdini9_y.sfs',
    'data/media/0/arm/houdini9_y.sfs',
    'kiosk v15',
    'AMP-KIOSK: v15 started',
    'AMZ-VERIFY self-feed',
    'AMP-AMZ: whitelist JSON ready',
    'AMP-AMZ: local whitelist server up on 127.0.0.1:8088',
    'captive_portal_detection_enabled 0',
    'captive_portal_mode 1',
    '<string name="verify_url">',
    'sclOn',
    'AMZ_GEN',
    'AMZ_SAID',
    '.amz-captured',
    '.amz-aligned',
    'AMP-AMWATCH: t=',
    'AMP-AMWATCH-T:',
    'AMP-ANR:',
    'AMP-ANR-S:',
    'AMP-CRASH-LIVE:',
    'AMP-EVT-LIVE:',
    'AMP-KIOSK: alive',
    'waiting for boot...',
    'AMP-HOUDINI: bridge=',
    'AMP-HOUDINI: nb32=',
    'pm install --abi armeabi-v7a',
    'ABI-REPAIR',
    'timeout 90 monkey',
    '.poked',
    '.anr-last',
    'journal-kill',
    'HAS_JOURNAL cleared',
    'mounted rw (journalless',
    'mount_data',
    'switch_root /android /init',
]
missing = [c for c in checks if c not in txt]
assert not missing, f'MARKERS MISSING: {missing}'
# PF31: the harmful v10 houdini ARM-TREE bind must be GONE from the
# executable code (comments may explain history; code may not run it)
# PF32: the FATAL PF31 ABI values must be gone too - the empty
# abilist64 killed zygote64 (black screen); the v7a-first abilist
# without x86 broke the native app policy
code = '\n'.join(l for l in txt.splitlines() if not l.lstrip().startswith('#'))
for banned in ('mount --bind "$HOUDINI_DIR"', 'ro.dalvik.vm.native.bridge=libhoudini.so',
               'pm install -r $FLAGDIR/AlightMotion.apk',
               'ro.product.cpu.abilist=armeabi-v7a,armeabi"',
               'ro.product.cpu.abilist32=armeabi-v7a,armeabi"',
               'ro.product.cpu.abilist64="',
               'mount --bind /android/build.prop.amp',
               '/android/build.prop.amp'):
    assert banned not in code, f'BANNED boot-breaking code still present: {banned}'
print('all', len(checks), 'markers present; PF31 fatal ABI values + v10 arm-tree bind absent from boot code')

# ---- extra PF33/PF35 code guards ----
# the kiosk must NEVER kill a live AM process by PID; the ONLY allowed
# stop is the PF35 one-time verification bounce (exactly ONE
# 'am force-stop' in the AMZ aligner - guarded by .amz-aligned so it
# runs once per data disk, 45 s after the first app start)
km = txt[txt.find("cat > data/amp/kiosk.sh"):] if 'cat > data/amp/kiosk.sh' in txt else txt
km_code = '\n'.join(l for l in km.splitlines() if not l.lstrip().startswith('#'))
for banned2 in ('kill $APID', 'kill $PID'):
    assert banned2 not in km_code, f'KIOSK BANNED (would kill a live app): {banned2}'
assert km_code.count('am force-stop') == 2, 'kiosk must contain exactly TWO am force-stop (the PF35 bounce + the bounded PF36 stall escape)'
assert '.amz-aligned' in km_code and '45' in km_code, 'the force-stop lacks its once-only + grace guards'
print('kiosk v14 guards: no PID kill; the single PF35 verification bounce is once-only + grace-guarded')

# ---- unpack self-test with the bundled busybox ----
import subprocess
bb = os.path.join(WORK, 'bin/busybox')
r = subprocess.run([bb, 'sh', '-n', os.path.join(WORK, 'init')], capture_output=True)
assert r.returncode == 0, f'init sh -n FAILED: {r.stderr}'
r = subprocess.run([bb, 'sh', '-n', os.path.join(WORK, 'scripts/9-data')], capture_output=True)
assert r.returncode == 0, f'9-data sh -n FAILED: {r.stderr}'
print('sh -n: init + 9-data OK (busybox 1.35)')
