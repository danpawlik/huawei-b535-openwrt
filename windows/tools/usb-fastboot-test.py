"""ROM stage only: upload the loader, wait for RAM fastboot 12d1:36dd, report its Windows state.
Nothing is written to the router's flash; the router stays in fastboot."""
import subprocess, sys, time, traceback
from pathlib import Path
here = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(here / 'engine' / 'core'))
import native_usb_entry as e
try:
    root = Path(e.check_assets(None)['asset_root']); spec = e.load_spec(root); rt = e.WindowsRuntime()
    ports = list(rt.rom_ports()); print('ROM ports:', ports, flush=True)
    if len(ports) != 1: raise SystemExit('Router is not in USB-boot (ROM) mode')
    log_dir = here / 'usb-boot-test-logs'; log_dir.mkdir(exist_ok=True)
    t = time.time()
    with (log_dir / 'usb-loader.log').open('wb') as log:
        rt.usb_upload(ports[0], root / spec['rom_components']['path'], log)
    print('ROM upload OK in %.1f s' % (time.time() - t), flush=True)
    for i in range(30):
        if rt.usb_present('36dd'): break
        time.sleep(1)
    ps = subprocess.run(['powershell', '-NoProfile', '-Command',
        "Get-PnpDevice -PresentOnly | Where-Object InstanceId -like 'USB\\VID_12D1&PID_36DD*' | Format-List FriendlyName,Status,Problem"],
        capture_output=True, text=True)
    print(ps.stdout.strip() or 'Windows: no 12d1:36dd device present')
    print('FASTBOOT VISIBLE TO PROGRAM' if rt.usb_present('36dd') else 'FASTBOOT NOT VISIBLE TO PROGRAM', flush=True)
except SystemExit as x:
    print('FAILED:', x)
except Exception:
    traceback.print_exc(); print('FAILED')
