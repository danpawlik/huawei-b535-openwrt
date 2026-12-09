#!/usr/bin/env python3
"""r3 release dir: manifest.json + payload.tar.gz for the native file-release engine (r3 profile)."""
import tarfile, io, json, hashlib, gzip, sys
from pathlib import Path
W = Path('/home/boomx/b535-lte-parser/release-r4-20261209')
OUT = W / 'release'
sys.path.insert(0, str(W / 'engine/core'))
import native_file_release as eng
H = lambda b: hashlib.sha256(b).hexdigest()
files = [  # archive path, source, mode
    ('system/custom/bootstrap.sh', W / 'src/system/custom/bootstrap.sh', 0o755),
    ('system/custom/dropbear', W / 'src/system/custom/dropbear', 0o750),
    ('system/custom/dropbearkey', W / 'src/system/custom/dropbearkey', 0o750),
    ('system/etc/autorun.sh', W / 'src/system/etc/autorun.sh', 0o755),
    ('online/hash-files-arm', W / 'launch/cur-hash-files-arm', 0o755),
    ('online/b535-launch.tar.gz', W / 'launch/b535-launch.tar.gz', 0o644),
    ('online/b535-launch.sha', W / 'launch/b535-launch.sha', 0o644),
    ('webui/openwrt-root.squashfs', W / 'openwrt-root.squashfs', 0o644),
]
dirs = [('system', 0o755), ('system/custom', 0o755), ('system/etc', 0o755), ('online', 0o775),
        ('online/b535-own414-autostart', 0o755), ('webui', 0o755)]
buf = io.BytesIO(); manifest_files = {}
with tarfile.open(fileobj=buf, mode='w', format=tarfile.USTAR_FORMAT) as t:
    def add(name, data, mode, isdir=False):
        ti = tarfile.TarInfo(name); ti.mode = mode; ti.uid = ti.gid = 0; ti.uname = ti.gname = 'root'; ti.mtime = 0
        if isdir: ti.type = tarfile.DIRTYPE; t.addfile(ti)
        else: ti.size = len(data); t.addfile(ti, io.BytesIO(data))
    order = sorted(dirs + [(f[0], None) for f in files], key=lambda x: x[0])
    src = {f[0]: f for f in files}
    for name, dmode in order:
        if name in src:
            _, path, mode = src[name]; data = path.read_bytes() if path else b''
            add(name, data, mode); manifest_files[name] = {'type': 'file', 'mode': mode, 'size': len(data), 'sha256': H(data)}
        else:
            add(name, None, dmode, True)
raw = gzip.compress(buf.getvalue(), 9, mtime=0)
OUT.mkdir(exist_ok=True)
(OUT / 'payload.tar.gz').write_bytes(raw)
m = {'format': eng.FORMAT, 'model': eng.MODEL, 'release_id': eng.RELEASE_ID, 'kernel_release': eng.KERNEL_RELEASE,
     'native_profile': eng.NATIVE_PROFILE, 'managed_roots': list(eng.MANAGED_ROOTS), 'retired_roots': list(eng.RETIRED_ROOTS),
     'provision_root_password_empty': False, 'payload_sha256': H(raw), 'files': manifest_files, 'finalized': True,
     'status': 'r4-built-20261209-not-hardware-tested',
     'root_squashfs_sha256': H((W / 'openwrt-root.squashfs').read_bytes()),
     'launch_sha256': H((W / 'launch/b535-launch.tar.gz').read_bytes())}
(OUT / 'manifest.json').write_text(json.dumps(m, indent=1, sort_keys=True) + '\n')
print('payload', H(raw), len(raw), 'manifest', H((OUT / 'manifest.json').read_bytes()))
