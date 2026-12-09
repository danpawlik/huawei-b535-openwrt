#!/usr/bin/env python3
"""r3 launch image = current image with ./kernel/zImage (r3 kernel) and ./start-clean.sh (owner guard) replaced."""
import tarfile, io, hashlib, gzip, time
W = '/home/boomx/b535-lte-parser/release-r4-20261209/'
repl = {'./kernel/zImage': W + 'zImage-r3', './start-clean.sh': W + 'src/launch/start-clean.sh'}
src = tarfile.open(W + 'launch/cur-b535-launch.tar.gz')
buf = io.BytesIO(); done = set()
with tarfile.open(fileobj=buf, mode='w', format=tarfile.USTAR_FORMAT) as out:
    for m in src.getmembers():
        data = src.extractfile(m).read() if m.isfile() else None
        if m.name in repl:
            data = open(repl[m.name], 'rb').read(); m.size = len(data); m.mtime = int(time.time()); done.add(m.name)
        out.addfile(m, io.BytesIO(data) if data is not None else None)
assert done == set(repl)
raw = gzip.compress(buf.getvalue(), 9, mtime=0)
open(W + 'launch/b535-launch.tar.gz', 'wb').write(raw)
h = hashlib.sha256(raw).hexdigest()
open(W + 'launch/b535-launch.sha', 'w').write(h + '  b535-launch.tar.gz\n')
print('launch', h, len(raw))
