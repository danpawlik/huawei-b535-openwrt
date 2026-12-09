"""Offline native file installer/restore for the Huawei B535-232a SP12 view.

This module never opens a socket by itself. SSHBackend builds a pinned ssh
argument vector and runs it through the caller-supplied runner (on Windows the
existing native_runtime monkeypatch). Host tests use their own backend and
must not import native_runtime.
"""
from __future__ import annotations

import hashlib
from contextlib import redirect_stdout
import json
import os
import re
import shlex
import stat
import sys
import tarfile
import io
import gzip
import posixpath
from pathlib import Path

FORMAT = 'b535-native-file-release-v1'
MODEL = 'Huawei B535-232a'
RELEASE_ID = 'own414-20261209-r4'
KERNEL_RELEASE = '4.14.280+'
NATIVE_PROFILE = 'B535-232a-SP12-4.14.280+'
SAFE_ID = re.compile(r'[A-Za-z0-9._+-]+')
HEX64 = re.compile(r'[0-9a-f]{64}')
MAC_RE = re.compile(r'(?:[0-9a-f]{2}:){5}[0-9a-f]{2}')

MANAGED_ROOTS = (
    '/system/custom',
    '/system/etc/autorun.sh',
    '/system/etc/passwd',
    '/online/hash-files-arm',
    '/online/b535-launch.tar.gz',
    '/online/b535-launch.sha',
    '/online/forkop-state',
    '/online/b535-chainload-20261029',
    '/online/b535-own414-autostart',
    '/online/b535-autonomous-lte-lab',
    '/online/b535-clean-70564460',
    '/online/b535-lte-nat-0711',
    '/online/openwrt-standalone-4.14-v1',
    '/app/webroot/openwrt-root.squashfs',
)
FILE_ROOTS = frozenset({
    '/system/etc/autorun.sh',
    '/system/etc/passwd',
    '/online/hash-files-arm',
    '/online/b535-launch.tar.gz',
    '/online/b535-launch.sha',
    '/app/webroot/openwrt-root.squashfs',
})
# r3: roots that must NOT exist after install. The overlay state is retired so the
# new kernel's initramfs seeds it from the new root (its FORMAT pins the root sha).
RETIRED_ROOTS = (
    '/online/forkop-state',
    '/online/b535-chainload-20261029',
    '/online/b535-autonomous-lte-lab',
    '/online/b535-clean-70564460',
    '/online/b535-lte-nat-0711',
    '/online/openwrt-standalone-4.14-v1',
)
AUTOSTART = '/online/b535-own414-autostart'
ACTIVATION = '/system/etc/autorun.sh'
PASSWD = '/system/etc/passwd'
GUARD_NAME = 'disabled'
MAX_MEMBERS = 4000
MAX_BYTES = 96 * 1024 * 1024
FREE_MARGIN = 1024 * 1024

BUNDLE_ENGINE = Path(__file__).resolve().parent

CONCAT_MOUNT = '/run/b535-webui-concat'
CONCAT_NODE = '/dev/block/b535-root-concat'
CONCAT_NAME = 'b535-root-update-concat'
CONCAT_SEGMENTS = ((0x160000, 0x8a0000), (0xae0000, 0x420000), (0x1000000, 0x20000), (0x1060000, 0x20000), (0x10c0000, 0x20000))
CONCAT_MODULE_SHA = '4dc49fc38c2fe34ee33da371669d2aae75df4eeb58306529cc962c9afec838f7'
PREPARED_ROOT_HASHES = {'bf1d0d5be2642397f27178d7c18c99352904e2a16fdc26195c4f42ab522d6de6', '5e8fe7c13b708bd37187a965012e6e742f553fad6ff56f7d95463e5ca03a334d', '3d458625e608ac4c2e8012f07f9f3ee2bf02e8f87c90f5b1780eb4ab62f0775f', '6b6aa39712b9c0922510df3df67c41f737fe51687c367b92a547389d179f67b1', '78ac134f9888ea61ec290f03bd62580479d8555bed2e28cb6f908fca185845c2'}

MOUNT_NEED = (
    ('/online', 'online', ('yaffs', 'yaffs2')),
    (CONCAT_MOUNT, CONCAT_NAME, ('jffs2',)),
    ('/run/b535-usb-system', 'system', ('jffs2',)),
)

_LAYOUT = None


class ReleaseError(RuntimeError):
    pass


class AckLost(ReleaseError):
    """Remote command was sent and the exit status was not observed."""


class HostTestProof:
    """Equivalent raw-backup proof for host tests. A JSON boolean is not this."""

    def __init__(self, mac_sha256, oeminfo_sha256, verified_by_manifest=False, checks=()):
        self.mac_sha256 = mac_sha256
        self.oeminfo_sha256 = oeminfo_sha256
        self.verified_by_manifest = bool(verified_by_manifest)
        self.checks = tuple(checks)
        self.token = 'host-test-only'

    def accept(self):
        needed = {'verify_manifest_files', 'device_binding'}
        if not self.verified_by_manifest or not needed.issubset(self.checks):
            raise ReleaseError('Raw backup proof is not a completed verify_manifest_files result')
        if not HEX64.fullmatch(self.mac_sha256 or '') or not HEX64.fullmatch(self.oeminfo_sha256 or ''):
            raise ReleaseError('Raw backup proof identity is incomplete')


def bundled_layout():
    global _LAYOUT
    if _LAYOUT is None:
        sys.path.insert(0, str(BUNDLE_ENGINE))
        import backup_validation
        _LAYOUT = backup_validation.validate_layout(
            json.loads((BUNDLE_ENGINE / 'nand-layout.json').read_text()))
    return _LAYOUT


def backup_validation():
    bundled_layout()
    import backup_validation as module
    return module


def _sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def _private(path: Path, directory=False):
    if os.name == 'nt':
        return
    path.chmod(0o700 if directory else 0o600)


def _plain_pc(path: Path, directory=False) -> Path:
    path = Path(path).absolute()
    for component in [*reversed(path.parents), path]:
        if not component.exists() and component == path:
            break
        info = component.lstat()
        if stat.S_ISLNK(info.st_mode) or getattr(info, 'st_file_attributes', 0) & 0x400:
            raise ReleaseError('PC path contains a symlink or reparse point: ' + str(component))
    if path.exists():
        info = path.lstat()
        ok = stat.S_ISDIR(info.st_mode) if directory else stat.S_ISREG(info.st_mode)
        if not ok:
            raise ReleaseError('PC path is not a regular file or directory: ' + str(path))
    return path


def kernel_accepted(release: str) -> bool:
    return release == KERNEL_RELEASE


def logical_root(path: str):
    for root in MANAGED_ROOTS:
        if path == root or (root not in FILE_ROOTS and path.startswith(root + '/')):
            return root
    return None


def device_path(logical: str) -> str:
    if logical == '/app/webroot/openwrt-root.squashfs':
        return CONCAT_MOUNT + '/openwrt-root.squashfs'
    if logical == '/system' or logical.startswith('/system/'):
        return '/run/b535-usb-system' + logical[len('/system'):]
    return logical


def _mount_for(logical: str) -> str:
    device = device_path(logical)
    for mount, _name, _types in MOUNT_NEED:
        if device == mount or device.startswith(mount + '/'):
            return mount
    raise ReleaseError('Path is not on a proven maintenance mount: ' + logical)


def _safe_rel(name: str) -> str:
    if not isinstance(name, str) or not name or name.startswith('/') or '\\' in name:
        raise ReleaseError('Archive path is absolute or empty')
    parts = name.split('/')
    if any(part in ('', '.', '..') for part in parts):
        raise ReleaseError('Archive path traversal rejected: ' + name)
    return name


def archive_to_logical(rel: str) -> str:
    rel = _safe_rel(rel)
    if rel == 'system/etc/passwd' or rel.startswith('system/etc/passwd/'):
        raise ReleaseError('passwd must not be in the payload')
    mapping = (
        ('system/custom', '/system/custom'),
        ('system/etc/autorun.sh', '/system/etc/autorun.sh'),
        ('webui/openwrt-root.squashfs', '/app/webroot/openwrt-root.squashfs'),
    )
    for prefix, logical in mapping:
        if rel == prefix:
            return logical
        if rel.startswith(prefix + '/'):
            if logical in FILE_ROOTS:
                raise ReleaseError('Archive member is below a file-only root')
            return logical + rel[len(prefix):]
    if rel == 'online' or rel.startswith('online/'):
        logical = '/' + rel
        if logical_root(logical):
            return logical
    raise ReleaseError('Archive path is outside the allowlisted managed roots: ' + rel)


def _symlink_escapes(root: str, link_rel: str, target: str) -> bool:
    if not isinstance(target, str) or not target or any(c in target for c in ('\n', '\r', '\x00', '\\')):
        return True
    upper = '/online/openwrt-standalone-4.14-v1/upper'
    # These are filesystem links stored in the future OpenWrt root. They are
    # never traversed by the installer on the native filesystem or on Windows.
    if target.startswith('/'):
        return not (root == '/online/openwrt-standalone-4.14-v1' and
                    (root + '/' + link_rel).startswith(upper + '/') and
                    posixpath.normpath(target) == target)
    resolved = posixpath.normpath(posixpath.dirname(root + '/' + link_rel) + '/' + target)
    return resolved != root and not resolved.startswith(root + '/')


def validate_release(release_dir) -> dict:
    release_dir = _plain_pc(Path(release_dir), directory=True)
    manifest_path = _plain_pc(release_dir / 'manifest.json')
    payload_path = _plain_pc(release_dir / 'payload.tar.gz')
    try:
        manifest = json.loads(manifest_path.read_text())
    except (OSError, json.JSONDecodeError) as exc:
        raise ReleaseError('manifest.json is unreadable') from exc
    if not isinstance(manifest, dict):
        raise ReleaseError('manifest.json must be an object')
    expect = {
        'format': FORMAT,
        'model': MODEL,
        'release_id': RELEASE_ID,
        'kernel_release': KERNEL_RELEASE,
        'native_profile': NATIVE_PROFILE,
    }
    for key, value in expect.items():
        if manifest.get(key) != value:
            raise ReleaseError('Release field rejected: ' + key)
    if not SAFE_ID.fullmatch(manifest['release_id']):
        raise ReleaseError('release_id is not a safe id')
    digest = manifest.get('payload_sha256')
    if not isinstance(digest, str) or not HEX64.fullmatch(digest):
        raise ReleaseError('payload_sha256 must be lowercase hex')
    file_hash = hashlib.sha256()
    with payload_path.open('rb') as handle:
        for block in iter(lambda: handle.read(1024 * 1024), b''):
            file_hash.update(block)
    if file_hash.hexdigest() != digest:
        raise ReleaseError('payload.tar.gz sha256 does not match the manifest')
    if sorted(manifest.get('managed_roots', [])) != sorted(MANAGED_ROOTS):
        raise ReleaseError('managed_roots does not match this native release profile')
    files = manifest.get('files')
    if not isinstance(files, dict) or not files:
        raise ReleaseError('manifest files must be a non-empty object')
    listed = {}
    for rel, meta in files.items():
        logical = archive_to_logical(rel)
        if not isinstance(meta, dict) or meta.get('type') not in ('file', 'symlink'):
            raise ReleaseError('Bad manifest node: ' + str(rel))
        mode = meta.get('mode')
        if type(mode) is not int or mode < 0 or mode > 0o777:
            raise ReleaseError('Bad mode for ' + rel)
        if meta['type'] == 'file':
            if type(meta.get('size')) is not int or meta['size'] < 0 or meta['size'] > MAX_BYTES:
                raise ReleaseError('Bad size for ' + rel)
            if not isinstance(meta.get('sha256'), str) or not HEX64.fullmatch(meta['sha256']):
                raise ReleaseError('Bad sha256 for ' + rel)
        else:
            if not isinstance(meta.get('target'), str):
                raise ReleaseError('Symlink target missing for ' + rel)
            root = logical_root(logical)
            link_rel = logical[len(root) + 1:] if logical != root else ''
            if _symlink_escapes(root, link_rel, meta['target']):
                raise ReleaseError('Symlink escapes its managed root: ' + rel)
        if logical in listed:
            raise ReleaseError('Duplicate logical path: ' + logical)
        listed[logical] = (rel, meta)
    _read_payload(payload_path, listed)
    manifest = dict(manifest)
    manifest['_listed'] = {logical: meta for logical, (_rel, meta) in listed.items()}
    manifest['_release_dir'] = str(release_dir)
    return manifest


def _dir_allowed(rel: str) -> bool:
    if rel in ('system', 'online', 'webui', 'system/etc'):
        return True
    try:
        archive_to_logical(rel + '/.dircheck')
    except ReleaseError:
        return False
    return True


def _read_payload(payload_path: Path, listed: dict) -> dict:
    try:
        with gzip.open(payload_path, 'rb') as compressed:
            raw = compressed.read(MAX_BYTES + MAX_MEMBERS * 1024 + 10241)
        if len(raw) > MAX_BYTES + MAX_MEMBERS * 1024 + 10240:
            raise ReleaseError('payload uncompressed stream exceeds the bomb limit')
        tar = tarfile.open(fileobj=io.BytesIO(raw), mode='r:')
    except (tarfile.TarError, OSError, EOFError) as exc:
        raise ReleaseError('payload.tar.gz is not a readable tar.gz') from exc
    with tar:
        members = tar.getmembers()
        if len(members) > MAX_MEMBERS:
            raise ReleaseError('payload member count exceeds the bomb limit')
        prepared = []
        seen = set()
        symlink_logicals = []
        for member in members:
            rel = _safe_rel(member.name)
            if rel in seen:
                raise ReleaseError('Duplicate tar member: ' + rel)
            seen.add(rel)
            if member.islnk() or member.isdev() or member.isfifo() or member.ischr() or member.isblk():
                raise ReleaseError('Tar member type rejected: ' + rel)
            if member.isdir():
                if not _dir_allowed(rel):
                    raise ReleaseError('Directory outside allowlisted roots: ' + rel)
                logical = None if rel in ('system', 'online', 'webui', 'system/etc') else archive_to_logical(rel)
                if member.mode & ~0o777:
                    raise ReleaseError('Special directory mode rejected')
                prepared.append((rel, member, logical))
                continue
            if not (member.isfile() or member.issym()):
                raise ReleaseError('Tar member type rejected: ' + rel)
            logical = archive_to_logical(rel)
            if member.issym():
                symlink_logicals.append(logical)
            prepared.append((rel, member, logical))
        for rel, _member, logical in prepared:
            if logical is None:
                continue
            for link in symlink_logicals:
                if logical.startswith(link + '/'):
                    raise ReleaseError('Member nested under a symlink: ' + rel)
        nodes = {}
        total = 0
        for rel, member, logical in prepared:
            if logical is None:
                continue
            if member.isdir():
                nodes[logical] = {'type': 'dir', 'mode': member.mode & 0o777}
                continue
            if logical not in listed:
                raise ReleaseError('Tar member is not listed in the manifest: ' + rel)
            _rel, meta = listed[logical]
            mode = member.mode & 0o7777
            if mode != meta['mode'] or (member.issym() and meta['type'] != 'symlink') or (member.isfile() and meta['type'] != 'file'):
                raise ReleaseError('Tar type/mode does not match the manifest: ' + rel)
            if member.issym():
                if member.linkname != meta['target']:
                    raise ReleaseError('Tar symlink target does not match the manifest: ' + rel)
                nodes[logical] = {'type': 'symlink', 'mode': mode, 'target': member.linkname}
                continue
            if member.size != meta['size']:
                raise ReleaseError('Tar size does not match the manifest: ' + rel)
            total += member.size
            if total > MAX_BYTES:
                raise ReleaseError('payload uncompressed size exceeds the bomb limit')
            extracted = tar.extractfile(member)
            if extracted is None:
                raise ReleaseError('Tar member has no body: ' + rel)
            data = extracted.read(meta['size'] + 1)
            if len(data) != meta['size'] or _sha256(data) != meta['sha256']:
                raise ReleaseError('Tar bytes do not match the manifest: ' + rel)
            nodes[logical] = {'type': 'file', 'mode': mode, 'data': data, 'sha256': meta['sha256']}
        if any(raw[tar.offset:]):
            raise ReleaseError('Non-padding data follows the payload tar')
        missing = [logical for logical in listed if logical not in nodes]
        if missing:
            raise ReleaseError('Manifest lists files missing from the tar: ' + ','.join(missing))
    return nodes


def load_payload_nodes(manifest: dict) -> dict:
    release_dir = Path(manifest['_release_dir'])
    listed = {}
    for logical, meta in manifest['_listed'].items():
        rel = _logical_to_archive(logical)
        listed[logical] = (rel, meta)
    return _read_payload(release_dir / 'payload.tar.gz', listed)


def _logical_to_archive(logical: str) -> str:
    if logical.startswith('/system/'):
        return 'system/' + logical[len('/system/'):]
    if logical.startswith('/online/'):
        return 'online/' + logical[len('/online/'):]
    if logical.startswith('/app/webroot/'):
        return 'webui/' + logical[len('/app/webroot/'):]
    raise ReleaseError('No archive mapping for ' + logical)


def verify_caller_raw_backup(raw_backup_dir, backend):
    """Verify the caller raw backup, or accept only a real HostTestProof."""
    proof = getattr(backend, 'host_test_raw_proof', None)
    if proof is not None:
        if isinstance(proof, (bool, dict, str, int)):
            raise ReleaseError('A JSON boolean or unchecked object is not a raw backup verification')
        if not isinstance(proof, HostTestProof):
            raise ReleaseError('Host backup proof type rejected')
        proof.accept()
        identity = backend.identity()
        if identity.get('mac_sha256') != proof.mac_sha256 or identity.get('oeminfo_sha256') != proof.oeminfo_sha256:
            raise ReleaseError('Live device binding does not match the verified raw backup')
        return {'mac_sha256': proof.mac_sha256, 'oeminfo_sha256': proof.oeminfo_sha256, 'source': 'host-test-proof'}
    raw_backup_dir = _plain_pc(Path(raw_backup_dir), directory=True)
    module = backup_validation()
    layout = bundled_layout()
    manifest_path = raw_backup_dir / module.MANIFEST
    report = json.loads(_plain_pc(manifest_path).read_text())
    try:
        module.verify_manifest_files(report, raw_backup_dir, layout)
    except Exception as exc:
        raise ReleaseError('Raw backup failed verify_manifest_files: ' + str(exc)) from exc
    identity = backend.identity()
    recorded = (report.get('device_identity') or {})
    if recorded.get('mac_sha256') != identity.get('mac_sha256') or recorded.get('kind') != 'wlan0-mac-sha256-v1':
        raise ReleaseError('Live MAC binding does not match the raw backup')
    oem = next(row for row in report['partitions'] if row['name'] == 'oeminfo')
    if identity.get('oeminfo_sha256') != oem.get('sha256'):
        raise ReleaseError('Live OEMINFO does not match the raw backup')
    return {'mac_sha256': identity['mac_sha256'], 'oeminfo_sha256': identity['oeminfo_sha256'], 'source': 'verify_manifest_files'}


def parse_preflight(text: str, layout, allow_unmounted_concat=False) -> dict:
    if 'OWNER=yes' not in text:
        raise ReleaseError('RAM maintenance marker /owner is missing')
    uid = _one(text, 'UID=')
    if uid != '0':
        raise ReleaseError('Remote uid is not 0')
    kernel = _one(text, 'KERNEL=')
    if not kernel_accepted(kernel):
        raise ReleaseError('Kernel is not original 4.14.280+ without own aliases: ' + kernel)
    mounts = _section(text, 'MOUNTS')
    mtd_lines = _section(text, 'MTD')
    parts = []
    for line in mtd_lines.splitlines():
        line = line.strip()
        if not line:
            continue
        bits = line.split()
        if len(bits) != 4 or not bits[0].isdigit():
            raise ReleaseError('MTD table line rejected: ' + line)
        index, name, size, offset = int(bits[0]), bits[1], int(bits[2]), int(bits[3])
        parts.append({'index': index, 'name': name, 'size': size, 'offset': offset})
    extras = [p for p in parts if p['index'] >= 29]
    concat_rows = [p for p in extras if p['name'] == CONCAT_NAME]
    segments = [p for p in extras if re.fullmatch(r'b535-root-seg[0-4]', p['name'])]
    allowed = set(id(p) for p in concat_rows + segments)
    for row in extras:
        if id(row) in allowed or (row['name'] == 'nullMTD' and row['size'] == 0 and row['offset'] == 0):
            continue
        # A historical wrong-prefix probe can be present only if it is unused.
        if row['name'] == 'b535-root-update' and row['size'] == 0xd20000 and all(_mtd_index(x.split()[0]) != row['index'] for x in mounts.splitlines() if x.split()):
            continue
        raise ReleaseError('Unexpected non-native MTD alias')
    parts = [p for p in parts if p['index'] < 29]
    if sorted(p['index'] for p in parts) != list(range(29)):
        raise ReleaseError('MTD table is not the original 29-partition map')
    parts.sort(key=lambda row: row['index'])
    for got, want in zip(parts, layout):
        for key in ('index', 'name', 'size', 'offset'):
            if got[key] != want[key]:
                raise ReleaseError('MTD %s does not match bundled SP12 %s' % (got['name'], key))
    by_name = {row['name']: row for row in parts}
    concat_valid = False
    if concat_rows or segments:
        if len(concat_rows) != 1 or len(segments) != 5 or concat_rows[0]['size'] != 0xd20000:
            raise ReleaseError('Incomplete exact five-extent concat mapping')
        for number, (offset, length) in enumerate(CONCAT_SEGMENTS):
            rows = [r for r in segments if r['name'] == 'b535-root-seg' + str(number)]
            if len(rows) != 1 or rows[0]['offset'] != offset or rows[0]['size'] != length:
                raise ReleaseError('Webui concat extent differs from the approved own-kernel DTB')
        by_name[CONCAT_NAME] = concat_rows[0]
        concat_valid = True
    proven = {}
    for mount, partname, fstypes in MOUNT_NEED:
        hit = _mount_row(mounts, mount)
        if hit is None:
            if mount == CONCAT_MOUNT and (not concat_valid or allow_unmounted_concat):
                continue
            raise ReleaseError('Required maintenance mount is absent: ' + mount)
        source, fstype, options = hit
        if fstype not in fstypes:
            raise ReleaseError('Mount %s filesystem is %s' % (mount, fstype))
        index = _mtd_index(source)
        if mount == CONCAT_MOUNT:
            if not concat_valid or source != CONCAT_NODE:
                raise ReleaseError('Webui mount is not the approved concat block node')
            dev = _one(text, 'CONCAT_RDEV=')
            if dev != '31:' + str(concat_rows[0]['index']):
                raise ReleaseError('Concat block node device number differs from the discovered MTD')
            index = concat_rows[0]['index']
        if index is None or index != by_name[partname]['index'] or by_name[partname]['name'] != partname:
            raise ReleaseError('Mount %s source is not original part %s' % (mount, partname))
        proven[mount] = {'index': index, 'name': partname, 'fstype': fstype, 'source': source, 'options': options}
    mac = _one(text, 'MAC=').lower()
    if not MAC_RE.fullmatch(mac) or mac in ('00:00:00:00:00:00', 'ff:ff:ff:ff:ff:ff') or int(mac[:2], 16) & 1:
        raise ReleaseError('WLAN MAC is not a usable hardware identity')
    oem_hash = _one(text, 'OEMINFO_SHA256=')
    if not HEX64.fullmatch(oem_hash):
        raise ReleaseError('OEMINFO hash missing')
    if int(_one(text, 'OEMINFO_INDEX=')) != by_name['oeminfo']['index']:
        raise ReleaseError('OEMINFO hash index does not match the discovered part')
    return {
        'kernel': kernel,
        'mounts': proven,
        'mac': mac,
        'mac_sha256': hashlib.sha256(mac.encode()).hexdigest(),
        'oeminfo_sha256': oem_hash,
        'parts': parts,
        'webui_bounded_verified': concat_valid and CONCAT_MOUNT in proven,
        'concat_geometry_verified': concat_valid,
        'prepared_layout': concat_valid and CONCAT_MOUNT in proven and _one(text, 'CONCAT_ROOT_SHA=') in PREPARED_ROOT_HASHES if concat_valid else False,
        'concat_root_sha256': _one(text, 'CONCAT_ROOT_SHA=') if concat_valid else None,
    }


def _one(text, prefix):
    values = [line[len(prefix):].strip() for line in text.splitlines() if line.startswith(prefix)]
    if len(values) != 1 or not values[0]:
        raise ReleaseError('Preflight field missing: ' + prefix)
    return values[0]


def _section(text, name):
    begin = name + '_BEGIN'
    end = name + '_END'
    if text.count(begin) != 1 or text.count(end) != 1:
        raise ReleaseError('Preflight section missing: ' + name)
    return text.split(begin, 1)[1].split(end, 1)[0].strip('\n')


def _mount_row(mounts_text, mountpoint):
    for line in mounts_text.splitlines():
        parts = line.split()
        if len(parts) >= 4 and parts[1] == mountpoint:
            return parts[0], parts[2], parts[3]
    return None


def _mtd_index(source: str):
    match = re.fullmatch(r'(?:/dev/(?:block/)?)?mtd(?:block)?(\d+)', source)
    if not match:
        return None
    return int(match.group(1))


def preflight_script() -> str:
    # Index and part name come from sysfs. own mtd41/mtd42 are never selected.
    return r"""set -eu
echo UID=$(id -u)
echo KERNEL=$(uname -r)
if [ -d /owner ]; then echo OWNER=yes; else echo OWNER=no; fi
echo MOUNTS_BEGIN
cat /proc/mounts
echo MOUNTS_END
echo MTD_BEGIN
for d in /sys/class/mtd/mtd[0-9]*; do
  [ -d "$d" ] || continue
  n=${d##*/mtd}
  case "$n" in *[!0-9]*|'') continue;; esac
  name=$(cat "$d/name")
  size=$(cat "$d/size")
  if [ "$name" = b535-root-update-concat ] || { [ "$size" = 0 ] && [ "$name" = nullMTD ]; }; then offset=0; else offset=$(cat "$d/offset"); fi
  printf '%s %s %s %s\n' "$n" "$name" "$size" "$offset"
done
echo MTD_END
if [ -b /dev/block/b535-root-concat ]; then
 echo CONCAT_RDEV=$(ls -l /dev/block/b535-root-concat | awk '{gsub(",", "", $5); print $5 ":" $6}')
else echo CONCAT_RDEV=none; fi
if [ -f /run/b535-webui-concat/openwrt-root.squashfs ] && [ ! -L /run/b535-webui-concat/openwrt-root.squashfs ]; then
 echo CONCAT_ROOT_SHA=$(sha256sum /run/b535-webui-concat/openwrt-root.squashfs | awk '{print $1}')
else echo CONCAT_ROOT_SHA=none; fi
echo MAC=$(cat /sys/class/net/wlan0/address)
oem=''
for d in /sys/class/mtd/mtd[0-9]*; do
  [ -d "$d" ] || continue
  case "${d##*/mtd}" in *[!0-9]*) continue;; esac
  name=$(cat "$d/name")
  if [ "$name" = oeminfo ]; then oem=${d##*/mtd}; fi
done
if [ -z "$oem" ]; then echo OEMINFO_MISSING; exit 4; fi
echo OEMINFO_INDEX=$oem
if [ ! -x /run/b535-read-nand ]; then echo READER_MISSING; exit 4; fi
hash=$(/run/b535-read-nand --hash-only "$oem" | sed -n 's/.*"sha256": *"\([0-9a-f][0-9a-f]*\)".*/\1/p')
echo OEMINFO_SHA256=$hash
"""


def guard_prefix(path: str, leaf=True) -> str:
    quoted = shlex.quote(path if leaf else posixpath.dirname(path))
    return (
        'p=%s\n'
        'while [ "$p" != / ] && [ -n "$p" ]; do\n'
        '  if [ -L "$p" ]; then echo SYMLINK_ANCESTOR "$p"; exit 3; fi\n'
        '  p=${p%%/*}\n'
        '  [ -n "$p" ] || p=/\n'
        'done\n' % quoted
    )


def script_write(path: str) -> str:
    return 'set -eu\n' + guard_prefix(path) + 'cat > %s\n' % shlex.quote(path)


def script_rename(src: str, dst: str) -> str:
    return 'set -eu\n' + guard_prefix(src, leaf=False) + guard_prefix(dst, leaf=False) + 'mv -T %s %s\n' % (shlex.quote(src), shlex.quote(dst))


def script_remove(path: str) -> str:
    return 'set -eu\n' + guard_prefix(path, leaf=False) + 'rm -rf -- %s\n' % shlex.quote(path)


class SSHBackend:
    def __init__(self, ssh_argv, env, runner=None, timeout=60):
        if not isinstance(ssh_argv, (list, tuple)) or not ssh_argv:
            raise ReleaseError('ssh_argv must be a list')
        if ssh_argv[0] not in ('ssh', 'sshpass'):
            raise ReleaseError('ssh_argv must start with ssh or sshpass')
        self.ssh_argv = list(ssh_argv)
        self.env = dict(env or {})
        self.runner = runner
        self.timeout = timeout
        self._preflight = None
        self._runtime_command = None
        self._stat_command = None

    def _invoke(self, script, timeout=None, data=None):
        import subprocess
        runner = self.runner or subprocess.run
        try:
            result = runner(
                self.ssh_argv + [script],
                env=self.env,
                input=data,
                capture_output=True,
                timeout=timeout or self.timeout,
            )
        except subprocess.TimeoutExpired as exc:
            raise AckLost('SSH timeout and remote exit was not observed') from exc
        if getattr(result, 'returncode', None) is None:
            raise AckLost('SSH exit status missing')
        return result

    def prepare_runtime_tools(self):
        if self._runtime_command is not None:
            return
        root = '/run/b535-engine-tools-v1'
        pins = {
            'b535-stat': 'e63f0a36c89e0dde93dcf18da8cf981a506f4f215a8c55cc7ab56ea998b30c69',
            'busybox': 'fc5b933871322652507f682dafceb6d49149b3b6dd20b081aa626b049e129b1c',
            'ld-musl-armhf.so.1': '032a1a8a50cbc03afe8b5b72fcf2c5b16ed85a475c4f51dda5003681808539bd',
        }
        data = {}
        for name, digest in pins.items():
            data[name] = _plain_pc(BUNDLE_ENGINE / 'runtime-tools' / name).read_bytes()
            if _sha256(data[name]) != digest:
                raise ReleaseError('Pinned maintenance runtime asset is invalid')
        check = """set -eu
/system/bin/busybox awk '$2 == "/run" && $3 == "tmpfs" && $4 !~ /(^|,)noexec(,|$)/ {ok=1} END {exit !ok}' /proc/mounts
[ ! -L /run ]
[ ! -L /run/b535-engine-tools-v1 ]
/system/bin/busybox mkdir -p /run/b535-engine-tools-v1
/system/bin/busybox chmod 700 /run/b535-engine-tools-v1
"""
        result = self._invoke(check, timeout=30)
        if result.returncode:
            raise ReleaseError('Executable RAM-only /run is required for maintenance tools')
        for name, content in data.items():
            path = root + '/' + name
            # Replacing these two application-owned RAM files cannot touch NAND.
            command = 'set -eu\n[ ! -L %s ]\n[ ! -L %s ]\n/system/bin/busybox cat > %s\n/system/bin/busybox chmod 700 %s\n' % tuple(shlex.quote(x) for x in (path, path + '.new', path + '.new', path + '.new'))
            result = self._invoke(command, timeout=60, data=content)
            if result.returncode:
                raise ReleaseError('RAM maintenance runtime upload failed')
            result = self._invoke('/system/bin/busybox cat ' + shlex.quote(path + '.new'), timeout=30)
            if result.returncode or result.stdout != content:
                raise ReleaseError('RAM maintenance runtime transport readback mismatch')
            result = self._invoke('/system/bin/busybox mv -f %s %s' % (shlex.quote(path + '.new'), shlex.quote(path)), timeout=30)
            if result.returncode:
                raise ReleaseError('Cannot publish checked RAM maintenance tool')
        # libc.so and the musl interpreter are the same pinned ELF image.
        result = self._invoke('set -eu\n[ ! -e %s ] || [ -L %s ]\n/system/bin/busybox rm -f %s\n/system/bin/busybox ln -s ld-musl-armhf.so.1 %s\n' % tuple(shlex.quote(root + '/libc.so') for _ in range(4)), timeout=30)
        if result.returncode:
            raise ReleaseError('Cannot prepare the pinned RAM library')
        command = root + '/ld-musl-armhf.so.1 --library-path ' + root + ' ' + root + '/busybox'
        required = ('uname','sha256sum','tar','mv','mount','umount','mknod','awk','df','cat','chmod','mkdir','ln','readlink','rm','sync','id','sed','ls')
        probe = 'for a in %s; do o=$(%s "$a" --help 2>&1); case "$o" in *"applet not found"*) echo "MISSING $a";; esac; done; echo APPLETS_PROBED' % (' '.join(required), command)
        result = self._invoke(probe, timeout=60)
        out = result.stdout.decode(errors='replace')
        if result.returncode or 'APPLETS_PROBED' not in out or 'MISSING' in out:
            raise ReleaseError('Pinned RAM runtime does not provide required maintenance applets')
        result = self._invoke(command + ' sha256sum ' + root + '/busybox', timeout=30)
        if result.returncode or result.stdout.decode().split()[0] != pins['busybox']:
            raise ReleaseError('Pinned RAM runtime execution self-check failed')
        result = self._invoke(root + '/b535-stat -c %s ' + root + '/busybox', timeout=30)
        if result.returncode or result.stdout.decode().strip() != str(len(data['busybox'])):
            raise ReleaseError('Pinned RAM lstat helper execution check failed')
        result = self._invoke(root + '/b535-stat -c %a ' + root + '/libc.so', timeout=30)
        if result.returncode or result.stdout.decode().strip() != '777':
            raise ReleaseError('Pinned RAM lstat helper followed a symlink')
        self._runtime_command = command
        self._stat_command = root + '/b535-stat'

    def _run(self, script, timeout=None, data=None):
        self.prepare_runtime_tools()
        names = ('id','uname','cat','sed','awk','df','stat','readlink','sha256sum','ls','mkdir','chmod','ln','mv','rm','sync','mount','umount','insmod','mknod')
        functions = '\n'.join('%s() { %s %s "$@"; }' % (name, self._runtime_command, name) for name in names if name not in ('stat', 'insmod'))
        functions += '\nstat() { ' + self._stat_command + ' "$@"; }\ninsmod() { /system/bin/busybox insmod "$@"; }'
        return self._invoke(functions + '\n' + script, timeout=timeout, data=data)

    def preflight(self):
        result = self._run(preflight_script(), timeout=90)
        if result.returncode != 0:
            raise ReleaseError('Native preflight failed: ' + result.stderr.decode(errors='replace')[-400:])
        self._preflight = parse_preflight(result.stdout.decode(errors='replace'), bundled_layout(), allow_unmounted_concat=True)
        if not self._preflight['webui_bounded_verified']:
            self.prepare_concat_view(allow_unformatted=True)
            result = self._run(preflight_script(), timeout=90)
            if result.returncode:
                raise ReleaseError('Prepared concat preflight failed')
            self._preflight = parse_preflight(result.stdout.decode(errors='replace'), bundled_layout(), allow_unmounted_concat=True)
        return self._preflight

    def identity(self):
        info = self._preflight or self.preflight()
        return {'mac_sha256': info['mac_sha256'], 'oeminfo_sha256': info['oeminfo_sha256'], 'mac': info['mac']}

    def free_bytes(self, mount):
        script = 'set -eu\n' + guard_prefix(mount) + 'df -P %s | awk \'NR==2 {print $4}\'\n' % shlex.quote(mount)
        result = self._run(script, timeout=30)
        if result.returncode != 0:
            raise ReleaseError('free space check failed for ' + mount)
        kib = int(result.stdout.decode().strip() or '0')
        return kib * 1024

    def stat(self, path):
        script = (
            'set -eu\n' + guard_prefix(path, leaf=False) +
            'q=%s\n'
            'if [ ! -e "$q" ] && [ ! -L "$q" ]; then echo ABSENT; exit 0; fi\n'
            'if [ -L "$q" ]; then echo SYMLINK "$(stat -c %%a "$q")" "$(readlink "$q")"; exit 0; fi\n'
            'if [ -d "$q" ]; then echo DIR "$(stat -c %%a "$q")"; exit 0; fi\n'
            'if [ -f "$q" ]; then echo FILE "$(stat -c %%a "$q")" "$(stat -c %%s "$q")" "$(sha256sum "$q" | awk \'{print $1}\')"; exit 0; fi\n'
            'echo OTHER; exit 5\n' % shlex.quote(path)
        )
        result = self._run(script, timeout=60)
        if result.returncode != 0:
            raise ReleaseError('stat failed for ' + path)
        line = result.stdout.decode(errors='replace').strip().splitlines()[-1]
        if line == 'ABSENT':
            return None
        bits = line.split(' ', 3)
        kind = bits[0]
        if kind == 'DIR':
            return {'type': 'dir', 'mode': int(bits[1], 8)}
        if kind == 'SYMLINK':
            return {'type': 'symlink', 'mode': int(bits[1], 8), 'target': bits[2] if len(bits) < 4 else line.split(' ', 2)[2]}
        if kind == 'FILE':
            _k, mode, size, digest = line.split(' ', 3)
            return {'type': 'file', 'mode': int(mode, 8), 'size': int(size), 'sha256': digest}
        raise ReleaseError('Unexpected remote node: ' + path)

    def read_bytes(self, path):
        script = 'set -eu\n' + guard_prefix(path) + 'cat %s\n' % shlex.quote(path)
        result = self._run(script, timeout=120)
        if result.returncode != 0:
            raise ReleaseError('read failed for ' + path)
        return result.stdout

    def list_dir(self, path):
        script = 'set -eu\n' + guard_prefix(path) + 'ls -1A %s\n' % shlex.quote(path)
        result = self._run(script, timeout=30)
        if result.returncode != 0:
            raise ReleaseError('list failed for ' + path)
        return [line for line in result.stdout.decode(errors='replace').splitlines() if line]

    def mkdir(self, path, mode=0o755):
        script = 'set -eu\n' + guard_prefix(path) + 'mkdir -m %o %s\n' % (mode, shlex.quote(path))
        result = self._run(script, timeout=30)
        if result.returncode != 0:
            raise ReleaseError('mkdir failed for ' + path)

    def write_file(self, path, data: bytes, mode: int):
        script = 'set -eu\n' + guard_prefix(path) + 'cat > %s\nchmod %o %s\n' % (
            shlex.quote(path), mode, shlex.quote(path))
        result = self._run(script, timeout=180, data=data)
        if result.returncode != 0:
            raise ReleaseError('write failed for ' + path)

    def make_symlink(self, path, target):
        script = 'set -eu\n' + guard_prefix(path) + 'ln -s %s %s\n' % (shlex.quote(target), shlex.quote(path))
        result = self._run(script, timeout=30)
        if result.returncode != 0:
            raise ReleaseError('symlink failed for ' + path)

    def rename(self, src, dst):
        result = self._run(script_rename(src, dst), timeout=60)
        if result.returncode != 0:
            detail = result.stderr.decode(errors='replace')[-300:]
            if 'SYMLINK_ANCESTOR' in result.stdout.decode(errors='replace') or 'SYMLINK_ANCESTOR' in detail:
                raise ReleaseError('Remote ancestor is a symlink')
            raise ReleaseError('rename failed: ' + src)
        return True

    def prepare_concat_view(self, allow_unformatted=False):
        info = self._preflight
        if info is None or len(info['parts']) != 29:
            raise ReleaseError('Original native layout proof is required before creating concat aliases')
        module = _plain_pc(BUNDLE_ENGINE / 'runtime-tools' / 'b535_root_concat.ko').read_bytes()
        if _sha256(module) != CONCAT_MODULE_SHA:
            raise ReleaseError('Concat module pin mismatch')
        path = '/run/b535-engine-tools-v1/b535_root_concat.ko'
        self.write_file(path, module, 0o600)
        if self.read_bytes(path) != module:
            raise ReleaseError('Concat module transport readback mismatch')
        # Never touch a write-mounted native full WebUI view or another writer.
        command = """set -eu
if awk '$2 == "/app/webroot" && $4 ~ /(^|,)rw(,|$)/ {found=1} END {exit !found}' /proc/mounts; then
 echo FULL_WEBUI_WRITE_MOUNTED; exit 3
fi
if awk '$2 == "/app/webroot" {found=1} END {exit !found}' /proc/mounts; then
 umount /app/webroot
fi
if [ ! -d /sys/module/b535_root_concat ]; then
 insmod /run/b535-engine-tools-v1/b535_root_concat.ko
fi
idx=''
for d in /sys/class/mtd/mtd[0-9]*; do
 n=${d##*/mtd}; case "$n" in ''|*[!0-9]*) continue;; esac
 if [ "$(cat "$d/name")" = b535-root-update-concat ]; then
  [ -z "$idx" ] || exit 4; idx=$n
 fi
done
[ -n "$idx" ]
[ ! -L /dev/block ]
mkdir -p /dev/block
if [ -e /dev/block/b535-root-concat ]; then
 [ -b /dev/block/b535-root-concat ]
 [ "$(ls -l /dev/block/b535-root-concat | awk '{gsub(",", "", $5); print $5 ":" $6}')" = "31:$idx" ]
else
 mknod /dev/block/b535-root-concat b 31 "$idx"
 chmod 600 /dev/block/b535-root-concat
fi
[ ! -L /run/b535-webui-concat ]
mkdir -p /run/b535-webui-concat
if ! awk '$2 == "/run/b535-webui-concat" {found=1} END {exit !found}' /proc/mounts; then
 if ! mount -t jffs2 -o ro /dev/block/b535-root-concat /run/b535-webui-concat; then
  echo CONCAT_UNFORMATTED; exit 17
 fi
fi
"""
        result = self._run(command, timeout=120)
        if result.returncode == 17 and allow_unformatted:
            return False
        if result.returncode:
            raise ReleaseError('Cannot prepare the verified read-only concat WebUI view')
        return True

    def prepare_writes(self, include_webui=True):
        # Caller invokes this ONLY after both complete raw backup verification
        # and immutable managed-file snapshots. Preflight itself stays read-only.
        info = self._preflight or self.preflight()
        if include_webui and (not info.get('webui_bounded_verified') or not info.get('prepared_layout')):
            raise ReleaseError('Native webui is larger than the own-kernel view; a verified bounded writable alias is required before installation. No NAND writes performed.')
        if include_webui:
            self.prepare_concat_view()
        for mount in info['mounts']:
            if mount == CONCAT_MOUNT and not include_webui:
                continue
            options = info['mounts'][mount].get('options', '')
            if 'ro' not in options.split(','):
                continue
            if mount == '/run/b535-usb-system':
                command = 'set -eu\nmount -o remount,rw /system\nmount -o remount,bind,rw /run/b535-usb-system\n'
            else:
                command = 'set -eu\nmount -o remount,rw %s\n' % shlex.quote(mount)
            result = self._run(command, timeout=60)
            if result.returncode:
                raise ReleaseError('Cannot make the proven maintenance mount writable: ' + mount)
        after = self.preflight()
        if any('rw' not in row.get('options', '').split(',') for mount, row in after['mounts'].items() if include_webui or mount != CONCAT_MOUNT):
            raise ReleaseError('Maintenance mounts are not writable after remount')


    def remove_staging(self, path, job):
        if not re.fullmatch(re.escape(RELEASE_ID) + r'-[0-9a-f]{12}', job):
            raise ReleaseError('Invalid staging job')
        roots = [mount + '/.b535-' + kind + '-' + job for mount, _, _ in MOUNT_NEED for kind in ('stage','old','restore','restore-hold')]
        if not any(path == root or path.startswith(root + '/') for root in roots):
            raise ReleaseError('Refusing to remove a non-staging path')
        result = self._run(script_remove(path), timeout=120)
        if result.returncode:
            raise ReleaseError('Staging cleanup failed')

    def sync(self):
        result = self._run('set -eu\nsync\n', timeout=120)
        if result.returncode:
            raise ReleaseError('NAND sync failed')

    def note_publish(self, logical):
        return None

    def remove_managed(self, path):
        if path == device_path(ROOT_SQUASHFS):
            pass
        elif logical_root(path) != path and path != PASSWD:
            # Only exact managed roots are removed. Callers pass logical paths;
            # this method receives device paths, so check the device form too.
            logical = path.replace('/run/b535-usb-system', '/system', 1) if path.startswith('/run/b535-usb-system') else path
            if logical_root(logical) != logical:
                raise ReleaseError('Refusing to remove a path that is not a managed root')
        result = self._run(script_remove(path), timeout=60)
        if result.returncode != 0:
            raise ReleaseError('remove failed for ' + path)


def _journal_path(report_dir: Path) -> Path:
    return report_dir / 'native-file-journal.json'


def _load_journal(report_dir: Path):
    path = _journal_path(report_dir)
    if not path.exists():
        return None
    journal = json.loads(_plain_pc(path).read_text())
    if not isinstance(journal, dict) or not re.fullmatch(re.escape(RELEASE_ID) + r'-[0-9a-f]{12}', journal.get('job', '')):
        raise ReleaseError('Invalid journal job identity')
    if journal.get('phase') not in ('preflight','snapshotted','staging','staged','publishing','activated','restoring','restored','failed-needs-restore','factory-format-started','factory-recovery-required'):
        raise ReleaseError('Invalid journal phase')
    for key in ('mac_sha256','oeminfo_sha256'):
        if not HEX64.fullmatch(journal.get('binding', {}).get(key, '')):
            raise ReleaseError('Invalid journal device binding')
    return journal


def _save_journal(report_dir: Path, journal: dict):
    path = _journal_path(report_dir)
    _plain_pc(report_dir, directory=True)
    tmp = path.with_suffix('.json.tmp')
    with tmp.open('w') as handle:
        json.dump(journal, handle, indent=2)
        handle.write('\n')
        handle.flush()
        os.fsync(handle.fileno())
    _private(tmp)
    tmp.replace(path)
    _private(path)


def _new_job(release_id: str) -> str:
    token = hashlib.sha256(os.urandom(16)).hexdigest()[:12]
    job = '%s-%s' % (release_id, token)
    if not SAFE_ID.fullmatch(job):
        raise ReleaseError('job id rejected')
    return job


def _stage_root(mount: str, job: str) -> str:
    return mount.rstrip('/') + '/.b535-stage-' + job


def _old_root(mount: str, job: str) -> str:
    return mount.rstrip('/') + '/.b535-old-' + job


def _walk_remote(backend, path):
    info = backend.stat(path)
    if info is None:
        return None
    if info['type'] == 'file':
        data = backend.read_bytes(path)
        if _sha256(data) != info.get('sha256', _sha256(data)):
            raise ReleaseError('Readback hash mismatch while snapshotting ' + path)
        info = dict(info)
        info['data'] = data
        info['sha256'] = _sha256(data)
        return info
    if info['type'] == 'symlink':
        return info
    if info['type'] != 'dir':
        raise ReleaseError('Managed root is not a file, symlink, or directory: ' + path)
    children = {}
    for name in backend.list_dir(path):
        if not _child_name_ok(name):
            raise ReleaseError('Unsafe snapshot child name')
        children[name] = _walk_remote(backend, path + '/' + name)
    info = dict(info)
    info['children'] = children
    return info


def _snapshot_roots(backend, report_dir: Path, job: str, binding: dict):
    snap_dir = report_dir / 'private-managed' / job
    if snap_dir.exists():
        raise ReleaseError('Private managed backup already exists and will not be overwritten')
    snap_dir.mkdir(mode=0o700, parents=True)
    _plain_pc(snap_dir, directory=True)
    _private(snap_dir, directory=True)
    roots = {}
    for logical in MANAGED_ROOTS:
        current = _walk_remote(backend, device_path(logical))
        roots[logical] = {'present': current is not None, 'node': _public_node(current)}
        blob = snap_dir / (_safe_name(logical) + '.json')
        _write_private_json(blob, current if current is not None else {'absent': True})
        roots[logical]['blob_sha256'] = _sha256(blob.read_bytes())
    guard = None
    autostart = roots[AUTOSTART]
    if autostart['present'] and autostart['node']['type'] == 'dir':
        guard = GUARD_NAME in (autostart['node'].get('children') or {})
    document = {'job': job, 'device': binding, 'roots': {k: {'present': v['present'], 'blob_sha256': v['blob_sha256']} for k, v in roots.items()}, 'autostart_guard_present': guard}
    _write_private_json(snap_dir / 'index.json', document)
    return snap_dir, roots


def _public_node(node):
    if node is None:
        return None
    out = {'type': node['type'], 'mode': node.get('mode')}
    if node['type'] == 'file':
        out['sha256'] = node['sha256']
        out['size'] = len(node['data'])
    elif node['type'] == 'symlink':
        out['target'] = node['target']
    else:
        out['children'] = sorted((node.get('children') or {}))
    return out


def _safe_name(logical: str) -> str:
    return logical.strip('/').replace('/', '__')


def _write_private_json(path: Path, value):
    def _shrink(node):
        if isinstance(node, dict) and 'data' in node and isinstance(node['data'], bytes):
            clone = dict(node)
            clone['data_b64'] = __import__('base64').b64encode(node['data']).decode()
            del clone['data']
            return clone
        if isinstance(node, dict):
            return {k: _shrink(v) for k, v in node.items()}
        return node

    raw = json.dumps(_shrink(value)).encode() + b'\n'
    with path.open('xb') as handle:
        _private(path)
        handle.write(raw)
        handle.flush()
        os.fsync(handle.fileno())


def _read_private_json(path: Path):
    import base64
    raw = json.loads(_plain_pc(path).read_text())

    def _grow(node):
        if isinstance(node, dict) and 'data_b64' in node:
            node = dict(node)
            node['data'] = base64.b64decode(node.pop('data_b64'), validate=True)
            return node
        if isinstance(node, dict):
            return {k: _grow(v) for k, v in node.items()}
        return node

    return _grow(raw)


def _patch_root_password(data: bytes) -> bytes:
    text = data.decode('utf-8')
    if text.endswith('\n'):
        ending = '\n'
        body = text[:-1]
    else:
        ending = ''
        body = text
    lines = body.split('\n') if body else []
    found = False
    out = []
    for line in lines:
        fields = line.split(':')
        if fields and fields[0] == 'root':
            if len(fields) < 7:
                raise ReleaseError('Original root passwd line is not a standard 7-field record')
            fields[1] = ''
            found = True
            line = ':'.join(fields)
        out.append(line)
    if not found:
        raise ReleaseError('Original passwd has no root account to patch')
    patched = ('\n'.join(out) + ending).encode()
    # Every non-root line must be unchanged.
    def accounts(blob):
        rows = {}
        for line in blob.decode().splitlines():
            if not line or line.startswith('#'):
                continue
            name = line.split(':', 1)[0]
            rows[name] = line
        return rows
    before, after = accounts(data), accounts(patched)
    if set(before) != set(after) or any(after[name] != before[name] for name in before if name != 'root'):
        raise ReleaseError('passwd patch changed an account other than root')
    return patched


def _needed_bytes(nodes: dict) -> int:
    return sum(len(node['data']) for node in nodes.values() if node['type'] == 'file') + FREE_MARGIN


ROOT_SQUASHFS = '/app/webroot/openwrt-root.squashfs'


def _inplace_root_ok(backend, nodes, snapshot_nodes, free, required):
    if ROOT_SQUASHFS not in nodes:
        return False
    cur = backend.stat(device_path(ROOT_SQUASHFS))
    if cur is None or cur.get('type') != 'file' or cur.get('sha256') == nodes[ROOT_SQUASHFS]['sha256']:
        return False
    orig = snapshot_nodes.get(ROOT_SQUASHFS)
    if not orig or orig.get('absent') or orig.get('type') != 'file' or _sha256(orig['data']) != cur.get('sha256'):
        return False
    return free + int(cur.get('size') or 0) >= required


def _inplace_replace_root(backend, job, subset, orig):
    dest = device_path(ROOT_SQUASHFS)
    if _tree_matches(backend, dest, ROOT_SQUASHFS, subset):
        return
    cur = backend.stat(dest)
    if cur is not None:
        if cur.get('type') != 'file' or not orig or orig.get('absent') or cur.get('sha256') != _sha256(orig['data']):
            raise ReleaseError('In-place root replacement refused: live root is not the backed-up original')
        backend.remove_managed(dest)
        _sync(backend)

    def build(backend, d):
        _materialize(backend, d, ROOT_SQUASHFS, subset)

    staged = _stage_tree(backend, job, ROOT_SQUASHFS, build)
    _verify_tree(backend, staged, ROOT_SQUASHFS, subset)
    _sync(backend)


def _ensure_guard(backend, job: str):
    device = device_path(AUTOSTART)
    info = backend.stat(device)
    if info is None:
        return False
    if info['type'] != 'dir':
        raise ReleaseError('Existing autostart path is not a directory')
    if backend.stat(device + '/enabled') is None:
        return False
    guard = device + '/' + GUARD_NAME
    current = backend.stat(guard)
    if current is None:
        backend.write_file(guard, b'disabled\n', 0o644)
        current = backend.stat(guard)
    if current is None or current.get('type') != 'file':
        raise ReleaseError('Could not verify the autostart disabled guard')
    return True


def _require_autostart_guard_absent(backend):
    """Observe only: a retained/recreated guard must never be bypassed on retry."""
    guard = device_path(AUTOSTART) + '/' + GUARD_NAME
    if backend.stat(guard) is not None:
        raise ReleaseError('Autostart disabled guard is present: ' + guard +
                           '; activation cannot be reported as successful. Preserve the backup and use recovery/manual diagnosis; do not automatically remove the guard or retry activation blindly.')


def _tree_matches(backend, path, logical, nodes):
    try:
        return bool(_verify_tree(backend, path, logical, nodes))
    except ReleaseError:
        return False


def _covers(logicals, root):
    if root in logicals:
        return True
    prefix = root + '/'
    return any(item.startswith(prefix) for item in logicals)


def _publish_order(logicals, include_passwd):
    roots = []
    for logical in MANAGED_ROOTS:
        if logical in (AUTOSTART, ACTIVATION, PASSWD):
            continue
        if _covers(logicals, logical) or logical in RETIRED_ROOTS:
            roots.append(logical)
    if include_passwd:
        roots.append(PASSWD)
    if _covers(logicals, AUTOSTART):
        roots.append(AUTOSTART)
    if _covers(logicals, ACTIVATION):
        roots.append(ACTIVATION)
    return roots


def _stage_tree(backend, job: str, logical: str, node_builder):
    mount = _mount_for(logical)
    stage_parent = _stage_root(mount, job)
    if backend.stat(stage_parent) is None:
        backend.mkdir(stage_parent, 0o700)
    leaf = logical.rsplit('/', 1)[-1]
    # File roots keep their filename; directory roots are a directory of that name.
    staged = stage_parent + '/' + leaf
    if backend.stat(staged) is not None:
        backend.remove_staging(staged, job)
    node_builder(backend, staged)
    return staged


def _materialize(backend, dest, logical, nodes):
    if logical in FILE_ROOTS:
        node = nodes[logical]
        if node['type'] == 'symlink':
            backend.make_symlink(dest, node['target'])
        else:
            backend.write_file(dest, node['data'], node['mode'])
        return
    backend.mkdir(dest, nodes.get(logical, {}).get('mode', 0o755))
    prefix = logical + '/'
    for path, node in sorted(nodes.items()):
        if path != logical and not path.startswith(prefix):
            continue
        rel = path[len(prefix):] if path != logical else ''
        if not rel:
            continue
        target = dest + '/' + rel
        parent = target.rsplit('/', 1)[0]
        _mkdir_p(backend, parent)
        if node['type'] == 'dir':
            if backend.stat(target) is None:
                backend.mkdir(target, node['mode'])
        elif node['type'] == 'symlink':
            backend.make_symlink(target, node['target'])
        else:
            backend.write_file(target, node['data'], node['mode'])


def _mkdir_p(backend, path):
    if path in ('', '/') or backend.stat(path) is not None:
        return
    _mkdir_p(backend, path.rsplit('/', 1)[0])
    backend.mkdir(path, 0o755)


def _verify_tree(backend, path, logical, nodes):
    if logical in FILE_ROOTS:
        return _verify_node(backend, path, nodes[logical])
    info = backend.stat(path)
    if info is None or info['type'] != 'dir':
        raise ReleaseError('Staged directory missing: ' + logical)
    if logical in nodes and info.get('mode') != nodes[logical]['mode']:
        raise ReleaseError('Staged root directory mode mismatch: ' + logical)
    prefix = logical + '/'
    expected = {logical}
    for item in nodes:
        if item == logical or item.startswith(prefix):
            expected.add(item)
            parent = posixpath.dirname(item)
            while parent.startswith(prefix):
                expected.add(parent)
                parent = posixpath.dirname(parent)
    def names(directory, item):
        children = backend.list_dir(directory)
        if any(not _child_name_ok(name) for name in children):
            raise ReleaseError('Unsafe readback directory child')
        wanted = {posixpath.basename(child) for child in expected if posixpath.dirname(child) == item}
        if set(children) != wanted:
            raise ReleaseError('Readback contains missing or unexpected names: ' + item)
        for name in children:
            child = item + '/' + name
            node = nodes.get(child)
            if node is None or node['type'] == 'dir':
                metadata = backend.stat(directory + '/' + name)
                if metadata is None or metadata['type'] != 'dir':
                    raise ReleaseError('Readback directory was replaced by another node type')
                names(directory + '/' + name, child)
    names(path, logical)
    for item, node in nodes.items():
        if item != logical and not item.startswith(prefix):
            continue
        if item == logical:
            continue
        rel = item[len(prefix):]
        if not _verify_node(backend, path + '/' + rel, node):
            raise ReleaseError('Staged readback mismatch: ' + item)
    return True


def _verify_node(backend, path, node):
    info = backend.stat(path)
    if info is None or info['type'] != node['type']:
        raise ReleaseError('Readback type mismatch at ' + path)
    if node['type'] == 'dir':
        if info.get('mode') != node['mode']:
            raise ReleaseError('Directory mode mismatch at ' + path)
        return True
    if node['type'] == 'symlink':
        if info.get('target') != node['target']:
            raise ReleaseError('Readback symlink mismatch at ' + path)
        return True
    if info.get('mode') != node['mode']:
        raise ReleaseError('File mode mismatch at ' + path)
    data = backend.read_bytes(path)
    if _sha256(data) != node['sha256'] or len(data) != len(node['data']):
        raise ReleaseError('Readback hash mismatch at ' + path)
    return True


def _retire_one(backend, job, logical):
    mount = _mount_for(logical)
    dest = device_path(logical)
    current = backend.stat(dest)
    if current is not None:
        old_dir = _old_root(mount, job)
        if backend.stat(old_dir) is None:
            backend.mkdir(old_dir, 0o700)
        preserved = old_dir + '/' + logical.rsplit('/', 1)[-1]
        if backend.stat(preserved) is not None:
            raise ReleaseError('Rollback name already exists for a retired root: ' + logical)
        backend.rename(dest, preserved)
        _sync(backend)
    if backend.stat(dest) is not None:
        raise ReleaseError('Retired root is still present: ' + logical)
    backend.note_publish(logical)


def _activate_one(backend, job, logical, nodes, original_present):
    if logical in RETIRED_ROOTS:
        _retire_one(backend, job, logical)
        return original_present
    mount = _mount_for(logical)
    leaf = logical.rsplit('/', 1)[-1]
    staged = _stage_root(mount, job) + '/' + leaf
    dest = device_path(logical)
    if _tree_matches(backend, dest, logical, nodes):
        backend.note_publish(logical)
        return original_present
    old_dir = _old_root(mount, job)
    if backend.stat(old_dir) is None:
        backend.mkdir(old_dir, 0o700)
    current = backend.stat(dest)
    if current is not None:
        preserved = old_dir + '/' + leaf
        if backend.stat(preserved) is None:
            backend.rename(dest, preserved)
        elif not _same_as_remote(backend, preserved, current):
            raise ReleaseError('Rollback name already exists with different content: ' + logical)
        else:
            raise ReleaseError('Destination exists and does not match the staged payload: ' + logical)
    if backend.stat(staged) is None:
        raise ReleaseError('Stage disappeared before publish: ' + logical)
    backend.rename(staged, dest)
    _sync(backend)
    backend.note_publish(logical)
    _verify_tree(backend, dest, logical, nodes)
    return original_present


def _same_as_remote(backend, path, previous):
    info = backend.stat(path)
    if info is None or info['type'] != previous['type']:
        return False
    if previous['type'] == 'file':
        return info.get('sha256') == previous.get('sha256') and info.get('size') == previous.get('size')
    return True


def _child_name_ok(name):
    return isinstance(name, str) and bool(name) and name not in ('.', '..') and not any(c in name for c in ('/', '\\', '\x00', '\n', '\r'))


def _validate_snapshot_node(node, budget=None):
    if budget is None:
        budget = [0, 0]
    if not isinstance(node, dict):
        raise ReleaseError('Invalid snapshot node')
    budget[0] += 1
    if budget[0] > 20000:
        raise ReleaseError('Snapshot has too many nodes')
    mode = node.get('mode')
    if type(mode) is not int or mode < 0 or mode > 0o7777:
        raise ReleaseError('Invalid snapshot mode')
    kind = node.get('type')
    if kind == 'file':
        data = node.get('data')
        if not isinstance(data, bytes) or not HEX64.fullmatch(node.get('sha256', '')) or _sha256(data) != node['sha256'] or node.get('size') != len(data):
            raise ReleaseError('Snapshot file hash/size mismatch')
        budget[1] += len(data)
        if budget[1] > 256 * 1024 * 1024:
            raise ReleaseError('Snapshot exceeds the bounded logical backup size')
    elif kind == 'symlink':
        target = node.get('target')
        if not isinstance(target, str) or not target or '\x00' in target or '\n' in target:
            raise ReleaseError('Invalid snapshot symlink')
    elif kind == 'dir':
        children = node.get('children')
        if not isinstance(children, dict) or any(not _child_name_ok(name) for name in children):
            raise ReleaseError('Invalid snapshot child path')
        for child in children.values():
            _validate_snapshot_node(child, budget)
    else:
        raise ReleaseError('Invalid snapshot node type')


def _load_snapshot(report_dir, journal):
    directory = _plain_pc(Path(report_dir) / 'private-managed' / journal['job'], directory=True)
    index_path = _plain_pc(directory / 'index.json')
    if _sha256(index_path.read_bytes()) != journal.get('snapshot_index_sha256'):
        raise ReleaseError('Logical backup index hash mismatch')
    index = json.loads(index_path.read_text())
    if index.get('job') != journal['job'] or any(index.get('device', {}).get(k) != journal['binding'][k] for k in ('mac_sha256','oeminfo_sha256')) or set(index.get('roots', {})) != set(MANAGED_ROOTS):
        raise ReleaseError('Logical backup device or roots mismatch')
    nodes = {}
    for logical, record in index['roots'].items():
        blob = _plain_pc(directory / (_safe_name(logical) + '.json'))
        if _sha256(blob.read_bytes()) != record.get('blob_sha256'):
            raise ReleaseError('Logical backup blob hash mismatch: ' + logical)
        node = _read_private_json(blob)
        if type(record.get('present')) is not bool:
            raise ReleaseError('Invalid snapshot presence record')
        if record['present']:
            _validate_snapshot_node(node)
        elif node != {'absent': True}:
            raise ReleaseError('Absent snapshot root has unexpected contents')
        nodes[logical] = node
    return index, nodes


def _node_equal(actual, expected):
    if expected is None or expected.get('absent'):
        return actual is None
    if actual is None or actual.get('type') != expected['type']:
        return False
    kind = expected['type']
    if kind == 'symlink':
        return actual.get('target') == expected['target']
    if actual.get('mode') != expected['mode']:
        return False
    if kind == 'file':
        return actual.get('sha256') == expected['sha256'] and len(actual.get('data', b'')) == len(expected['data'])
    a = actual.get('children', {})
    e = expected.get('children', {})
    return set(a) == set(e) and all(_node_equal(a[name], e[name]) for name in e)


def _sync(backend):
    backend.sync()


def _checkpoint(backend, report_dir, journal):
    # A small durable receipt survives a lost PC-side acknowledgement. It does
    # not select a boot image or authorize an unverified payload.
    mount = '/online'
    root = _stage_root(mount, journal['job'])
    if backend.stat(root) is None:
        backend.mkdir(root, 0o700)
    backend.write_file(root + '/TRANSACTION.json', json.dumps({'job': journal['job'], 'phase': journal['phase'], 'published': journal.get('published', [])}).encode(), 0o600)
    _sync(backend)
    _save_journal(report_dir, journal)


def _cleanup_online_originals(backend, report_dir, raw_backup_dir, journal, nodes):
    """Drop only this job's ONLINE duplicate after independently rechecking PC recovery."""
    if journal.get('phase') != 'activated':
        raise ReleaseError('Original cleanup requires durable activation')
    binding = verify_caller_raw_backup(raw_backup_dir, backend)
    if any(binding[k] != journal['binding'][k] for k in ('mac_sha256','oeminfo_sha256')):
        raise ReleaseError('Cleanup backup device mismatch')
    _load_snapshot(report_dir, journal)  # Rehash every private original before deleting any duplicate.
    if not HEX64.fullmatch(str(journal.get('payload_sha256', ''))) or journal.get('activation_readback_verified') != journal.get('payload_sha256'):
        raise ReleaseError('Original cleanup requires durable complete activation readback proof')
    mounts = ['/online']
    if not journal.get('factory'):
        mounts.append(CONCAT_MOUNT)
    for mount in mounts:
        path = _old_root(mount, journal['job'])
        info = backend.stat(path)
        if info is not None:
            if info.get('type') != 'dir':
                raise ReleaseError('Original rollback root is not a directory: ' + mount)
            backend.remove_staging(path, journal['job'])
            _sync(backend)


def install_release(release_dir, backend, report_dir, raw_backup_dir, root_password_empty=False, factory_initialize=False):
    report_dir = Path(report_dir)
    report_dir.mkdir(mode=0o700, parents=True, exist_ok=True)
    _plain_pc(report_dir, directory=True)
    _private(report_dir, directory=True)
    if root_password_empty and isinstance(backend, SSHBackend):
        raise ReleaseError('Native SSH credentials are preserved; the installed OpenWrt root account is already empty. Native credential transition is not supported.')
    manifest = validate_release(release_dir)
    nodes = load_payload_nodes(manifest)
    if manifest.get('finalized') is not True:
        raise ReleaseError('Release is not finalized; validation/backup are available but installation is not')
    if PASSWD in nodes:
        raise ReleaseError('Payload contains passwd')
    pre = backend.preflight()
    for mount in pre['mounts']:
        if mount not in {row[0] for row in MOUNT_NEED}:
            raise ReleaseError('Unexpected preflight mount')
    binding = verify_caller_raw_backup(raw_backup_dir, backend)
    if binding['mac_sha256'] != pre['mac_sha256'] or binding['oeminfo_sha256'] != pre['oeminfo_sha256']:
        raise ReleaseError('Preflight identity and backup binding differ')
    journal = _load_journal(report_dir)
    if journal and any(journal['binding'].get(k) != binding[k] for k in ('mac_sha256','oeminfo_sha256')):
        raise ReleaseError('Install journal belongs to another device')
    if journal and journal.get('payload_sha256') not in (None, manifest['payload_sha256']):
        raise ReleaseError('Install journal belongs to another payload')
    if journal and journal.get('phase') == 'restored':
        raise ReleaseError('This job has been restored; choose a fresh report directory')
    if journal and journal.get('release_id') != RELEASE_ID:
        raise ReleaseError('Report directory journal belongs to another release')
    if journal and journal.get('phase') == 'activated':
        _finish_activated(backend, report_dir, raw_backup_dir, journal, nodes)
        _require_autostart_guard_absent(backend)
        return {'job': journal['job'], 'phase': 'activated', 'resumed': True, 'already_applied': True}
    if journal and journal.get('phase') in ('restoring','failed-needs-restore','factory-format-started','factory-recovery-required'):
        raise ReleaseError('Job %s is in recovery state; restore_release is available and install will not continue' % journal['job'])
    if journal is None:
        job = _new_job(RELEASE_ID)
        journal = {'job': job, 'release_id': RELEASE_ID, 'phase': 'preflight', 'root_password_empty': bool(root_password_empty), 'binding': binding, 'payload_sha256': manifest['payload_sha256'], 'original_prepared': bool(pre.get('prepared_layout', True)), 'factory_initialize': bool(factory_initialize)}
        _save_journal(report_dir, journal)
        snap_dir, _ = _snapshot_roots(backend, report_dir, job, binding)
        journal['snapshot_index_sha256'] = _sha256((snap_dir / 'index.json').read_bytes())
        journal['phase'] = 'snapshotted'
        _save_journal(report_dir, journal)
    else:
        job = journal['job']
        root_password_empty = journal.get('root_password_empty', root_password_empty)
        journal['root_password_empty'] = bool(root_password_empty)
        factory_initialize = journal.get('factory_initialize', factory_initialize)
        journal['factory_initialize'] = bool(factory_initialize)
    snap_index, snapshot_nodes = _load_snapshot(report_dir, journal)
    journal['payload_sha256'] = manifest['payload_sha256']
    if root_password_empty:
        original = snapshot_nodes[PASSWD]
        if not original or original.get('absent') or original.get('type') != 'file':
            raise ReleaseError('Cannot patch root password without the original passwd snapshot')
        nodes = dict(nodes)
        nodes[PASSWD] = {'type': 'file', 'mode': original.get('mode', 0o644), 'data': _patch_root_password(original['data']), 'sha256': None}
        nodes[PASSWD]['sha256'] = _sha256(nodes[PASSWD]['data'])
    factory_mode = bool(factory_initialize or journal.get('factory'))
    mounts_needed = {_mount_for(logical) for logical in nodes if not factory_mode or _mount_for(logical) != CONCAT_MOUNT}
    for mount in mounts_needed:
        if mount not in pre['mounts']:
            raise ReleaseError('Required mount disappeared before staging: ' + mount)
        free = backend.free_bytes(mount)
        mount_nodes = {path: node for path, node in nodes.items() if _mount_for(path) == mount}
        required = _needed_bytes(mount_nodes)
        if factory_mode and not journal.get('factory') and mount == '/online':
            required += 0x1100000
        if free < required and mount == CONCAT_MOUNT and not factory_mode:
            if journal.get('inplace_root') or _inplace_root_ok(backend, nodes, snapshot_nodes, free, required):
                journal['inplace_root'] = True
                _save_journal(report_dir, journal)
                continue
        if free < required:
            raise ReleaseError('Not enough free bytes on ' + mount)
    backend.prepare_writes(include_webui=not factory_mode)
    if journal.get('phase') in ('preflight', 'snapshotted', 'staging'):
        journal['phase'] = 'staging'
        _checkpoint(backend, report_dir, journal)
        journal['roots'] = _publish_order(set(nodes), PASSWD in nodes)
        for logical in journal['roots']:
            if factory_mode and logical == '/app/webroot/openwrt-root.squashfs':
                continue
            if logical in RETIRED_ROOTS:
                continue
            if logical == ROOT_SQUASHFS and journal.get('inplace_root'):
                continue
            subset = _subset(nodes, logical)

            def build(backend, dest, logical=logical, subset=subset):
                _materialize(backend, dest, logical, subset)

            staged = _stage_tree(backend, job, logical, build)
            _verify_tree(backend, staged, logical, subset)
        if factory_mode and not journal.get('factory'):
            from native_factory import Transaction
            _ensure_guard(backend, job)
            _sync(backend)
            Transaction(backend, report_dir, raw_backup_dir, journal).format_and_write_root(nodes['/app/webroot/openwrt-root.squashfs'])
        journal['phase'] = 'staged'
        journal['roots'] = _publish_order(set(nodes), PASSWD in nodes)
        _checkpoint(backend, report_dir, journal)
    if factory_mode:
        # After a confirmed format/root copy, only a complete recognized root
        # may resume publication. Never repeat a raw initial format implicitly.
        current = backend.preflight()
        if not current.get('prepared_layout', False):
            raise ReleaseError('Factory attempt requires original-backup restoration before another install')
        backend.prepare_writes()
    published = list(journal.get('published') or [])
    if AUTOSTART not in published:
        _ensure_guard(backend, job)
    journal['phase'] = 'publishing'
    journal['guard_verified'] = True
    _checkpoint(backend, report_dir, journal)
    for logical in journal['roots']:
        if logical == ACTIVATION or logical in published:
            continue
        subset = _subset(nodes, logical)
        present = snap_index['roots'][logical]['present']
        try:
            if logical == ROOT_SQUASHFS and journal.get('inplace_root'):
                _inplace_replace_root(backend, job, subset, snapshot_nodes.get(ROOT_SQUASHFS))
            _activate_one(backend, job, logical, subset, present)
        except AckLost:
            journal['phase'] = 'publishing'
            journal['ack_lost_at'] = logical
            _save_journal(report_dir, journal)
            raise
        published.append(logical)
        journal['published'] = published
        _checkpoint(backend, report_dir, journal)
    if ACTIVATION in nodes:
        try:
            _activate_one(backend, job, ACTIVATION, _subset(nodes, ACTIVATION), snap_index['roots'][ACTIVATION]['present'])
        except AckLost:
            journal['ack_lost_at'] = ACTIVATION
            dest = device_path(ACTIVATION)
            info = backend.stat(dest)
            want = nodes[ACTIVATION]['sha256']
            staged = _stage_root(_mount_for(ACTIVATION), job) + '/autorun.sh'
            if info and info.get('sha256') == want:
                journal['activation_observed_by_probe'] = True
                _save_journal(report_dir, journal)
            elif (info is None or info.get('sha256') != want) and backend.stat(staged) is not None:
                journal['phase'] = 'publishing'
                _save_journal(report_dir, journal)
                raise AckLost('Activation ack lost; original autorun.sh still in place and stage remains')
            else:
                journal['phase'] = 'failed-needs-restore'
                _save_journal(report_dir, journal)
                raise ReleaseError('Activation ack lost and readback does not show a resumable autorun.sh')
        if ACTIVATION not in published:
            published.append(ACTIVATION)
        journal['published'] = published
    # Verify the complete initial image before committing activation. Runtime files
    # may legitimately change after boot; resumed duplicate cleanup uses this
    # durable proof plus reverified original PC backups, rather than freezing UCI.
    _require_autostart_guard_absent(backend)
    for logical in _publish_order(set(nodes), PASSWD in nodes):
        if logical in RETIRED_ROOTS:
            if backend.stat(device_path(logical)) is not None:
                raise ReleaseError('Retired root reappeared: ' + logical)
            continue
        _verify_tree(backend, device_path(logical), logical, _subset(nodes, logical))
    _require_autostart_guard_absent(backend)
    journal['activation_readback_verified'] = manifest['payload_sha256']
    journal['phase'] = 'activated'
    _checkpoint(backend, report_dir, journal)
    _finish_activated(backend, report_dir, raw_backup_dir, journal, nodes)
    return {'job': job, 'phase': 'activated', 'published': journal['roots'], 'binding': binding}


def _finish_activated(backend, report_dir, raw_backup_dir, journal, nodes):
    job = journal['job']
    _require_autostart_guard_absent(backend)
    enabled = device_path(AUTOSTART) + '/enabled'
    info = backend.stat(enabled)
    if info is None:
        backend.write_file(enabled, b'', 0o644)
        info = backend.stat(enabled)
    if info is None or info.get('type') != 'file':
        raise ReleaseError('Could not verify the final autostart enable marker')
    _sync(backend)
    _cleanup_online_originals(backend, report_dir, raw_backup_dir, journal, nodes)
    if journal.get('factory'):
        from native_factory import Transaction
        Transaction(backend, report_dir, raw_backup_dir, journal).cleanup_source()
    for logical in journal.get('roots') or []:
        path = _stage_root(_mount_for(logical), job) + '/' + posixpath.basename(logical)
        if backend.stat(path) is not None:
            backend.remove_staging(path, job)
    for mount, _name, _types in MOUNT_NEED:
        for path in (_stage_root(mount, job), _old_root(mount, job) if mount == '/run/b535-usb-system' else None):
            if path and backend.stat(path) is not None:
                backend.remove_staging(path, job)
    _sync(backend)


def _subset(nodes, logical):
    if logical in FILE_ROOTS:
        return {logical: nodes[logical]}
    prefix = logical + '/'
    return {path: node for path, node in nodes.items() if path == logical or path.startswith(prefix)}


def _restore_node(backend, dest, node, job):
    if _node_equal(_walk_remote(backend, dest), node):
        return
    if node is None or node.get('absent'):
        if backend.stat(dest) is not None:
            backend.remove_managed(dest)
            _sync(backend)
        return
    logical = dest.replace('/run/b535-usb-system', '/system', 1) if dest.startswith('/run/b535-usb-system/') else dest
    mount = _mount_for(logical)
    leaf = posixpath.basename(dest)
    preserved = _old_root(mount, job) + '/' + leaf
    if _node_equal(_walk_remote(backend, preserved), node):
        staged = preserved
    else:
        parent = mount + '/.b535-restore-' + job
        if backend.stat(parent) is None:
            backend.mkdir(parent, 0o700)
        staged = parent + '/' + leaf
        if not _node_equal(_walk_remote(backend, staged), node):
            if backend.stat(staged) is not None:
                backend.remove_staging(staged, job)
            _write_node(backend, staged, node)
            if not _node_equal(_walk_remote(backend, staged), node):
                raise ReleaseError('Restore stage failed readback: ' + logical)
            _sync(backend)
    hold_dir = mount + '/.b535-restore-hold-' + job
    if backend.stat(hold_dir) is None:
        backend.mkdir(hold_dir, 0o700)
    if backend.stat(dest) is not None:
        hold = hold_dir + '/' + leaf
        if backend.stat(hold) is None:
            backend.rename(dest, hold)
        else:
            backend.remove_managed(dest)
        _sync(backend)
    backend.rename(staged, dest)
    _sync(backend)
    if not _node_equal(_walk_remote(backend, dest), node):
        raise ReleaseError('Restored tree failed readback: ' + logical)


def _write_node(backend, dest, node):
    if node['type'] == 'file':
        backend.write_file(dest, node['data'], node.get('mode', 0o644))
    elif node['type'] == 'symlink':
        backend.make_symlink(dest, node['target'])
    elif node['type'] == 'dir':
        backend.mkdir(dest, node.get('mode', 0o755))
        for name, child in (node.get('children') or {}).items():
            _write_node(backend, dest + '/' + name, child)
    else:
        raise ReleaseError('Snapshot node type rejected')


def restore_release(backend, report_dir, raw_backup_dir):
    report_dir = Path(report_dir)
    journal = _load_journal(report_dir)
    if not journal:
        raise ReleaseError('No install journal; refusing to guess a restore')
    pre = backend.preflight()
    binding = verify_caller_raw_backup(raw_backup_dir, backend)
    if any(binding[k] != journal['binding'][k] or binding[k] != pre[k] for k in ('mac_sha256','oeminfo_sha256')):
        raise ReleaseError('Restore device binding differs from the install journal')
    index, nodes = _load_snapshot(report_dir, journal)  # all bytes verified BEFORE any mutation
    if journal['phase'] == 'restored':
        return {'job': journal['job'], 'phase': 'restored', 'already_restored': True}
    job = journal['job']
    # Prefer the original same-filesystem renamed trees. Only missing/changed
    # preserved roots need a new copy from the private PC snapshot.
    needed = {}
    for logical, node in nodes.items():
        if journal.get('factory') and logical == '/app/webroot/openwrt-root.squashfs':
            continue
        if not index['roots'][logical]['present'] or _node_equal(_walk_remote(backend, device_path(logical)), node):
            continue
        mount = _mount_for(logical)
        old = _old_root(mount, job) + '/' + posixpath.basename(logical)
        if not _node_equal(_walk_remote(backend, old), node):
            def size(n):
                return len(n['data']) if n['type'] == 'file' else sum(size(c) for c in n.get('children', {}).values())
            needed[mount] = needed.get(mount, 0) + size(node)
    for mount, count in needed.items():
        free = backend.free_bytes(mount)
        if free < count + FREE_MARGIN and mount == CONCAT_MOUNT and not journal.get('factory'):
            cur = backend.stat(device_path(ROOT_SQUASHFS))
            if journal.get('inplace_restore') or (cur and cur.get('type') == 'file' and free + int(cur.get('size') or 0) >= count + FREE_MARGIN):
                journal['inplace_restore'] = True
                _save_journal(report_dir, journal)
                continue
        if free < count + FREE_MARGIN:
            raise ReleaseError('Insufficient space for checked restore staging on ' + mount)
    factory_history = bool(journal.get('factory'))
    restore_webui_file = not factory_history and journal.get('original_prepared', True)
    backend.prepare_writes(include_webui=restore_webui_file)
    _ensure_guard(backend, job)
    journal['phase'] = 'restoring'
    _checkpoint(backend, report_dir, journal)
    if factory_history:
        from native_factory import Transaction
        Transaction(backend, report_dir, raw_backup_dir, journal).restore_original()
    order = [root for root in MANAGED_ROOTS if root not in (AUTOSTART, ACTIVATION)] + [ACTIVATION, AUTOSTART]
    for logical in order:
        if logical == '/app/webroot/openwrt-root.squashfs' and not restore_webui_file:
            continue
        if logical == ROOT_SQUASHFS and journal.get('inplace_restore'):
            dest = device_path(logical)
            if backend.stat(dest) is not None and not _node_equal(_walk_remote(backend, dest), nodes[logical]):
                backend.remove_managed(dest)
                _sync(backend)
        _restore_node(backend, device_path(logical), nodes[logical], job)
        journal['restored_roots'] = journal.get('restored_roots', []) + [logical]
        _checkpoint(backend, report_dir, journal)
    journal['phase'] = 'restored'
    _checkpoint(backend, report_dir, journal)
    for mount, _, _ in MOUNT_NEED:
        for kind in ('stage', 'old', 'restore', 'restore-hold'):
            path = mount + '/.b535-' + kind + '-' + job
            if backend.stat(path) is not None:
                backend.remove_staging(path, job)
    _sync(backend)
    return {'job': job, 'phase': 'restored'}


def build_ssh_argv(host, port, source_address, known_hosts):
    if host != '192.168.8.1' or port not in (2222, 2223):
        raise ReleaseError('SSH target is not the pinned maintenance root')
    if source_address != '192.168.8.100':
        raise ReleaseError('Source address is not the dedicated Ethernet address')
    known = str(known_hosts)
    return [
        'sshpass', '-e', 'ssh',
        '-b', source_address,
        '-p', str(port),
        '-oStrictHostKeyChecking=yes',
        '-oUserKnownHostsFile=' + known,
        '-oPreferredAuthentications=password',
        '-oPubkeyAuthentication=no',
        '-oNumberOfPasswordPrompts=1',
        '-oConnectTimeout=12',
        '-oServerAliveInterval=5',
        '-oServerAliveCountMax=3',
        'root@' + host,
    ]


def preflight_backend(backend):
    from native_factory import assets_ready
    info = backend.preflight()
    return {'native_profile': NATIVE_PROFILE, 'kernel_release': info['kernel'],
            'mounts': info['mounts'], 'webui_bounded_verified': info.get('webui_bounded_verified', False), 'prepared_layout': info.get('prepared_layout', False), 'concat_geometry_verified': info.get('concat_geometry_verified', False), 'factory_supported': assets_ready() and info.get('concat_geometry_verified', False), 'factory_requires_verified_backup': True, 'device': {'mac_sha256': info['mac_sha256'], 'oeminfo_sha256': info['oeminfo_sha256']}}


def backup_release(backend, report_dir, raw_backup_dir, mirror=None, risk=False):
    """Read original NAND and exact managed trees; never stage firmware here."""
    report_dir = Path(report_dir)
    report_dir.mkdir(mode=0o700, parents=True, exist_ok=True)
    _plain_pc(report_dir, directory=True)
    _private(report_dir, directory=True)
    raw_backup_dir = Path(raw_backup_dir)
    if raw_backup_dir.name != 'nand-backup':
        raise ReleaseError('Raw backup directory must end with nand-backup')
    pre = backend.preflight()
    if not isinstance(backend, SSHBackend):
        # Host tests must use an explicit verified proof object, never a JSON flag.
        binding = verify_caller_raw_backup(raw_backup_dir, backend)
    else:
        import nand_backup
        # CLI stdout is a single JSON response; legacy backup progress belongs on stderr.
        with redirect_stdout(sys.stderr):
            nand_backup.backup_all(backend.ssh_argv, backend.env, raw_backup_dir.parent, bundled_layout(), mirror, risk=risk)
        binding = verify_caller_raw_backup(raw_backup_dir, backend)
    if any(binding[k] != pre[k] for k in ('mac_sha256','oeminfo_sha256')):
        raise ReleaseError('Backup identity changed during the capture')
    journal = _load_journal(report_dir)
    if journal:
        if any(journal['binding'][k] != binding[k] for k in ('mac_sha256','oeminfo_sha256')):
            raise ReleaseError('Report directory belongs to another device')
        _load_snapshot(report_dir, journal)
        return {'job': journal['job'], 'phase': journal['phase'], 'raw_backup_dir': str(raw_backup_dir), 'already_backed_up': True}
    job = _new_job(RELEASE_ID)
    journal = {'job': job, 'release_id': RELEASE_ID, 'phase': 'preflight', 'binding': binding, 'original_prepared': bool(pre.get('prepared_layout', False))}
    _save_journal(report_dir, journal)
    directory, _ = _snapshot_roots(backend, report_dir, job, binding)
    journal['snapshot_index_sha256'] = _sha256((directory / 'index.json').read_bytes())
    journal['phase'] = 'snapshotted'
    _save_journal(report_dir, journal)
    _load_snapshot(report_dir, journal)
    return {'job': job, 'phase': 'snapshotted', 'raw_backup_dir': str(raw_backup_dir), 'device': binding}
