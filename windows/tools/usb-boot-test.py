"""USB-only test: ROM upload + RAM boot from Windows, without the Ethernet check.
Writes nothing to the router's flash; the RAM session is then checked from the other PC."""
import sys, time, traceback
from pathlib import Path
here = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(here / 'engine' / 'core'))
import native_usb_entry as e
try:
    checked = e.check_assets(None)
    root = Path(checked['asset_root'])
    spec = e.load_spec(root)
    rt = e.WindowsRuntime()
    ports = list(rt.rom_ports())
    print('ROM ports:', ports, flush=True)
    if len(ports) != 1:
        raise SystemExit('Need exactly one Huawei ROM port (router in USB-boot?)')
    log_dir = here / 'usb-boot-test-logs'; log_dir.mkdir(exist_ok=True)
    t = time.time()
    with (log_dir / 'usb-loader.log').open('wb') as log:
        rt.usb_upload(ports[0], root / spec['rom_components']['path'], log)
    print('ROM upload OK in %.1f s' % (time.time() - t), flush=True)
    for i in range(30):
        if rt.usb_present('36dd'):
            break
        time.sleep(1)
    else:
        raise SystemExit('RAM fastboot 12d1:36dd did not appear')
    print('RAM fastboot 12d1:36dd present', flush=True)
    with (log_dir / 'ram-boot.log').open('wb') as log:
        rt.usb_boot(root / spec['ram_image']['path'], log)
    print('RAM image sent and boot requested. USB TEST PASSED.', flush=True)
except SystemExit as x:
    print('FAILED:', x)
except Exception:
    traceback.print_exc()
    print('FAILED')
