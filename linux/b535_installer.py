#!/usr/bin/env python3
"""Terminal installer for OpenWrt 4.14 on Huawei B535-232a (SP12).

Reuses the Windows kit engine (engine/native_ui.py, firmware/manifest.json).
The router must be connected by USB and by Ethernet configured as 192.168.8.100/24
without a gateway. BOOT contact is released manually when prompted.
"""
import json
import os
import re
import secrets
import signal
import subprocess
import sys
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent
ENGINE = ROOT / 'engine' / 'native_ui.py'
MANIFEST = ROOT / 'firmware' / 'manifest.json'
ERROR_FILE = ROOT / 'B535-last-error.txt'
BACKUP_ROOT = ROOT / 'backup'

STAGES = {
    'rom_found': 'Router found in USB-boot (ROM) mode.',
    'rom_upload': 'Uploading loader to ROM...',
    'fastboot_found': 'RAM fastboot is running.',
    'ram_image': 'Sending service system image to RAM...',
    'waiting_lan': 'Waiting for Ethernet 192.168.8.100 to the router (up to 3 min)...',
    'lan_up': 'Ethernet is up, connecting to the RAM maintenance session...',
}

os.umask(0o077)


def log(text):
    print('[%s] %s' % (time.strftime('%H:%M:%S'), text), flush=True)


def ok(result):
    return isinstance(result, dict) and result.get('ok') is True


def flag(result, name):
    return isinstance(result, dict) and result.get(name) is True


def last_error():
    try:
        return ERROR_FILE.read_text(encoding='utf-8').strip() or None
    except OSError:
        return None


def fail(what, result):
    code = result.get('code', 'no response') if isinstance(result, dict) else 'no response'
    reason = last_error()
    log('%s: error (%s).%s' % (what, code, ' Reason: ' + reason if reason else ''))


def run_engine(request, on_event=None):
    try:
        ERROR_FILE.unlink(missing_ok=True)
    except OSError:
        pass
    previous_sigint = None
    try:
        previous_sigint = signal.signal(signal.SIGINT, signal.SIG_IGN)
    except ValueError:
        pass
    try:
        return _run_engine(request, on_event)
    finally:
        if previous_sigint is not None:
            signal.signal(signal.SIGINT, previous_sigint)


def _run_engine(request, on_event):
    try:
        child = subprocess.Popen(
            [sys.executable, '-u', str(ENGINE)], cwd=str(ROOT),
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
            text=True, encoding='utf-8', errors='replace', start_new_session=True)
    except OSError as exc:
        log('Cannot start installer engine: ' + str(exc))
        return None
    stderr_lines = []

    def drain():
        for line in child.stderr:
            stderr_lines.append(line)

    reader = threading.Thread(target=drain, daemon=True)
    reader.start()
    try:
        child.stdin.write(json.dumps(request) + '\n')
        child.stdin.close()
    except OSError:
        pass
    result = None
    for line in child.stdout:
        try:
            event = json.loads(line)
        except ValueError:
            continue
        if not isinstance(event, dict):
            continue
        if event.get('event') == 'result' and isinstance(event.get('result'), dict):
            result = event['result']
        elif on_event:
            on_event(event)
    child.wait()
    reader.join(timeout=5)
    child.stdout.close()
    child.stderr.close()
    if child.returncode != 0 or result is None:
        log('Engine exited with code %s.%s' % (
            child.returncode, ' Error output received.' if stderr_lines else ''))
        return result if result is not None and not ok(result) else None
    return result


def check_kit(manifest=None):
    manifest = Path(manifest) if manifest else MANIFEST
    if not manifest.is_file() or not ENGINE.is_file():
        log('Installer kit is incomplete: engine/native_ui.py or firmware/manifest.json is missing.')
        return False
    log('Checking firmware package and engine...')
    result = run_engine({'mode': 'OfflineCheck', 'manifest': str(manifest)})
    if ok(result) and flag(result, 'core_validation_passed'):
        pkg = result.get('package', {})
        log('Kit verified: release %s, %s files.' % (pkg.get('release_id', '?'), pkg.get('file_count', '?')))
        return True
    fail('Kit check', result)
    return False


def find_session(session):
    dirs = sorted(BACKUP_ROOT.glob('*_' + session)) if BACKUP_ROOT.is_dir() else []
    return dirs[0] if dirs else None


def prepare():
    session = secrets.token_hex(16)
    log('Connect the router by USB and Ethernet (PC 192.168.8.100/24, no gateway).')
    log('Short BOOT and power on the router, then continue.')
    log('Preparation: looking for the router in USB-boot (ROM) or RAM fastboot...')

    def on_event(event):
        kind = event.get('event')
        stage = event.get('stage')
        if kind == 'stage' and stage in STAGES:
            log(STAGES[stage])
        elif kind == 'boot_release_required':
            log('Router found in USB-boot (ROM) mode. Release the BOOT contact and press Enter.')
            try:
                input()
            except EOFError:
                pass
            folder = find_session(session)
            if folder:
                try:
                    (folder / 'boot-released').write_text('')
                    log('BOOT released, continuing.')
                except OSError as exc:
                    log('Cannot write BOOT release marker: ' + str(exc))
            else:
                log('Session folder not found; restart preparation.')

    result = run_engine({
        'mode': 'USBPrepare', 'manifest': str(MANIFEST), 'session_id': session,
    }, on_event)
    if not ok(result):
        fail('Router preparation', result)
        return None
    log('RAM maintenance session is ready. Checking the router...')
    result = run_engine({
        'mode': 'NativePreflight', 'manifest': str(MANIFEST), 'session_id': session,
    })
    if not ok(result):
        fail('Router check', result)
        return None
    log('Router verified: supported B535-232a, flash has not been modified.')
    return session


def backup_progress(event):
    if event.get('event') == 'progress' and isinstance(event.get('elapsed_seconds'), int):
        print('  ... %ss' % event['elapsed_seconds'], flush=True)


def install(session):
    answer = input('Save only the minimal rollback backup (oeminfo + webui, ~3-4 min)? '
                   'Otherwise full 256 MB NAND backup (~15-20 min). [y/N]: ').strip().lower()
    minimal = answer in ('y', 'yes')
    if minimal:
        warning = input('WARNING: kernel, modem and NV (IMEI, calibration) will NOT be backed up. '
                        'Type RISK to continue: ').strip()
        if warning != 'RISK':
            log('Cancelled.')
            return False
    log('Minimal backup (~3-4 min)...' if minimal else 'Full NAND backup 256 MB (~15-20 min)...')
    result = run_engine({
        'mode': 'BackUp', 'manifest': str(MANIFEST), 'session_id': session,
        'minimal_backup': minimal,
    }, backup_progress)
    if not ok(result) or not flag(result, 'can_install'):
        fail('Backup', result)
        return False
    log('Backup saved and verified in the backup folder next to the installer.')
    log('Writing firmware (~3-4 min). Do not remove power.')
    result = run_engine({
        'mode': 'Install', 'manifest': str(MANIFEST), 'session_id': session,
    }, backup_progress)
    if not ok(result) or not flag(result, 'activated'):
        fail('Installation', result)
        return False
    log('Files written and verified by readback.')
    log('Done. Power off the router for 5 s, power on (do not short BOOT) and wait ~2 min.')
    log('OpenWrt: http://192.168.8.1/ , root without password. Wi-Fi password: 12345678.')
    return True


def restore(session):
    BACKUP_ROOT.mkdir(parents=True, exist_ok=True)
    folders = sorted([p for p in BACKUP_ROOT.iterdir() if p.is_dir()], reverse=True)
    if not folders:
        log('No backup folders found in ' + str(BACKUP_ROOT))
        return False
    for index, folder in enumerate(folders, 1):
        print('%d) %s' % (index, folder.name))
    choice = input('Choose backup number or folder name: ').strip()
    base = BACKUP_ROOT.resolve()
    if choice.isdigit() and 1 <= int(choice) <= len(folders):
        folder = folders[int(choice) - 1]
    else:
        folder = BACKUP_ROOT / choice
    if folder.is_symlink() or not folder.is_dir() or folder.resolve().parent != base:
        log('Not a valid installer backup folder (or it is the current session).')
        return False
    name = folder.name
    token = name[-32:] if len(name) >= 32 else ''
    if not re.fullmatch('[0-9a-f]{32}', token) or token == session:
        log('Not a valid installer backup folder (or it is the current session).')
        return False
    if input('Restore the router to backup %s? All installer changes will be reverted. [y/N]: '
             % name).strip().lower() not in ('y', 'yes'):
        log('Cancelled.')
        return False
    log('Checking backup...')
    result = run_engine({
        'mode': 'NativePreflight', 'manifest': str(MANIFEST),
        'session_id': session, 'restore_source_id': token,
    })
    if not ok(result) or not flag(result, 'can_restore'):
        fail('Backup check', result)
        return False
    log('Restoring (~3-5 min). Do not remove power.')
    result = run_engine({
        'mode': 'Restore', 'manifest': str(MANIFEST), 'session_id': session,
    }, backup_progress)
    if not ok(result):
        fail('Restore', result)
        return False
    log('Restored. Power off the router for 5 s and power it on again.')
    return True


def verify_firmware():
    path = input('Path to firmware/manifest.json [%s]: ' % MANIFEST).strip()
    manifest = Path(path).expanduser() if path else MANIFEST
    if not manifest.is_file():
        log('Manifest not found: ' + str(manifest))
        return
    check_kit(manifest)


def main(argv=None):
    argv = list(sys.argv[1:] if argv is None else argv)
    if '--help' in argv or '-h' in argv:
        print('Usage: python3 b535-installer.py [--check]')
        print('  --check   validate the installer kit and firmware package, then exit')
        return 0
    if '--check' in argv:
        return 0 if check_kit() else 2
    if argv:
        print('Unknown argument: ' + argv[0], file=sys.stderr)
        return 2
    if not check_kit():
        print('Installer kit is not ready; see the message above.')
        return 2
    session = None
    router_ready = False
    while True:
        print()
        print('1) Prepare router (USB-boot/RAM session)')
        print('2) Install OpenWrt')
        print('3) Restore from backup')
        print('4) Verify firmware file...')
        print('5) Show backup folder')
        print('0) Exit')
        try:
            choice = input('> ').strip()
        except (EOFError, KeyboardInterrupt):
            print()
            return 0
        if choice == '0':
            return 0
        if choice == '1':
            session = prepare()
            router_ready = session is not None
        elif choice == '2':
            if not router_ready or not session:
                log('Prepare the router first.')
            elif install(session):
                session = None
                router_ready = False
        elif choice == '3':
            if not router_ready or not session:
                log('Prepare the router first.')
            elif restore(session):
                session = None
                router_ready = False
        elif choice == '4':
            verify_firmware()
        elif choice == '5':
            BACKUP_ROOT.mkdir(parents=True, exist_ok=True)
            print(BACKUP_ROOT)
        else:
            print('Unknown choice.')


if __name__ == '__main__':
    raise SystemExit(main())
