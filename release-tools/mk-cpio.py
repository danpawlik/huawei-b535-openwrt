#!/usr/bin/env python3
"""r3 initramfs = #46 combined.cpio with: new root pin, seed without network/system overrides,
seed writes the running kernel's notes into /etc/b535-kernel-notes.allow."""
import hashlib, sys
from pathlib import Path
SRC = Path('/home/boomx/b535-lte-parser/driver-review-20261201/build23-local/inputs/combined.cpio')
SRC_SHA = None  # recorded below after first run

def records(raw):
    off = 0
    while True:
        h = raw[off:off+110]
        assert h[:6] == b'070701', 'bad newc'
        v = [int(h[i:i+8], 16) for i in range(6, 110, 8)]
        end = off + 110 + v[11]
        name = raw[off+110:end-1].decode()
        start = (end + 3) & ~3
        off = (start + v[6] + 3) & ~3
        yield name, v, raw[start:start+v[6]]
        if name == 'TRAILER!!!':
            break

def write(path, entries):
    out = bytearray()
    for name, (v, data) in entries.items():
        v[6] = len(data)
        out += b'070701' + b''.join(f'{n:08X}'.encode() for n in v)
        out += name.encode() + b'\0'
        out += b'\0' * (-len(out) % 4)
        out += data
        out += b'\0' * (-len(out) % 4)
    out += b'\0' * (-len(out) % 512)
    Path(path).write_bytes(out)

root_sha, out = sys.argv[1], sys.argv[2]
assert len(root_sha) == 64
raw = SRC.read_bytes()
print('source', hashlib.sha256(raw).hexdigest())
entries = {n: [v, d] for n, v, d in records(raw)}
entries['root-image.sha256'][1] = (root_sha + '\n').encode()
init = entries['init'][1].decode()
a = init.index(" # Single MAC LAN until the switch DSA driver is ported.")
b = init.index("SYSTEM\n", init.index("<<'SYSTEM'")) + len("SYSTEM\n")
seed = (" # r3: network/system defaults come from the root image (/lower/etc).\n"
        " # Only the kernel running now is allowed for Wi-Fi/LTE (kpack installs add theirs).\n"
        " $bb sha256sum /sys/kernel/notes | $bb awk '{print $1}' > \"$stage/upper/etc/b535-kernel-notes.allow\" || fail 'kernel allow list'\n")
init = init[:a] + seed + init[b:]
assert init.count('b535-kernel-notes.allow') == 1 and "<<'NETWORK'" not in init
entries['init'][1] = init.encode()
write(out, entries)
print('written', out, hashlib.sha256(Path(out).read_bytes()).hexdigest())
