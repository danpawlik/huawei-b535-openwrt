"""Windows-facing CLI for the native file release engine.

validate and every command without --apply stay on this host.
Live preflight is read-only on the device. backup writes the PC copies only.
install and restore call the engine and do not change the native password
unless --root-password-empty is present.
"""
import argparse
import json
import os
import sys
from pathlib import Path

import native_file_release as engine
import native_usb_entry as usb


PINNED_HOST = '192.168.8.1'
PINNED_SOURCE = '192.168.8.100'
PINNED_PORTS = (2222, 2223)


def _parser():
    parser = argparse.ArgumentParser(description='B535 native file release installer')
    parser.add_argument('command', choices=('validate', 'preflight', 'backup', 'install', 'restore'))
    parser.add_argument('--release-dir', type=Path)
    parser.add_argument('--report-dir', type=Path)
    parser.add_argument('--raw-backup-dir', type=Path)
    parser.add_argument('--backup-mirror-dir', type=Path)
    parser.add_argument('--host', default=PINNED_HOST)
    parser.add_argument('--port', type=int, default=2222)
    parser.add_argument('--source-address', default=PINNED_SOURCE)
    parser.add_argument('--known-hosts', type=Path)
    parser.add_argument('--root-password-file', type=Path)
    parser.add_argument('--root-password-empty', action='store_true')
    parser.add_argument('--factory-initialize', action='store_true', help='Initial format of the approved five WebUI extents after complete verified backup')
    parser.add_argument('--apply', action='store_true', help='Talk to the pinned maintenance SSH target')
    parser.add_argument('--risk-minimal-backup', action='store_true', help='RISK: skip the full NAND backup; keep only oeminfo+webui')
    return parser


def load_runtime():
    import native_runtime
    return native_runtime


def _password(path: Path) -> str:
    try:
        text = Path(path).read_bytes().decode('utf-8')
    except (OSError, UnicodeError) as exc:
        raise engine.ReleaseError('Cannot read the private authentication file') from None
    if text.startswith('\ufeff'):
        text = text[1:]
    return text.rstrip('\r\n')


def _redact(text: str, secret: str) -> str:
    if secret and secret in text:
        return text.replace(secret, '[redacted]')
    return text


def _public_manifest(manifest: dict) -> dict:
    public = {key: value for key, value in manifest.items() if key != 'files' and not key.startswith('_')}
    files = manifest.get('files') or {}
    public['files_count'] = len(files)
    return public


def _require_raw(path: Path):
    if path is None or Path(path).name != 'nand-backup':
        raise engine.ReleaseError('--raw-backup-dir must be named nand-backup')


def _live_backend(args, secret):
    if args.host != PINNED_HOST or args.source_address != PINNED_SOURCE or args.port not in PINNED_PORTS:
        raise engine.ReleaseError('SSH target is not the pinned maintenance root')
    if not args.known_hosts or not args.root_password_file:
        raise engine.ReleaseError('Live apply needs --known-hosts and --root-password-file')
    load_runtime().check_lan(args.host, args.source_address)
    env = dict(os.environ)
    env['SSHPASS'] = secret
    argv = engine.build_ssh_argv(args.host, args.port, args.source_address, args.known_hosts)
    return engine.SSHBackend(argv, env)


def _stage_reader(backend):
    return usb.stage_nand_reader(backend)


def main(argv=None):
    try:
        return _main(argv)
    except (engine.ReleaseError, usb.UsbError) as exc:
        secret = getattr(exc, 'secret', '') or _SECRET_BOX.get('secret', '')
        message = _redact(str(exc), secret)
        if isinstance(exc, usb.UsbError):
            raise usb.UsbError(message) from None
        raise engine.ReleaseError(message) from None


_SECRET_BOX = {'secret': ''}


def _main(argv=None):
    args = _parser().parse_args(argv)
    secret = ''
    if args.root_password_file:
        secret = _password(args.root_password_file)
    _SECRET_BOX['secret'] = secret
    if args.command == 'validate':
        if not args.release_dir:
            raise engine.ReleaseError('validate needs --release-dir')
        manifest = engine.validate_release(args.release_dir)
        return _ok(args.command, device_io=False, manifest=_public_manifest(manifest))
    if args.command == 'install':
        if not args.release_dir:
            raise engine.ReleaseError('install needs --release-dir')
        manifest = engine.validate_release(args.release_dir)
        if manifest.get('finalized') is not True:
            raise engine.ReleaseError('install requires a finalized manifest')
    elif args.command in ('preflight', 'backup', 'restore'):
        manifest = None
    if not args.apply:
        body = _ok(args.command, device_io=False, applied=False, preview=True)
        if args.command == 'install':
            body['finalized'] = True
            body['release_id'] = manifest.get('release_id')
        return body
    if args.command in ('backup', 'install', 'restore'):
        _require_raw(args.raw_backup_dir)
        if not args.report_dir:
            raise engine.ReleaseError('Live %s needs --report-dir' % args.command)
    backend = _live_backend(args, secret)
    with operation_guard():
        return _dispatch_live(args, secret, backend)


def operation_guard():
    from operation_lock import hardware_operation
    return hardware_operation()


def _dispatch_live(args, secret, backend):
    reader_sha = _stage_reader(backend)
    if args.command == 'preflight':
        profile = engine.preflight_backend(backend)
        return _ok(args.command, device_io=True, applied=True, reader_sha256=reader_sha, profile=profile)
    if args.command == 'backup':
        result = engine.backup_release(backend, args.report_dir, args.raw_backup_dir, mirror=args.backup_mirror_dir, risk=args.risk_minimal_backup)
        return _ok(args.command, device_io=True, applied=True, reader_sha256=reader_sha, result=_scrub(result, secret))
    if args.command == 'install':
        options = {'root_password_empty': args.root_password_empty}
        if args.factory_initialize:
            options['factory_initialize'] = True
        result = engine.install_release(args.release_dir, backend, args.report_dir, args.raw_backup_dir, **options)
        return _ok(args.command, device_io=True, applied=True, reader_sha256=reader_sha, result=_scrub(result, secret))
    result = engine.restore_release(backend, args.report_dir, args.raw_backup_dir)
    return _ok(args.command, device_io=True, applied=True, reader_sha256=reader_sha, result=_scrub(result, secret))


def _ok(command, **extra):
    body = {'ok': True, 'command': command}
    body.update(extra)
    return body


def _scrub(value, secret):
    if isinstance(value, str):
        return _redact(value, secret)
    if isinstance(value, dict):
        return {key: _scrub(item, secret) for key, item in value.items()}
    if isinstance(value, list):
        return [_scrub(item, secret) for item in value]
    return value


def _emit(payload):
    sys.stdout.write(json.dumps(payload, sort_keys=True) + '\n')


if __name__ == '__main__':
    try:
        result = main()
        _emit(result)
        sys.exit(0)
    except (engine.ReleaseError, usb.UsbError) as exc:
        _emit({'ok': False, 'error': str(exc)})
        sys.exit(2)
