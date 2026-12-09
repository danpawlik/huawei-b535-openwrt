"""Stage 2 only: router already in RAM fastboot (12d1:36dd); send the RAM image and boot it."""
import sys, time, traceback
from pathlib import Path
here = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(here / 'engine' / 'core'))
import native_usb_entry as e
try:
    root = Path(e.check_assets(None)['asset_root']); spec = e.load_spec(root); rt = e.WindowsRuntime()
    for i in range(15):
        if rt.usb_present('36dd'): break
        time.sleep(1)
    else:
        raise SystemExit('12d1:36dd not visible through libusb (driver still failing?)')
    print('RAM fastboot 12d1:36dd visible', flush=True)
    log_dir = here / 'usb-boot-test-logs'; log_dir.mkdir(exist_ok=True)
    with (log_dir / 'ram-boot.log').open('wb') as log:
        rt.usb_boot(root / spec['ram_image']['path'], log)
    print('RAM image sent and boot requested. USB TEST PASSED.', flush=True)
except SystemExit as x:
    print('FAILED:', x)
except Exception:
    traceback.print_exc(); print('FAILED')
