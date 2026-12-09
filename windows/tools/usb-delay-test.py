"""Like the installer: find ROM, wait N seconds (as if waiting for the BOOT button), then upload.
Usage: usb-delay-test.py [seconds]. Flash is not touched; the router stays in fastboot."""
import sys, time, traceback
from pathlib import Path
here = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(here / 'engine' / 'core'))
import native_usb_entry as e
delay = int(sys.argv[1]) if len(sys.argv) > 1 else 30
try:
    root = Path(e.check_assets(None)['asset_root']); spec = e.load_spec(root); rt = e.WindowsRuntime()
    ports = list(rt.rom_ports()); print('ROM ports:', ports, flush=True)
    if len(ports) != 1: raise SystemExit('Router is not in USB-boot (ROM) mode')
    print('waiting %d s before upload (like the BOOT button)...' % delay, flush=True); time.sleep(delay)
    with open(here / 'usb-delay-loader.log', 'wb') as log:
        rt.usb_upload(ports[0], root / spec['rom_components']['path'], log)
    for i in range(30):
        if rt.usb_present('36dd'): break
        time.sleep(1)
    print('FASTBOOT REACHED' if rt.usb_present('36dd') else 'FASTBOOT NOT REACHED', flush=True)
except SystemExit as x:
    print('FAILED:', x)
except Exception as x:
    print('FAILED:', repr(x))
