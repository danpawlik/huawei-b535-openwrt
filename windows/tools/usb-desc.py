"""Read-only: dump USB descriptors of Huawei devices as Windows/libusb sees them."""
import sys, traceback
from pathlib import Path
out = Path(__file__).resolve().parent / 'usb-desc.txt'
lines = []
try:
    import usb.core, libusb_package
    be = libusb_package.get_libusb1_backend()
    for d in usb.core.find(find_all=True, backend=be):
        if d.idVendor != 0x12d1: continue
        lines.append('DEVICE %04x:%04x bcdUSB=%04x class=%02x/%02x/%02x mps0=%d bcdDevice=%04x speed=%s nconf=%d' % (
            d.idVendor, d.idProduct, d.bcdUSB, d.bDeviceClass, d.bDeviceSubClass, d.bDeviceProtocol,
            d.bMaxPacketSize0, d.bcdDevice, d.speed, d.bNumConfigurations))
        try:
            for c in d:
                lines.append(' CONFIG value=%d attrs=%02x power=%d ifaces=%d total=%d' % (c.bConfigurationValue, c.bmAttributes, c.bMaxPower, c.bNumInterfaces, c.wTotalLength))
                for i in c:
                    lines.append('  IFACE %d alt %d class=%02x/%02x/%02x eps=%d' % (i.bInterfaceNumber, i.bAlternateSetting, i.bInterfaceClass, i.bInterfaceSubClass, i.bInterfaceProtocol, i.bNumEndpoints))
                    for e in i:
                        lines.append('   EP %02x attrs=%02x maxpacket=%d interval=%d' % (e.bEndpointAddress, e.bmAttributes, e.wMaxPacketSize, e.bInterval))
        except Exception as x:
            lines.append(' descriptors error: %r' % x)
except Exception:
    lines.append(traceback.format_exc())
out.write_text('\n'.join(lines) + '\n')
print('\n'.join(lines))
