"""Fresh USB RAM maintenance entry for the native file installer.

Offline --check verifies pinned asset bytes on this host.
--boot-ram is an explicit Windows/Linux host operation. It uploads the existing approved
loader and RAM image, checks /owner plus the original 29-part map, and prepares
read-only views. It does not publish firmware, reboot, or mutate NAND.
"""
import argparse
import hashlib
import json
import os
import shlex
import sys
import time
from pathlib import Path

HOST = '192.168.8.1'
SOURCE = '192.168.8.100'
PORTS = (2223, 2222)
READER_REMOTE = '/run/b535-read-nand'
HASH_REMOTE = '/run/b535-usb-sha'
KERNEL = '4.14.280+'
APPROVED_OWNER_GUARD_SHA256 = '0ef573f091edda8df0c06359bc5352146a3c5f76b3358fd737368ac6a3b835da'
# Exact reviewed owner-RAM guard versions only; marker text alone is insufficient.
APPROVED_OWNER_GUARD_SHA256S = (
    APPROVED_OWNER_GUARD_SHA256,
    'dd31ddfc79987eb1505533bc02e616e7de7c6314bf8791f213fdf9e92efe52d2',
)


# r3 stock hook (system/custom/bootstrap.sh) that refuses to launch while /owner exists.
APPROVED_BOOTSTRAP_SHA256S = ('0c8a938c699d593de2ec175bd33cf11e8c58f05a1930c903a7534a30903f29c3',)


class UsbError(RuntimeError):
    pass


def owner_maintenance_guard_script():
    """Pure read-only early gate, before age wait, mounts or NAND writes."""
    return """set -eu
bb=/system/bin/busybox
[ -d /owner ]
if [ -e /online/b535-chainload-20261029/enabled ]; then
 echo UNGUARDED_AUTONOMOUS_BOOT; exit 42
fi
A=/online/b535-own414-autostart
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
""" % ("|".join(APPROVED_BOOTSTRAP_SHA256S), "|".join(APPROVED_OWNER_GUARD_SHA256S))


def asset_root() -> Path:
    return Path(__file__).resolve().parent / 'usb-assets'


def _sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def load_spec(root=None) -> dict:
    root = Path(root) if root else asset_root()
    path = root / 'usb-assets.json'
    if not path.is_file():
        raise UsbError('USB asset pin file is absent')
    return json.loads(path.read_text())


def check_assets(root=None) -> dict:
    """Hash every pinned file. No device and no network."""
    root = Path(root) if root else asset_root()
    spec = load_spec(root)
    pins = {}
    for name, row in spec.items():
        if not isinstance(row, dict) or 'path' not in row or 'sha256' not in row:
            continue
        blob = root / row['path']
        if not blob.is_file():
            raise UsbError('Pinned USB asset absent: ' + name)
        digest = _sha256(blob.read_bytes())
        if digest != row['sha256']:
            raise UsbError('Pinned USB asset checksum mismatch: ' + name)
        pins[name] = {'path': row['path'], 'sha256': digest}
    layout = json.loads((root / spec['nand_layout']['path']).read_text())
    if len(layout) != 29:
        raise UsbError('NAND layout is not the original 29-part map')
    names = [row['name'] for row in layout]
    if names[25] != 'webui' or names[26] != 'system' or names[18] != 'online':
        raise UsbError('NAND layout part names do not match the stock map')
    if 'b535-clean-payload.tar.gz' in {p.name for p in root.rglob('*')}:
        raise UsbError('Old payload archive must not ship in the USB bundle')
    return {'pins': pins, 'mtd_parts': 29, 'asset_root': str(root)}


def nand_reader_bytes(root=None) -> bytes:
    root = Path(root) if root else asset_root()
    spec = load_spec(root)
    blob = (root / spec['nand_reader']['path']).read_bytes()
    if _sha256(blob) != spec['nand_reader']['sha256']:
        raise UsbError('NAND reader pin mismatch')
    return blob


def stage_nand_reader(backend, root=None) -> str:
    """Copy the approved reader into RAM and require an exact readback."""
    blob = nand_reader_bytes(root)
    backend.write_file(READER_REMOTE, blob, 0o700)
    got = backend.read_bytes(READER_REMOTE)
    if got != blob:
        raise UsbError('NAND reader transport readback mismatch')
    return _sha256(blob)


def _host_key_token(text: str) -> str:
    for line in text.splitlines():
        line = line.strip()
        if not line or line.startswith('#'):
            continue
        parts = line.split()
        if len(parts) < 3:
            raise UsbError('Pinned RAM known-hosts line is incomplete')
        return parts[1] + ' ' + parts[2]
    raise UsbError('Pinned RAM known-hosts file is empty')


def known_hosts_text(spec_text: str, host: str) -> str:
    token = _host_key_token(spec_text)
    return ''.join('[%s]:%s %s\n' % (host, port, token) for port in PORTS)


def guard_script(spec: dict, layout: list) -> str:
    """Read-only identity, sysfs geometry, system bind, and webui mount."""
    lines = [
        'set -eu',
        'bb=/system/bin/busybox',
        'test -d /owner',
        'test "$($bb cat /proc/sys/kernel/osrelease)" = ' + shlex.quote(KERNEL),
    ]
    for index, row in spec['partitions'].items():
        lines.append('[ "$($bb cat /sys/class/mtd/mtd%s/name)" = %s ]' % (index, shlex.quote(row['name'])))
        lines.append('[ "$($bb cat /sys/class/mtd/mtd%s/offset)" = %s ]' % (index, shlex.quote(str(row['offset']))))
        lines.append('[ "$($bb cat /sys/class/mtd/mtd%s/size)" = %s ]' % (index, shlex.quote(str(row['capacity']))))
    lines += [
        '$bb mkdir -p /run/b535-usb-system /app /app/webroot',
        'if ! $bb grep -q " /run/b535-usb-system " /proc/mounts; then $bb mount -o bind /system /run/b535-usb-system; fi',
        '$bb mount -o remount,bind,ro /run/b535-usb-system',
        '$bb grep -q " /run/b535-usb-system jffs2 ro," /proc/mounts',
        'test -f /run/b535-usb-system/etc/passwd',
        'webui_index=',
    ]
    # Discover webui by the stock part name and the pinned geometry. Do not invent an alias.
    lines.append('for d in /sys/class/mtd/mtd[0-9]*; do')
    lines.append('  case "$d" in *ro) continue;; esac')
    lines.append('  n=${d##*/mtd}')
    lines.append('  name=$($bb cat "$d/name")')
    lines.append('  size=$($bb cat "$d/size")')
    lines.append('  if [ "$name" = webui ] && [ "$size" = %s ]; then webui_index=$n; fi' % spec['partitions']['25']['capacity'])
    lines.append('done')
    lines.append('[ -n "$webui_index" ]')
    lines.append('[ "$($bb cat /sys/class/mtd/mtd"$webui_index"/offset)" = %s ]' % spec['partitions']['25']['offset'])
    lines.append('if ! $bb grep -q " /app/webroot " /proc/mounts; then')
    lines.append('  $bb mount -t jffs2 -o ro /dev/block/mtdblock"$webui_index" /app/webroot')
    lines.append('fi')
    lines.append('$bb grep -q " /app/webroot jffs2 ro," /proc/mounts')
    lines.append('echo MTD_BEGIN')
    for row in layout:
        lines.append('echo %s $($bb cat /sys/class/mtd/mtd%s/name) $($bb cat /sys/class/mtd/mtd%s/size) $($bb cat /sys/class/mtd/mtd%s/offset)' % (
            row['index'], row['index'], row['index'], row['index']))
    lines.append('echo MTD_END')
    return '\n'.join(lines) + '\n'


def parse_mtd_proof(text: str, layout: list) -> int:
    chunk = text.split('MTD_BEGIN', 1)[-1].split('MTD_END', 1)[0]
    seen = {}
    for line in chunk.splitlines():
        bits = line.split()
        if len(bits) != 4:
            continue
        seen[int(bits[0])] = (bits[1], int(bits[2]), int(bits[3]))
    if len(seen) < 29:
        raise UsbError('RAM sysfs did not report the original 29 parts')
    for row in layout:
        got = seen.get(row['index'])
        if got != (row['name'], row['size'], row['offset']):
            raise UsbError('MTD %s does not match the stock map' % row['index'])
    for index, row in seen.items():
        if index > 28 and row[1] != 0:
            raise UsbError('Nonzero extra MTD is not part of the original map')
    return 29


def _redact(text: str, secret: str) -> str:
    if secret and secret in text:
        return text.replace(secret, '[redacted]')
    return text


def _run_ssh(argv, data, env, timeout, runner):
    if runner is None:
        import subprocess
        result = subprocess.run(argv, input=data, env=env, capture_output=True, timeout=timeout)
    else:
        result = runner(argv, data, env, timeout)
    if getattr(result, 'returncode', 1) != 0:
        detail = b''
        detail += getattr(result, 'stderr', b'') or b''
        detail += getattr(result, 'stdout', b'') or b''
        message = detail.decode(errors='replace')[-800:]
        raise UsbError(_redact(message or 'RAM SSH command failed', env.get('SSHPASS', '')))
    return getattr(result, 'stdout', b'') or b''


def ssh_argv(host, port, source, known_hosts: Path):
    if host != HOST or source != SOURCE or port not in PORTS:
        raise UsbError('RAM SSH target is not the pinned maintenance address')
    return [
        'sshpass', '-e', 'ssh',
        '-b', source,
        '-p', str(port),
        '-oStrictHostKeyChecking=yes',
        '-oUserKnownHostsFile=' + str(known_hosts),
        '-oPreferredAuthentications=password',
        '-oPubkeyAuthentication=no',
        '-oNumberOfPasswordPrompts=1',
        '-oConnectTimeout=12',
        '-oServerAliveInterval=5',
        '-oServerAliveCountMax=36',
        'root@' + host,
    ]


def _wait(predicate, seconds, description):
    deadline = time.time() + seconds
    while time.time() < deadline:
        if predicate():
            return
        time.sleep(0.05)
    raise UsbError('Timed out waiting for ' + description)


class WindowsRuntime:
    """Live Windows hooks. Imported only from --boot-ram."""

    def check_lan(self, host, source):
        import native_runtime
        native_runtime.check_lan(host, source)

    def rom_ports(self):
        from native_usb import rom_ports
        return rom_ports()

    def usb_present(self, product):
        from native_usb import usb_present
        return usb_present(product)

    def usb_upload(self, port, components, log):
        import native_runtime
        native_runtime.usb_upload(port, components, log)

    def usb_boot(self, image, log):
        import native_runtime
        native_runtime.usb_boot(image, log)


def boot_ram(host, source, report_dir, raw_backup_dir, boot_release_file=None, runtime=None, runner=None, root=None):
    if runtime is None and runner is None:
        from operation_lock import hardware_operation
        with hardware_operation():
            return _boot_ram(host, source, report_dir, raw_backup_dir, boot_release_file, WindowsRuntime(), None, root)
    return _boot_ram(host, source, report_dir, raw_backup_dir, boot_release_file, runtime, runner, root)


def _boot_ram(host, source, report_dir, raw_backup_dir, boot_release_file=None, runtime=None, runner=None, root=None):
    if host != HOST or source != SOURCE:
        raise UsbError('Only the dedicated Ethernet maintenance addresses are accepted')
    if Path(raw_backup_dir).name != 'nand-backup':
        raise UsbError('--raw-backup-dir must be named nand-backup')
    checked = check_assets(root)
    root = Path(checked['asset_root'])
    spec = load_spec(root)
    runtime = runtime or WindowsRuntime()
    report_dir = Path(report_dir)
    raw_backup_dir = Path(raw_backup_dir)
    report_dir.mkdir(parents=True, exist_ok=True)
    raw_backup_dir.mkdir(parents=True, exist_ok=True)
    ports = list(runtime.rom_ports())
    fastboot_ready = not ports and runtime.usb_present('36dd')
    if len(ports) != 1 and not fastboot_ready:
        raise UsbError('Router is neither in USB-boot (ROM 12d1:1443) nor in RAM fastboot (12d1:36dd)')
    if fastboot_ready:
        print('RAM fastboot already running; ROM stage skipped', file=sys.stderr, flush=True)
    elif boot_release_file:
        release = Path(boot_release_file)
        _wait(release.is_file, 180, 'BOOT contact release file')
    else:
        print('USB Boot detected. Release the BOOT contact and press Enter.', file=sys.stderr)
        input()
    if not fastboot_ready:
        with (report_dir / 'usb-loader.log').open('wb') as log:
            runtime.usb_upload(ports[0], root / spec['rom_components']['path'], log)
    _wait(lambda: runtime.usb_present('36dd'), 30, 'guarded RAM fastboot')
    with (report_dir / 'ram-boot.log').open('wb') as log:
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
    known = report_dir / 'ram-known-hosts'
    known.write_text(known_hosts_text((root / spec['ram_known_hosts']['path']).read_text(), host))
    password = 'root'
    pw_path = report_dir / 'ram-root-password'
    pw_path.write_text(password + '\n')
    try:
        os.chmod(pw_path, 0o600)
    except OSError:
        pass
    env = dict(os.environ)
    env['SSHPASS'] = password
    selected = {'port': None}

    def probe():
        for port in PORTS:
            argv = ssh_argv(host, port, source, known) + [
                'test -d /owner && test "$(/owner/busybox cat /proc/sys/kernel/osrelease)" = %s && '
                'test -x /system/bin/busybox && echo OWNER_RAM_VERIFIED' % KERNEL
            ]
            try:
                out = _run_ssh(argv, None, env, 15, runner)
            except UsbError as exc:
                continue
            if b'OWNER_RAM_VERIFIED' in out:
                selected['port'] = port
                return True
        return False

    _wait(probe, 300, 'pinned owner RAM identity')
    layout = json.loads((root / spec['nand_layout']['path']).read_text())

    def remote(script, data=None, timeout=60):
        argv = ssh_argv(host, selected['port'], source, known) + [script]
        return _run_ssh(argv, data, env, timeout, runner)

    helper = (root / spec['hash_helper']['path']).read_bytes()
    if _sha256(helper) != spec['hash_helper']['sha256']:
        raise UsbError('Hash helper pin mismatch')
    remote('/system/bin/busybox cat > %s; /system/bin/busybox chmod 700 %s' % (HASH_REMOTE, HASH_REMOTE), helper)
    if remote('/system/bin/busybox cat %s' % HASH_REMOTE) != helper:
        raise UsbError('Hash helper transport readback mismatch')
    # An existing unguarded autonomous launcher can chainboot before the old
    # 150-second wait. Refuse it NOW without writing any disabled NAND marker.
    guard = owner_maintenance_guard_script()
    try:
        remote(guard, timeout=30)
    except UsbError as exc:
        if 'UNGUARDED_AUTONOMOUS_BOOT' in str(exc):
            raise UsbError('Existing autonomous boot lacks the approved RAM-maintenance guard; no firmware installation or NAND disabled-marker write was attempted') from None
        raise
    def aged():
        try:
            return b'OWNER_AGE_READY' in remote("""[ -d /owner ] && [ "$(/owner/busybox awk '{print int($1)}' /proc/uptime)" -ge 150 ] && echo OWNER_AGE_READY""", timeout=15)
        except UsbError:
            return False
    _wait(aged, 180, 'vendor startup after the autonomous-boot guard check')
    proof = remote(guard_script(spec, layout), timeout=60)
    mtd_count = parse_mtd_proof(proof.decode(errors='replace'), layout)
    measured = remote('/run/b535-usb-sha /run/b535-usb-system/bin/wifi_hisi/wal.ko').decode().strip()
    if measured != spec['stock_wal_sha256']:
        raise UsbError('Stock Wi-Fi driver hash does not match the pinned SP12 component')
    reader = nand_reader_bytes(root)
    remote('/system/bin/busybox cat > %s; /system/bin/busybox chmod 700 %s' % (READER_REMOTE, READER_REMOTE), reader)
    if remote('/system/bin/busybox cat %s' % READER_REMOTE) != reader:
        raise UsbError('NAND reader transport readback mismatch')
    remote(
        'bb=/system/bin/busybox; $bb mkdir -p /dev/mtd; '
        'for n in ' + ' '.join(str(i) for i in range(29)) + '; do '
        'if [ ! -c /dev/mtd/mtd$n ]; then $bb mknod /dev/mtd/mtd$n c 90 $((n*2)); fi; done'
    )
    return {
        'ok': True,
        'command': 'boot-ram',
        'applied': True,
        'nand_write': False,
        'host': host,
        'port': selected['port'],
        'known_hosts': str(known),
        'source_address': source,
        'root_password_file': str(pw_path),
        'report_dir': str(report_dir),
        'raw_backup_dir': str(raw_backup_dir),
        'reader_sha256': spec['nand_reader']['sha256'],
        'hash_helper_sha256': spec['hash_helper']['sha256'],
        'mtd_parts': mtd_count,
        'owner': True,
    }


def _parser():
    parser = argparse.ArgumentParser(description='B535 fresh USB RAM maintenance entry')
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument('--check', action='store_true')
    mode.add_argument('--boot-ram', action='store_true')
    parser.add_argument('--host', default=HOST)
    parser.add_argument('--source-address', default=SOURCE)
    parser.add_argument('--report-dir', type=Path)
    parser.add_argument('--raw-backup-dir', type=Path)
    parser.add_argument('--boot-release-file', type=Path)
    return parser


def main(argv=None):
    args = _parser().parse_args(argv)
    if args.check:
        report = check_assets()
        report.update(ok=True, command='check', device_io=False)
        return report
    if not args.report_dir:
        raise UsbError('--boot-ram needs --report-dir')
    raw = args.raw_backup_dir or (args.report_dir / 'nand-backup')
    return boot_ram(args.host, args.source_address, args.report_dir, raw, args.boot_release_file)


def _emit(payload, code):
    sys.stdout.write(json.dumps(payload, sort_keys=True) + '\n')
    return code


if __name__ == '__main__':
    try:
        result = main()
        sys.exit(_emit(result, 0))
    except UsbError as exc:
        sys.exit(_emit({'ok': False, 'error': str(exc)}, 2))
