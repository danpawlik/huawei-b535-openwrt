#!/usr/bin/env python3
"""r3: adapt the r2 native file-release engine to the single-image launch chain.

engine.orig/ (r2, unchanged) -> engine/ by asserted replacements, so every change is visible here.
usage: mk-engine.py <new root squashfs sha256> <approved r3 bootstrap.sh sha256>
"""
import re
import shutil
import sys
from pathlib import Path

W = Path(__file__).resolve().parent
ROOT_SHA, BOOT_SHA = sys.argv[1], sys.argv[2]
assert re.fullmatch('[0-9a-f]{64}', ROOT_SHA) and re.fullmatch('[0-9a-f]{64}', BOOT_SHA)
shutil.rmtree(W / 'engine', ignore_errors=True)
shutil.copytree(W / 'engine.orig', W / 'engine')
C = W / 'engine/core'


def patch(name, pairs):
    p = C / name if not name.startswith('../') else W / 'engine' / name[3:]
    s = p.read_text()
    for a, b in pairs:
        assert s.count(a) == 1, (name, a[:70])
        s = s.replace(a, b)
    p.write_text(s)


patch('native_file_release.py', [
    ("RELEASE_ID = 'own414-20261111'", "RELEASE_ID = 'own414-20261209-r4'"),
    # New layout: the stock hook launches one verified image. Legacy roots are kept
    # managed (snapshotted + restorable) but r3 retires them: moved aside, then removed
    # after a verified activation (the PC snapshot keeps them).
    ("""MANAGED_ROOTS = (
    '/system/custom',
    '/system/etc/autorun.sh',
    '/system/etc/passwd',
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
    '/app/webroot/openwrt-root.squashfs',
})""",
     """MANAGED_ROOTS = (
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
)"""),
    ("PREPARED_ROOT_HASHES = {'bf1d0d5be2642397f27178d7c18c99352904e2a16fdc26195c4f42ab522d6de6', '5e8fe7c13b708bd37187a965012e6e742f553fad6ff56f7d95463e5ca03a334d'}",
     "PREPARED_ROOT_HASHES = {'bf1d0d5be2642397f27178d7c18c99352904e2a16fdc26195c4f42ab522d6de6', '5e8fe7c13b708bd37187a965012e6e742f553fad6ff56f7d95463e5ca03a334d', '3d458625e608ac4c2e8012f07f9f3ee2bf02e8f87c90f5b1780eb4ab62f0775f', '6b6aa39712b9c0922510df3df67c41f737fe51687c367b92a547389d179f67b1', '%s'}" % ROOT_SHA),
    # publish order: retired roots are always part of the plan (even with no payload)
    ("""        if logical in (AUTOSTART, ACTIVATION, PASSWD):
            continue
        if _covers(logicals, logical):
            roots.append(logical)""",
     """        if logical in (AUTOSTART, ACTIVATION, PASSWD):
            continue
        if _covers(logicals, logical) or logical in RETIRED_ROOTS:
            roots.append(logical)"""),
    # staging: nothing to stage for a retired root
    ("""            if factory_mode and logical == '/app/webroot/openwrt-root.squashfs':
                continue
            subset = _subset(nodes, logical)

            def build(""",
     """            if factory_mode and logical == '/app/webroot/openwrt-root.squashfs':
                continue
            if logical in RETIRED_ROOTS:
                continue
            subset = _subset(nodes, logical)

            def build("""),
    # activation of a retired root = move the current tree aside into this job's old dir
    ("""def _activate_one(backend, job, logical, nodes, original_present):
    mount = _mount_for(logical)""",
     """def _retire_one(backend, job, logical):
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
    mount = _mount_for(logical)"""),
    # final readback: retired roots must be absent
    ("""    for logical in _publish_order(set(nodes), PASSWD in nodes):
        _verify_tree(backend, device_path(logical), logical, _subset(nodes, logical))""",
     """    for logical in _publish_order(set(nodes), PASSWD in nodes):
        if logical in RETIRED_ROOTS:
            if backend.stat(device_path(logical)) is not None:
                raise ReleaseError('Retired root reappeared: ' + logical)
            continue
        _verify_tree(backend, device_path(logical), logical, _subset(nodes, logical))"""),
    # r3: the published autostart dir carries no 'enabled'. The launch is allowed only by a
    # separate last step after the full readback commit; the same idempotent finish (enable +
    # remove every stage/old copy, PC snapshot keeps them) runs on first pass and on resume.
    ("""    _checkpoint(backend, report_dir, journal)
    _cleanup_online_originals(backend, report_dir, raw_backup_dir, journal, nodes)
    if journal.get('factory'):
        from native_factory import Transaction
        Transaction(backend, report_dir, raw_backup_dir, journal).cleanup_source()
    for logical in journal['roots']:
        path = _stage_root(_mount_for(logical), job) + '/' + posixpath.basename(logical)
        if backend.stat(path) is not None:
            backend.remove_staging(path, job)
    _sync(backend)
    return {'job': job, 'phase': 'activated', 'published': journal['roots'], 'binding': binding}""",
     """    _checkpoint(backend, report_dir, journal)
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
    _sync(backend)"""),
    ("""    if journal and journal.get('phase') == 'activated':
        _require_autostart_guard_absent(backend)
        _cleanup_online_originals(backend, report_dir, raw_backup_dir, journal, nodes)
        if journal.get('factory'):
            from native_factory import Transaction
            Transaction(backend, report_dir, raw_backup_dir, journal).cleanup_source()
        _require_autostart_guard_absent(backend)""",
     """    if journal and journal.get('phase') == 'activated':
        _finish_activated(backend, report_dir, raw_backup_dir, journal, nodes)
        _require_autostart_guard_absent(backend)"""),
    # the guard is only needed while something can launch: no 'enabled', nothing to block
    # (also keeps a resumed run from writing into the already published, enable-less dir)
    ("""    if info['type'] != 'dir':
        raise ReleaseError('Existing autostart path is not a directory')
    guard = device + '/' + GUARD_NAME""",
     """    if info['type'] != 'dir':
        raise ReleaseError('Existing autostart path is not a directory')
    if backend.stat(device + '/enabled') is None:
        return False
    guard = device + '/' + GUARD_NAME"""),
    # restore: stock autorun back first, the autostart flags last
    ("""    order = [root for root in MANAGED_ROOTS if root not in (AUTOSTART, ACTIVATION)] + [AUTOSTART, ACTIVATION]
    for logical in order:
        if logical == '/app/webroot/openwrt-root.squashfs' and not restore_webui_file:""",
     """    order = [root for root in MANAGED_ROOTS if root not in (AUTOSTART, ACTIVATION)] + [ACTIVATION, AUTOSTART]
    for logical in order:
        if logical == '/app/webroot/openwrt-root.squashfs' and not restore_webui_file:"""),
    # resume: a stage left half-written by a lost ACK is rebuilt, never reused as-is
    ("""    staged = stage_parent + '/' + leaf
    if backend.stat(staged) is not None:
        return staged
    node_builder(backend, staged)
    return staged""",
     """    staged = stage_parent + '/' + leaf
    if backend.stat(staged) is not None:
        backend.remove_staging(staged, job)
    node_builder(backend, staged)
    return staged"""),
    # activation ACK lost after the old autorun.sh was moved aside but before the new one
    # landed: dest absent + stage present is resumable, not a restore case
    ("""            elif info and info.get('sha256') != want and backend.stat(staged) is not None:""",
     """            elif (info is None or info.get('sha256') != want) and backend.stat(staged) is not None:"""),
    # after verified activation also drop the replaced root image from the WebUI concat
    # (6.6 MB; two images do not fit the 13 MB area on the next upgrade). PC snapshot keeps it.
    ("""    path = _old_root('/online', journal['job'])
    info = backend.stat(path)
    if info is not None:
        if info.get('type') != 'dir':
            raise ReleaseError('Original ONLINE rollback root is not a directory')
        backend.remove_staging(path, journal['job'])
        _sync(backend)""",
     """    mounts = ['/online']
    if not journal.get('factory'):
        mounts.append(CONCAT_MOUNT)
    for mount in mounts:
        path = _old_root(mount, journal['job'])
        info = backend.stat(path)
        if info is not None:
            if info.get('type') != 'dir':
                raise ReleaseError('Original rollback root is not a directory: ' + mount)
            backend.remove_staging(path, journal['job'])
            _sync(backend)"""),
])

# Live operations from Linux (this PC): same pinned addresses, sshpass/ssh from the system.
patch('native_runtime.py', [
    ("    if os.name!='nt': raise RuntimeError('Live operations require Windows; offline check is portable')",
     "    if os.name!='nt': return _check_lan_linux(host,source)"),
])
(C / 'native_runtime.py').write_text((C / 'native_runtime.py').read_text() + '''

def _check_lan_linux(host, source):
    """The route to the router must leave through the interface that owns the pinned source address."""
    out = subprocess.run(['ip', '-4', '-o', 'route', 'get', host, 'from', source], capture_output=True, text=True, timeout=10)
    if out.returncode != 0 or ' dev ' not in out.stdout or ' via ' in out.stdout:
        raise RuntimeError('Pinned maintenance route is not direct through %s' % source)
    dev = out.stdout.split(' dev ', 1)[1].split()[0]
    addrs = subprocess.run(['ip', '-4', '-o', 'addr', 'show', 'dev', dev], capture_output=True, text=True, timeout=10).stdout
    if (' %s/' % source) not in addrs:
        raise RuntimeError('Pinned source address is not on the route interface')
    return True
''')
patch('native_file_cli.py', [
    ("""    if os.name != 'nt':
        raise engine.ReleaseError('Live apply requires Windows; this host can validate and preview only')
""", ""),
])
patch('native_usb_entry.py', [
    ("""    if os.name != 'nt' and runtime is not None and runner is None:
        raise UsbError('RAM boot requires Windows; --check stays portable')
""", ""),
    # Owner guard for the single-image chain: an enabled launch is acceptable only when the
    # stock hook is the reviewed r3 bootstrap (it skips the launch while /owner exists).
    ("""A=/online/b535-own414-autostart
if [ -f "$A/enabled" ] && [ ! -f "$A/disabled" ]; then
 [ -f "$A/autostart.sh" ] && [ ! -L "$A/autostart.sh" ] || { echo UNGUARDED_AUTONOMOUS_BOOT; exit 42; }
 case "$(/run/b535-usb-sha "$A/autostart.sh")" in
  %s) ;;
  *) echo UNGUARDED_AUTONOMOUS_BOOT; exit 42;;
 esac
fi
echo OWNER_RAM_VERIFIED
\"\"\" % "|".join(APPROVED_OWNER_GUARD_SHA256S)""",
     """A=/online/b535-own414-autostart
B=/system/custom/bootstrap.sh
if [ -f "$A/enabled" ] && [ ! -e "$A/disabled" ] && [ ! -L "$A/disabled" ]; then
 if [ -e "$B" ] || [ -L "$B" ]; then
  [ -f "$B" ] && [ ! -L "$B" ] || { echo UNGUARDED_AUTONOMOUS_BOOT; exit 42; }
  case "$(/run/b535-usb-sha "$B")" in
   %s) ;;
   *) echo UNGUARDED_AUTONOMOUS_BOOT; exit 42;;
  esac
 else
  [ -f "$A/autostart.sh" ] && [ ! -L "$A/autostart.sh" ] || { echo UNGUARDED_AUTONOMOUS_BOOT; exit 42; }
  case "$(/run/b535-usb-sha "$A/autostart.sh")" in
   %s) ;;
   *) echo UNGUARDED_AUTONOMOUS_BOOT; exit 42;;
  esac
 fi
fi
echo OWNER_RAM_VERIFIED
\"\"\" % ("|".join(APPROVED_BOOTSTRAP_SHA256S), "|".join(APPROVED_OWNER_GUARD_SHA256S))"""),
    ("""class UsbError(RuntimeError):""",
     """# r3 stock hook (system/custom/bootstrap.sh) that refuses to launch while /owner exists.
APPROVED_BOOTSTRAP_SHA256S = ('%s',)


class UsbError(RuntimeError):""" % BOOT_SHA),
])
patch('../firmware_package.py', [
    ("ROOTS=('/system/custom','/system/etc/autorun.sh','/system/etc/passwd','/online/forkop-state',",
     "ROOTS=('/system/custom','/system/etc/autorun.sh','/system/etc/passwd','/online/hash-files-arm','/online/b535-launch.tar.gz','/online/b535-launch.sha','/online/forkop-state',"),
    ("DIRECTORIES=frozenset(ROOTS)-{'/system/etc/autorun.sh','/system/etc/passwd','/app/webroot/openwrt-root.squashfs'}",
     "DIRECTORIES=frozenset(ROOTS)-{'/system/etc/autorun.sh','/system/etc/passwd','/online/hash-files-arm','/online/b535-launch.tar.gz','/online/b535-launch.sha','/app/webroot/openwrt-root.squashfs'}"),
])
patch('nand_backup.py', [
    ("for item in /system/custom /online/forkop-state /app/b535-openwrt /app/webroot/b535-openwrt; do",
     "for item in /system/custom /online/forkop-state /online/b535-launch.sha /online/b535-own414-autostart /app/b535-openwrt /app/webroot/b535-openwrt; do"),
])

# ---- risk mode: minimal backup (only what the installer erases or binds to) ----
RISK = (8, 25)  # oeminfo = device identity anchor, webui = the only raw-erased partition
patch('backup_validation.py', [
    ("FORMAT='B535-232a-SP12-readonly-partition-backup-v1'",
     "FORMAT='B535-232a-SP12-readonly-partition-backup-v1'\n"
     "# r3 risk mode: owner chose to skip the full 256MiB backup; only the partitions the installer\n"
     "# erases (webui) or binds to (oeminfo) are kept. Never accepted for raw restore of other partitions.\n"
     "RISK_FORMAT='B535-232a-SP12-risk-minimal-backup-v1'\nRISK_PARTS=%r" % (RISK,)),
    (""" if not isinstance(report,dict) or report.get('format')!=FORMAT or report.get('complete') is not True or type(report.get('bytes_saved')) is not int or report['bytes_saved']!=NAND_BYTES:
  raise RuntimeError('Selected backup is incomplete or unsupported')
 rows=report.get('partitions')""",
     """ if isinstance(report,dict) and report.get('format')==RISK_FORMAT:
  return _validate_risk(report,layout,restore)
 if not isinstance(report,dict) or report.get('format')!=FORMAT or report.get('complete') is not True or type(report.get('bytes_saved')) is not int or report['bytes_saved']!=NAND_BYTES:
  raise RuntimeError('Selected backup is incomplete or unsupported')
 rows=report.get('partitions')"""),
    ("""def verify_manifest_files(report,base,layout,restore=False):""",
     """def _validate_risk(report,layout,restore):
 if restore:raise RuntimeError('Risk-mode minimal backup cannot drive a full raw NAND restore')
 layout=validate_layout(layout)
 rows=report.get('partitions')
 if report.get('complete') is not True or not isinstance(rows,list) or sorted(r.get('index') for r in rows if isinstance(r,dict))!=sorted(RISK_PARTS) or len(rows)!=len(RISK_PARTS):
  raise RuntimeError('Risk-mode backup must contain exactly the oeminfo and webui partitions')
 rows=sorted(rows,key=lambda r:r['index'])
 for row in rows:
  wanted=layout[row['index']]
  if any(type(row.get(k)) is not type(wanted[k]) or row[k]!=wanted[k] for k in ['index','name','offset','size']) or type(row.get('failed_delta')) is not int or row['failed_delta']!=0:
   raise RuntimeError('Backup layout/ECC metadata rejected for partition '+str(wanted['index']))
  if row.get('file')!='mtd%02d-%s.bin'%(wanted['index'],wanted['name']):raise RuntimeError('Unexpected backup partition filename')
 if report.get('bytes_saved')!=sum(r['size'] for r in rows):raise RuntimeError('Risk-mode backup size mismatch')
 snapshot=report.get('files_snapshot')
 if not isinstance(snapshot,dict) or snapshot.get('file')!=SNAPSHOT:
  raise RuntimeError('Backup lacks the required original file snapshot')
 return rows

def verify_manifest_files(report,base,layout,restore=False):"""),
    (""" for row in rows:verify_entry(row,base,'mtd%02d-%s.bin'%(row['index'],row['name']))""",
     """ for row in rows:verify_entry(row,base,'mtd%02d-%s.bin'%(row['index'],row['name']))
 if report.get('format')==RISK_FORMAT:return rows"""),
])
patch('nand_backup.py', [
    ("from backup_validation import digest,validate_layout,verify_manifest_files,expected_file,MANIFEST,_plain_path",
     "from backup_validation import digest,validate_layout,verify_manifest_files,expected_file,MANIFEST,_plain_path,RISK_FORMAT,RISK_PARTS"),
    ("def backup_all(ssh,env,directory,layout,mirror=None):", "def backup_all(ssh,env,directory,layout,mirror=None,risk=False):"),
    (""" for base in [directory]+([mirror] if mirror else []):
  if shutil.disk_usage(base).free<268435456+64*1024*1024:raise RuntimeError('At least 320MiB free required at each NAND backup destination')""",
     """ need=sum(layout[i]['size'] for i in RISK_PARTS) if risk else 268435456
 for base in [directory]+([mirror] if mirror else []):
  if shutil.disk_usage(base).free<need+64*1024*1024:raise RuntimeError('Not enough free space at the NAND backup destination')"""),
    (""" save(report)
 # OEMINFO first, then boot/NV and every remaining partition. Never write to a device.
 ordered=[layout[8]]+[x for x in layout if x['index']!=8]""",
     """ if risk:
  report.update(format=RISK_FORMAT,bytes_expected=need,risk_mode='owner skipped the full NAND backup; only oeminfo+webui kept')
 save(report)
 # OEMINFO first, then boot/NV and every remaining partition. Never write to a device.
 ordered=[layout[8]]+[x for x in layout if x['index']!=8 and (not risk or x['index'] in RISK_PARTS)]"""),
    (""" print('NAND BACKUP VERIFIED: 29 partitions, 256MiB, host/device SHA256 match'""",
     """ if risk:
  print('RISK MODE: minimal backup verified (oeminfo+webui only); other partitions NOT backed up',flush=True)
  return report
 print('NAND BACKUP VERIFIED: 29 partitions, 256MiB, host/device SHA256 match'"""),
])
patch('native_file_release.py', [
    ("def backup_release(backend, report_dir, raw_backup_dir, mirror=None):",
     "def backup_release(backend, report_dir, raw_backup_dir, mirror=None, risk=False):"),
    ("            nand_backup.backup_all(backend.ssh_argv, backend.env, raw_backup_dir.parent, bundled_layout(), mirror)",
     "            nand_backup.backup_all(backend.ssh_argv, backend.env, raw_backup_dir.parent, bundled_layout(), mirror, risk=risk)"),
])
patch('native_file_cli.py', [
    ("    parser.add_argument('--apply', action='store_true', help='Talk to the pinned maintenance SSH target')",
     "    parser.add_argument('--apply', action='store_true', help='Talk to the pinned maintenance SSH target')\n"
     "    parser.add_argument('--risk-minimal-backup', action='store_true', help='RISK: skip the full NAND backup; keep only oeminfo+webui')"),
    ("        result = engine.backup_release(backend, args.report_dir, args.raw_backup_dir, mirror=args.backup_mirror_dir)",
     "        result = engine.backup_release(backend, args.report_dir, args.raw_backup_dir, mirror=args.backup_mirror_dir, risk=args.risk_minimal_backup)"),
])
# The NAND stock hook runs its own rescue dropbear (:2222, its own host key) during the RAM session.
# A port that presents another key is skipped; only the port with the pinned RAM key is ever used.
patch('native_usb_entry.py', [
    ("""                if 'Host key verification failed' in str(exc) or 'REMOTE HOST IDENTIFICATION HAS CHANGED' in str(exc):
                    raise UsbError('Pinned RAM host key was rejected') from exc
                continue""",
     """                continue"""),
])
# /sys/class/mtd also lists the read-only char nodes mtdNro (no 'name'); skip them in the webui search
patch('native_usb_entry.py', [
    ("""    lines.append('  n=${d##*/mtd}')""",
     """    lines.append('  case "$d" in *ro) continue;; esac')
    lines.append('  n=${d##*/mtd}')"""),
])
# This pinned musl loader shifts argv (argv[0] = first argument), so 'busybox --list' cannot work;
# probe every required applet directly instead (same invocation form the engine uses everywhere).
patch('native_file_release.py', [
    ("""        result = self._invoke(command + ' --list', timeout=30)
        required = {'uname','sha256sum','tar','mv','mount','umount','mknod','awk','df','cat','chmod','mkdir','ln','readlink','rm','sync','id','sed','ls'}
        if result.returncode or not required.issubset(set(result.stdout.decode().split())):""",
     """        required = ('uname','sha256sum','tar','mv','mount','umount','mknod','awk','df','cat','chmod','mkdir','ln','readlink','rm','sync','id','sed','ls')
        probe = 'for a in %s; do o=$(%s "$a" --help 2>&1); case "$o" in *"applet not found"*) echo "MISSING $a";; esac; done; echo APPLETS_PROBED' % (' '.join(required), command)
        result = self._invoke(probe, timeout=60)
        out = result.stdout.decode(errors='replace')
        if result.returncode or 'APPLETS_PROBED' not in out or 'MISSING' in out:"""),
])
patch('native_file_release.py', [
    ("""  [ -d "$d" ] || continue
  name=$(cat "$d/name")""",
     """  [ -d "$d" ] || continue
  case "${d##*/mtd}" in *[!0-9]*) continue;; esac
  name=$(cat "$d/name")"""),
])
# r3 -> r3 update: the webui concat (13 MiB) cannot hold two 6.6 MiB roots. When (and only when)
# space is short, replace the root in place: after the autostart guard is in force, and only if
# the live root byte-matches the private PC snapshot, remove it and stage/publish the new one.
# Restore does the same in reverse (the release root is reproducible from the release package).
patch('native_file_release.py', [
    ("""        if logical_root(path) != path and path != PASSWD:""",
     """        if path == device_path(ROOT_SQUASHFS):
            pass
        elif logical_root(path) != path and path != PASSWD:"""),
    ("""def _ensure_guard(backend, job: str):""",
     """ROOT_SQUASHFS = '/app/webroot/openwrt-root.squashfs'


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


def _ensure_guard(backend, job: str):"""),
    ("""        if free < required:
            raise ReleaseError('Not enough free bytes on ' + mount)
    backend.prepare_writes(include_webui=not factory_mode)""",
     """        if free < required and mount == CONCAT_MOUNT and not factory_mode:
            if journal.get('inplace_root') or _inplace_root_ok(backend, nodes, snapshot_nodes, free, required):
                journal['inplace_root'] = True
                _save_journal(report_dir, journal)
                continue
        if free < required:
            raise ReleaseError('Not enough free bytes on ' + mount)
    backend.prepare_writes(include_webui=not factory_mode)"""),
    ("""            if logical in RETIRED_ROOTS:
                continue
            subset = _subset(nodes, logical)

            def build(backend, dest, logical=logical, subset=subset):""",
     """            if logical in RETIRED_ROOTS:
                continue
            if logical == ROOT_SQUASHFS and journal.get('inplace_root'):
                continue
            subset = _subset(nodes, logical)

            def build(backend, dest, logical=logical, subset=subset):"""),
    ("""        subset = _subset(nodes, logical)
        present = snap_index['roots'][logical]['present']
        try:
            _activate_one(backend, job, logical, subset, present)""",
     """        subset = _subset(nodes, logical)
        present = snap_index['roots'][logical]['present']
        try:
            if logical == ROOT_SQUASHFS and journal.get('inplace_root'):
                _inplace_replace_root(backend, job, subset, snapshot_nodes.get(ROOT_SQUASHFS))
            _activate_one(backend, job, logical, subset, present)"""),
    ("""    for mount, count in needed.items():
        if backend.free_bytes(mount) < count + FREE_MARGIN:
            raise ReleaseError('Insufficient space for checked restore staging on ' + mount)""",
     """    for mount, count in needed.items():
        free = backend.free_bytes(mount)
        if free < count + FREE_MARGIN and mount == CONCAT_MOUNT and not journal.get('factory'):
            cur = backend.stat(device_path(ROOT_SQUASHFS))
            if journal.get('inplace_restore') or (cur and cur.get('type') == 'file' and free + int(cur.get('size') or 0) >= count + FREE_MARGIN):
                journal['inplace_restore'] = True
                _save_journal(report_dir, journal)
                continue
        if free < count + FREE_MARGIN:
            raise ReleaseError('Insufficient space for checked restore staging on ' + mount)"""),
    ("""        if logical == '/app/webroot/openwrt-root.squashfs' and not restore_webui_file:
            continue
        _restore_node(backend, device_path(logical), nodes[logical], job)""",
     """        if logical == '/app/webroot/openwrt-root.squashfs' and not restore_webui_file:
            continue
        if logical == ROOT_SQUASHFS and journal.get('inplace_restore'):
            dest = device_path(logical)
            if backend.stat(dest) is not None and not _node_equal(_walk_remote(backend, dest), nodes[logical]):
                backend.remove_managed(dest)
                _sync(backend)
        _restore_node(backend, device_path(logical), nodes[logical], job)"""),
])
# ROM upload without a vendor COM driver: if no Huawei COM port exists but the ROM device is
# reachable through libusb (WinUSB on Windows, usbfs on Linux), use one bulk transfer per packet.
patch('native_usb.py', [
    ("""def rom_ports():
    from serial.tools.list_ports import comports
    return [p.device for p in comports() if p.vid == 0x12d1 and p.pid == 0x1443]""",
     """LIBUSB_ROM = 'usb:12d1:1443'


def rom_ports():
    try:
        from serial.tools.list_ports import comports
        ports = [p.device for p in comports() if p.vid == 0x12d1 and p.pid == 0x1443]
    except Exception:
        ports = []
    if ports:
        return ports
    try:
        found = devices('1443')
    except Exception:
        found = []
    return [LIBUSB_ROM] if len(found) == 1 else []


def _upload_libusb(blocks):
    import usb.core, usb.util
    found = devices('1443')
    if len(found) != 1: raise RuntimeError('Expected exactly one Huawei ROM device 12d1:1443')
    dev = found[0]
    try:
        if dev.is_kernel_driver_active(0): dev.detach_kernel_driver(0)
    except (NotImplementedError, usb.core.USBError):
        pass
    usb.util.claim_interface(dev, 0)
    try:
        def rx(timeout=3000):
            try: return bytes(dev.read(0x81, 1024, timeout=timeout))
            except usb.core.USBTimeoutError: return b''
        def send(payload):
            wire = packet(payload)
            if dev.write(0x01, wire, timeout=5000) != len(wire): raise RuntimeError('Incomplete ROM write')
            r = rx()
            if r[:1] != b'\\xaa': raise RuntimeError('ROM rejected command: ' + r.hex())
        dev.write(0x01, b'A', timeout=5000)
        if rx()[:1] != b'\\x55': raise RuntimeError('Port is not in USB Boot mode')
        for value in ('fe00ff010000000490004ad8', 'da01fe01000000'):
            send(bytes.fromhex(value))
        for block in blocks:
            data = bytes.fromhex(block['data']); size = len(data)
            send(b'\\xfe\\x00\\xff' + bytes([block['mode']]) + struct.pack('>II', size, block['address']))
            count = 1
            started = time.monotonic()
            for offset in range(0, size, 1024):
                seq = count & 255
                try:
                    send(bytes([0xda, seq, seq ^ 255]) + data[offset:offset + 1024])
                except Exception as exc:
                    raise RuntimeError('ROM component %d (%d bytes): packet %d of %d failed after %.2f s: %r' % (
                        blocks.index(block) + 1, size, count, (size + 1023) // 1024, time.monotonic() - started, exc)) from exc
                count += 1
            seq = count & 255; send(bytes([0xed, seq, seq ^ 255]))
            print('ROM component uploaded: ' + str(size) + ' bytes', flush=True)
    finally:
        usb.util.dispose_resources(dev)"""),
    ("""    blocks = json.loads(pathlib.Path(blocks_path).read_text())
    with serial.Serial(""",
     """    blocks = json.loads(pathlib.Path(blocks_path).read_text())
    if port == LIBUSB_ROM:
        return _upload_libusb(blocks)
    with serial.Serial("""),
    ("""def upload(port, blocks_path):
    import serial""",
     """def upload(port, blocks_path):
    if port != LIBUSB_ROM:
        import serial"""),
])
# Linux installer: skip the vendor serial path (the option tty driver mangles ROM
# framing) and always use libusb; detach a bound kernel driver before RAM fastboot.
patch('native_usb.py', [
    ("import binascii, json, pathlib, struct, time", "import binascii, json, os, pathlib, struct, time"),
    ("""def rom_ports():
    try:
        from serial.tools.list_ports import comports
        ports = [p.device for p in comports() if p.vid == 0x12d1 and p.pid == 0x1443]
    except Exception:
        ports = []
    if ports:
        return ports""",
     """def rom_ports():
    ports = []
    if os.name == 'nt':
        try:
            from serial.tools.list_ports import comports
            ports = [p.device for p in comports() if p.vid == 0x12d1 and p.pid == 0x1443]
        except Exception:
            ports = []
    if ports:
        return ports"""),
    ("""    import usb.util
    image=pathlib.Path(image_path).read_bytes()""",
     """    import usb.core, usb.util
    image=pathlib.Path(image_path).read_bytes()"""),
    ("""    try:
        usb.util.claim_interface(dev,0)""",
     """    try:
        try:
            if dev.is_kernel_driver_active(0): dev.detach_kernel_driver(0)
        except (NotImplementedError, usb.core.USBError):
            pass
        usb.util.claim_interface(dev,0)"""),
])
# Linux installer: backend_bridge allows non-Windows hosts now that native_runtime,
# native_usb and operation_lock have Linux paths.
patch('../backend_bridge.py', [
    ("if not safety.reviewed() or not safety.approvals().get('allow_readonly') or os.name!='nt':return {'ok':False,'blocked':True}",
     "if not safety.reviewed() or not safety.approvals().get('allow_readonly'):return {'ok':False,'blocked':True}"),
    ("if not safety.reviewed() or os.name!='nt' or not safety.approvals().get('allow_readonly'):return {'ok':False,'blocked':True}",
     "if not safety.reviewed() or not safety.approvals().get('allow_readonly'):return {'ok':False,'blocked':True}"),
    ("import ast,json,os,subprocess,sys,threading", "import ast,json,subprocess,sys,threading"),
])
# Huawei RAM fastboot loader (ROM component 2) reports odd string-descriptor lengths
# (21/19 bytes of UTF-16). Windows re-enumerates on them and fails start (code 10,
# 0xC000000E) with every driver. Fix only the two length immediates: 21->20, 19->18.
import hashlib as _h
import json
_ua = C / 'usb-assets'
_comp = json.loads((_ua / 'rom-components.json').read_text())
_d = bytearray.fromhex(_comp[1]['data'])
for _off, _old, _new in ((0x237a8, 0xe3a03015, 0xe3a03014), (0x237b0, 0xe3a03013, 0xe3a03012)):
    _cur = int.from_bytes(_d[_off:_off + 4], 'little')
    assert _cur in (_old, _new), hex(_off)
    _d[_off:_off + 4] = _new.to_bytes(4, 'little')
_comp[1]['data'] = _d.hex()
_raw = json.dumps(_comp).encode()
(_ua / 'rom-components.json').write_bytes(_raw)
_spec = json.loads((_ua / 'usb-assets.json').read_text())
_spec['rom_components']['sha256'] = _h.sha256(_raw).hexdigest()
(_ua / 'usb-assets.json').write_text(json.dumps(_spec, indent=1, sort_keys=True) + '\n')
# The router's Ethernet is down while it sits in USB-boot, and Windows drops the
# 192.168.8.0/24 route of a disconnected adapter, so a LAN check before USB could never
# pass there. Do the USB stage first, then wait for the dedicated LAN (RAM-only state;
# a timeout leaves the router in RAM with flash untouched).
patch('native_usb_entry.py', [
    ("""    runtime = runtime or WindowsRuntime()
    runtime.check_lan(host, source)
    report_dir = Path(report_dir)""",
     """    runtime = runtime or WindowsRuntime()
    report_dir = Path(report_dir)"""),
    ("""    with (report_dir / 'ram-boot.log').open('wb') as log:
        runtime.usb_boot(root / spec['ram_image']['path'], log)
""",
     """    with (report_dir / 'ram-boot.log').open('wb') as log:
        runtime.usb_boot(root / spec['ram_image']['path'], log)
    print('RAM image sent; waiting for Ethernet 192.168.8.100 to the router', file=sys.stderr, flush=True)
    lan_deadline = time.time() + 180
    while True:
        try:
            runtime.check_lan(host, source)
            break
        except Exception as exc:
            if time.time() > lan_deadline:
                raise UsbError('Router is in RAM, but no dedicated Ethernet 192.168.8.100 link to it: ' + str(exc)) from exc
            time.sleep(1)
"""),
])
# Resume from RAM fastboot: if the loader is already running (12d1:36dd present, no ROM port),
# skip the ROM stage and the BOOT-release wait; fastboot is RAM-only.
patch('native_usb_entry.py', [
    ("""    ports = list(runtime.rom_ports())
    if len(ports) != 1:
        raise UsbError('Need exactly one Huawei ROM port')""",
     """    ports = list(runtime.rom_ports())
    fastboot_ready = not ports and runtime.usb_present('36dd')
    if len(ports) != 1 and not fastboot_ready:
        raise UsbError('Router is neither in USB-boot (ROM 12d1:1443) nor in RAM fastboot (12d1:36dd)')"""),
    ("""    if boot_release_file:
        release = Path(boot_release_file)
        _wait(release.is_file, 180, 'BOOT contact release file')""",
     """    if fastboot_ready:
        print('RAM fastboot already running; ROM stage skipped', file=sys.stderr, flush=True)
    elif boot_release_file:
        release = Path(boot_release_file)
        _wait(release.is_file, 180, 'BOOT contact release file')"""),
    ("""    with (report_dir / 'usb-loader.log').open('wb') as log:
        runtime.usb_upload(ports[0], root / spec['rom_components']['path'], log)""",
     """    if not fastboot_ready:
        with (report_dir / 'usb-loader.log').open('wb') as log:
            runtime.usb_upload(ports[0], root / spec['rom_components']['path'], log)"""),
])
print('engine patched')
