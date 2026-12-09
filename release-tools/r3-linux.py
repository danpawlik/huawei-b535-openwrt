#!/usr/bin/env python3
"""r3 installer driver for this Linux PC (enp3s0 192.168.8.100 <-> router 192.168.8.1).

  r3-linux.py check                      offline: USB asset pins + release validation
  r3-linux.py ram     <session-dir>      relay -> USB Boot -> ROM upload -> RAM fastboot -> pinned RAM SSH
  r3-linux.py preflight|backup|install|restore <session-dir> [--factory-initialize]
  r3-linux.py backup <session-dir> --risk   RISK: minimal backup (oeminfo+webui only), asks to type RISK
                                         engine CLI against the RAM session (needs 'ram' first)
The engine itself (engine/core) is the reviewed r2 engine adapted by mk-engine.py.
"""
import json, os, subprocess, sys, time
from pathlib import Path

W = Path(__file__).resolve().parent
CORE = W / 'engine/core'
sys.path.insert(0, str(CORE))
PY = str(W / 'venv/bin/python') if (W / 'venv/bin/python').exists() else sys.executable
RELAY = '/dev/ttyACM1'


def relay(cmd):
    import serial
    with serial.Serial(RELAY, 115200, timeout=1) as s:
        time.sleep(0.3); s.reset_input_buffer(); s.write((cmd + '\n').encode()); s.flush()
        buf = b''; t = time.time()
        while time.time() - t < 2.5:
            d = s.read(256)
            if d: buf += d
            elif buf: break
    out = buf.decode(errors='replace').strip()
    print('relay', cmd, '->', out, flush=True)
    return out


class LinuxRuntime:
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
        # Linux: the 'option' tty driver mangles the ROM bulk framing (2nd 1029-byte packet never
        # acked). Same protocol as native_usb.upload, but one bulk transfer per packet via libusb.
        import binascii, struct, usb.core, usb.util, libusb_package
        be = libusb_package.get_libusb1_backend()
        devs = list(usb.core.find(find_all=True, idVendor=0x12d1, idProduct=0x1443, backend=be))
        if len(devs) != 1:
            raise RuntimeError('Expected exactly one Huawei ROM device 12d1:1443')
        dev = devs[0]
        if dev.is_kernel_driver_active(0):
            dev.detach_kernel_driver(0)
        usb.util.claim_interface(dev, 0)
        try:
            def rx(timeout=3000):
                try:
                    return bytes(dev.read(0x81, 1024, timeout=timeout))
                except usb.core.USBTimeoutError:
                    return b''
            def send(payload):
                wire = payload + struct.pack('>H', binascii.crc_hqx(payload, 0))
                if dev.write(0x01, wire, timeout=5000) != len(wire):
                    raise RuntimeError('Incomplete ROM write')
                r = rx()
                if r[:1] != b'\xaa':
                    raise RuntimeError('ROM rejected command: ' + r.hex())
            dev.write(0x01, b'A', timeout=5000)
            if rx()[:1] != b'\x55':
                raise RuntimeError('Port is not in USB Boot mode')
            for value in ('fe00ff010000000490004ad8', 'da01fe01000000'):
                send(bytes.fromhex(value))
            blocks = json.loads(Path(components).read_text())
            for block in blocks:
                data = bytes.fromhex(block['data']); size = len(data)
                send(b'\xfe\x00\xff' + bytes([block['mode']]) + struct.pack('>II', size, block['address']))
                count = 1
                for offset in range(0, size, 1024):
                    seq = count & 255; send(bytes([0xda, seq, seq ^ 255]) + data[offset:offset + 1024]); count += 1
                seq = count & 255; send(bytes([0xed, seq, seq ^ 255]))
                log.write(('ROM component uploaded: %d bytes\n' % size).encode()); log.flush()
                print('ROM component uploaded:', size, flush=True)
        finally:
            usb.util.dispose_resources(dev)

    def usb_boot(self, image, log):
        import native_runtime
        native_runtime.usb_boot(image, log)


def ram(session):
    import native_usb_entry as usb
    from native_usb import rom_ports
    session = Path(session).resolve(); session.mkdir(parents=True, exist_ok=True); os.chmod(session, 0o700)
    if 'PWR=' not in relay('status'):
        raise SystemExit('relay not answering on ' + RELAY)
    release = session / 'boot-released'
    release.unlink(missing_ok=True)
    relay('boot_on'); relay('cycle')
    time.sleep(3)
    t = time.time()
    while not rom_ports():
        if time.time() - t > 90:
            relay('boot_off'); raise SystemExit('ROM port 12d1:1443 did not appear')
        time.sleep(0.5)
    print('ROM port', rom_ports(), 'after %.0fs' % (time.time() - t), flush=True)
    relay('boot_off')
    time.sleep(2)
    release.touch()
    result = usb._boot_ram(usb.HOST, usb.SOURCE, session, session / 'nand-backup', release, LinuxRuntime(), None)
    (session / 'ram.json').write_text(json.dumps(result, indent=1))
    print(json.dumps(result, indent=1))


class AttachRuntime(LinuxRuntime):
    """The RAM session was booted by another PC (e.g. the Windows installer); only attach over LAN."""
    def rom_ports(self): return []
    def usb_present(self, product): return True
    def usb_upload(self, port, components, log): raise RuntimeError('attach mode never uploads')
    def usb_boot(self, image, log): pass


def attach(session):
    import native_usb_entry as usb
    session = Path(session).resolve(); session.mkdir(parents=True, exist_ok=True); os.chmod(session, 0o700)
    result = usb._boot_ram(usb.HOST, usb.SOURCE, session, session / 'nand-backup', None, AttachRuntime(), None)
    (session / 'ram.json').write_text(json.dumps(result, indent=1))
    print(json.dumps(result, indent=1))


def engine_cli(cmd, session, extra):
    session = Path(session).resolve()
    r = json.loads((session / 'ram.json').read_text())
    for k in ('known_hosts', 'root_password_file'):
        r[k] = str((W / r[k]).resolve()) if not os.path.isabs(r[k]) else r[k]
    argv = [PY, str(CORE / 'native_file_cli.py'), cmd, '--apply', '--port', str(r['port']),
            '--known-hosts', r['known_hosts'], '--root-password-file', r['root_password_file'],
            '--report-dir', str(session / 'report'), '--raw-backup-dir', str(session / 'nand-backup')]
    if cmd == 'install':
        argv += ['--release-dir', str(W / 'release')]
    argv += extra
    print('+', ' '.join(argv[1:3]), flush=True)
    sys.exit(subprocess.call(argv, cwd=str(CORE)))


RISK_TEXT = """
RISK MODE: the full 256 MB NAND backup is skipped.
Only oeminfo (device identity) and webui (the partition the installer erases) are copied, plus
the files the installer replaces. The install can still be rolled back ('restore').
NOT backed up: kernel, modem, NV (IMEI/calibration), boot and all other partitions. If any of
them is ever damaged, the only way back is the official -sec.BIN firmware over USB.
"""


def main():
    if len(sys.argv) < 2:
        raise SystemExit(__doc__)
    cmd = sys.argv[1]
    if cmd == 'check':
        sys.exit(subprocess.call([PY, str(CORE / 'native_usb_entry.py'), '--check'], cwd=str(CORE)) or
                 subprocess.call([PY, str(CORE / 'native_file_cli.py'), 'validate', '--release-dir', str(W / 'release')], cwd=str(CORE)))
    if cmd == 'ram':
        return ram(sys.argv[2])
    if cmd == 'attach':
        return attach(sys.argv[2])
    if cmd in ('preflight', 'backup', 'install', 'restore'):
        extra = sys.argv[3:]
        if '--risk' in extra:
            if cmd != 'backup':
                raise SystemExit('--risk applies to backup only')
            print(RISK_TEXT)
            if input('Type RISK to continue: ').strip() != 'RISK':
                raise SystemExit('cancelled')
            extra = [x for x in extra if x != '--risk'] + ['--risk-minimal-backup']
        return engine_cli(cmd, sys.argv[2], extra)
    raise SystemExit(__doc__)


if __name__ == '__main__':
    main()
