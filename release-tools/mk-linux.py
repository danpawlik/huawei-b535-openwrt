#!/usr/bin/env python3
"""r4 Linux kit: final r4 engine + r4 firmware + Linux terminal installer.

Expects the prepared build workspace: engine/ (final r4 engine with approvals absent)
and release/ (manifest.json + payload.tar.gz). Falls back to ../windows/engine when
run from this repository and engine/ is absent.
"""
import hashlib
import importlib.util
import json
import os
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

sys.dont_write_bytecode = True
W = Path(__file__).resolve().parent
NAME = 'Huawei-B535-232a-OpenWrt-4.14-r4'
OUT = W / 'dist' / NAME
H = lambda b: hashlib.sha256(b).hexdigest()

ENGINE = W / 'engine'
if not (ENGINE / 'core').is_dir():
    ENGINE = W.parent / 'windows' / 'engine'
RELEASE = W / 'release'
if not (RELEASE / 'manifest.json').is_file() or not (RELEASE / 'payload.tar.gz').is_file():
    raise SystemExit('Prepared release/ (manifest.json + payload.tar.gz) is required')
if not (ENGINE / 'core').is_dir() or not (W / 'linux' / 'b535_installer.py').is_file():
    raise SystemExit('Final engine/ and linux/ sources are required')

shutil.rmtree(OUT, ignore_errors=True)
OUT.mkdir(parents=True)
shutil.copytree(ENGINE, OUT / 'engine', ignore=shutil.ignore_patterns('__pycache__', '*.pyc', 'approvals.json'))
bridge = (OUT / 'engine' / 'backend_bridge.py').read_text()
worker = (OUT / 'engine' / 'usb_worker.py').read_text()
if 'minimal_backup' not in bridge or "'stage'" not in worker:
    raise SystemExit('engine/ is not the final r4 engine (missing minimal backup or stage support)')
shutil.copytree(RELEASE, OUT / 'firmware')
shutil.copy2(W / 'linux' / 'b535_installer.py', OUT / 'b535-installer.py')
(OUT / 'b535-installer.py').chmod(0o755)
shutil.copy2(W / 'linux' / 'README-EN.txt', OUT / 'README-EN.txt')
shutil.copy2(W / 'linux' / '99-b535.rules', OUT / '99-b535.rules')

# Reviewed list of core files, then code-owned approvals (core digest + exact release pair).
core = OUT / 'engine' / 'core'
lines = []
for p in sorted(core.rglob('*')):
    if p.is_file() and p.name != 'SHA256SUMS.reviewed' and 'usb-assets' not in p.parts:
        lines.append('%s  %s' % (H(p.read_bytes()), p.relative_to(core).as_posix()))
(core / 'SHA256SUMS.reviewed').write_text('\n'.join(lines) + '\n')
spec = importlib.util.spec_from_file_location('safety_state_r4', OUT / 'engine' / 'safety_state.py')
ss = importlib.util.module_from_spec(spec)
spec.loader.exec_module(ss)
digest = ss.tree_digest(core)
man = (OUT / 'firmware' / 'manifest.json').read_bytes()
m = json.loads(man)
approvals = {
    'schema': 1, 'reviewed_core_sha256': digest, 'allow_readonly': True,
    'write_boundary_core_sha256': digest,
    'release_pairs': [[H(man), m['payload_sha256']]],
    'scope': 'Huawei B535-232a SP12 original29; zero bad WEBUI blocks; r4 single-image launch chain',
    'authorization': 'r4 09.12.2026: engine adapted by mk-engine.py; Linux terminal installer '
                     'uses the same reviewed engine and native_usb Linux libusb path. Not yet '
                     'tested on hardware.',
}
(OUT / 'engine' / 'approvals.json').write_text(json.dumps(approvals, indent=2) + '\n')
(OUT / 'release-status.json').write_text(json.dumps({
    'finalized': True, 'release_id': m.get('release_id'), 'release_pair': approvals['release_pairs'][0],
    'core_sha256': digest, 'root_squashfs_sha256': m.get('root_squashfs_sha256'),
    'launch_sha256': m.get('launch_sha256'), 'linux_installer_physically_tested': False,
    'hardware_installed': False, 'scope': approvals['scope']}, indent=2) + '\n')
env = dict(os.environ, PYTHONDONTWRITEBYTECODE='1')
subprocess.run([sys.executable, str(OUT / 'b535-installer.py'), '--check'], env=env, check=True)
files = {p.relative_to(OUT).as_posix(): H(p.read_bytes()) for p in sorted(OUT.rglob('*'))
         if p.is_file() and not p.relative_to(OUT).as_posix().startswith('runtime/')}
(OUT / 'files-sha256.json').write_text(json.dumps(files, indent=1) + '\n')

z = W / 'dist' / (NAME.removesuffix('-r4') + '-Linux-20261209-r4.zip')
z.unlink(missing_ok=True)
with zipfile.ZipFile(z, 'w', zipfile.ZIP_DEFLATED, compresslevel=6) as zf:
    for p in sorted(OUT.rglob('*')):
        if p.is_file():
            zf.write(p, NAME + '/' + p.relative_to(OUT).as_posix())
print('kit', OUT, '\nzip', z, z.stat().st_size, H(z.read_bytes()))
print('core', digest, 'manifest', H(man), 'payload', m['payload_sha256'])
