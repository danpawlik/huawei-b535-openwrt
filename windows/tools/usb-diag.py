"""B535 USB diagnostics: what the installer sees of the router (read-only, nothing is sent)."""
import sys, traceback
from pathlib import Path
here = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(here / 'engine' / 'core'))
print('python', sys.version.split()[0])
try:
    from serial.tools.list_ports import comports
    for p in comports():
        print('COM:', p.device, hex(p.vid or 0), hex(p.pid or 0), p.description)
except Exception:
    traceback.print_exc()
try:
    import usb.core, libusb_package
    be = libusb_package.get_libusb1_backend()
    print('libusb backend:', be)
    for d in usb.core.find(find_all=True, backend=be):
        if d.idVendor == 0x12d1:
            print('USB: %04x:%04x bus %s addr %s' % (d.idVendor, d.idProduct, d.bus, d.address))
            try:
                d.set_configuration() if d.get_active_configuration() is None else None
            except Exception as e:
                print('  config:', repr(e))
            try:
                usb.util.claim_interface(d, 0); print('  claim interface 0: OK'); usb.util.release_interface(d, 0)
            except Exception as e:
                print('  claim interface 0 FAILED:', repr(e))
            usb.util.dispose_resources(d)
except Exception:
    traceback.print_exc()
try:
    import native_usb
    print('rom_ports() =', native_usb.rom_ports())
except Exception:
    traceback.print_exc()
