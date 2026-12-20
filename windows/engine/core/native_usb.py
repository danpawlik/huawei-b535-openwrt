"""Windows/Linux COM/libUSB ROM upload and libusb RAM-only fastboot."""
import binascii, json, os, pathlib, struct, time

LIBUSB_ROM = 'usb:12d1:1443'


def rom_ports():
    ports = []
    if os.name == 'nt':
        try:
            from serial.tools.list_ports import comports
            ports = [p.device for p in comports() if p.vid == 0x12d1 and p.pid == 0x1443]
        except Exception:
            ports = []
    if ports:
        return ports
    try:
        found = devices('1443')
    except Exception:
        found = []
    return [LIBUSB_ROM] if len(found) == 1 else []


def _upload_libusb(blocks):
    import usb.core, usb.util
    found = devices('1443')
    if len(found) != 1: raise RuntimeError('Expected exactly one Huawei ROM device 12d1:1443')
    dev = found[0]
    try:
        if dev.is_kernel_driver_active(0): dev.detach_kernel_driver(0)
    except (NotImplementedError, usb.core.USBError):
        pass
    usb.util.claim_interface(dev, 0)
    try:
        def rx(timeout=3000):
            try: return bytes(dev.read(0x81, 1024, timeout=timeout))
            except usb.core.USBTimeoutError: return b''
        def send(payload):
            wire = packet(payload)
            if dev.write(0x01, wire, timeout=5000) != len(wire): raise RuntimeError('Incomplete ROM write')
            r = rx()
            if r[:1] != b'\xaa': raise RuntimeError('ROM rejected command: ' + r.hex())
        dev.write(0x01, b'A', timeout=5000)
        if rx()[:1] != b'\x55': raise RuntimeError('Port is not in USB Boot mode')
        for value in ('fe00ff010000000490004ad8', 'da01fe01000000'):
            send(bytes.fromhex(value))
        for block in blocks:
            data = bytes.fromhex(block['data']); size = len(data)
            send(b'\xfe\x00\xff' + bytes([block['mode']]) + struct.pack('>II', size, block['address']))
            count = 1
            started = time.monotonic()
            for offset in range(0, size, 1024):
                seq = count & 255
                try:
                    send(bytes([0xda, seq, seq ^ 255]) + data[offset:offset + 1024])
                except Exception as exc:
                    raise RuntimeError('ROM component %d (%d bytes): packet %d of %d failed after %.2f s: %r' % (
                        blocks.index(block) + 1, size, count, (size + 1023) // 1024, time.monotonic() - started, exc)) from exc
                count += 1
            seq = count & 255; send(bytes([0xed, seq, seq ^ 255]))
            print('ROM component uploaded: ' + str(size) + ' bytes', flush=True)
    finally:
        usb.util.dispose_resources(dev)

def devices(product):
    import usb.core, libusb_package
    backend = libusb_package.get_libusb1_backend()
    if backend is None: raise RuntimeError('Bundled libusb backend cannot load')
    return list(usb.core.find(find_all=True, idVendor=0x12d1, idProduct=int(product,16), backend=backend))

def usb_present(product):
    found = devices(product)
    if len(found)>1: raise RuntimeError('Multiple Huawei USB devices; disconnect others')
    return bool(found)

def packet(payload):
    return payload + struct.pack('>H', binascii.crc_hqx(payload, 0))

def upload(port, blocks_path):
    if port != LIBUSB_ROM:
        import serial
    # The two components are produced by the original Linux uploader's exact -f transformation.
    blocks = json.loads(pathlib.Path(blocks_path).read_text())
    if port == LIBUSB_ROM:
        return _upload_libusb(blocks)
    with serial.Serial(port, 115200, timeout=3, write_timeout=5) as stream:
        def send(payload):
            wire = packet(payload)
            if stream.write(wire) != len(wire): raise RuntimeError('Incomplete ROM write')
            stream.flush()
            first = stream.read(1)
            if first != b'\xaa': raise RuntimeError('ROM rejected command: '+first.hex())
            # Original uploader reads up to 1024 bytes; drain the rest of this ACK without a 3s wait.
            time.sleep(.002)
            if stream.in_waiting: stream.read(stream.in_waiting)
        stream.write(b'A'); stream.flush()
        if stream.read(1) != b'\x55': raise RuntimeError('Port is not in USB Boot mode')
        for value in ('fe00ff010000000490004ad8', 'da01fe01000000'):
            send(bytes.fromhex(value))
        for block in blocks:
            data = bytes.fromhex(block['data']); size=len(data)
            send(b'\xfe\x00\xff'+bytes([block['mode']])+struct.pack('>II',size,block['address']))
            count=1
            for offset in range(0,size,1024):
                seq=count&255; send(bytes([0xda,seq,seq^255])+data[offset:offset+1024]); count+=1
            seq=count&255; send(bytes([0xed,seq,seq^255]))
            print('ROM component uploaded: '+str(size)+' bytes',flush=True)

def validate_image(image):
    if len(image)<2048 or len(image)>64*1024*1024 or image[:8]!=b'ANDROID!': raise RuntimeError('Invalid RAM image')
    h=struct.unpack_from('<8I',image,8); ks,ka,rs,ra,second,_,_,page=h
    endk=ka+ks; endr=ra+rs
    expected=2048+((ks+2047)&~2047)+((rs+2047)&~2047)
    if ka not in (0xa6c10000,0xa6c07000,0xa9000000) or ra!=0xa8408000 or page!=2048 or second or max(endk,endr)>0xae800000 or expected!=len(image) or (ka<endr and ra<endk):
        raise RuntimeError('RAM address/size guard failed')

def boot(image_path):
    import usb.core, usb.util
    image=pathlib.Path(image_path).read_bytes(); validate_image(image)
    found=devices('36dd')
    if len(found)!=1: raise RuntimeError('Expected one Huawei 12d1:36dd device')
    dev=found[0]
    try:
        try:
            if dev.is_kernel_driver_active(0): dev.detach_kernel_driver(0)
        except (NotImplementedError, usb.core.USBError):
            pass
        usb.util.claim_interface(dev,0)
        def tx(data):
            if dev.write(1,data,timeout=5000)!=len(data): raise RuntimeError('Short RAM USB write')
        def rx(): return bytes(dev.read(0x81,8192,timeout=10000))
        size=len(image); tx(('download:%08x'%size).encode())
        if rx()!=('DATA%08x'%size).encode(): raise RuntimeError('RAM download rejected')
        for offset in range(0,size,4096): tx(image[offset:offset+4096])
        if rx()!=b'OKAY': raise RuntimeError('RAM download did not complete')
        # Only download and boot are implemented; no flash/erase command path exists.
        tx(b'boot')
        try: reply=rx()
        except Exception:
            # The original loader may disconnect before replying. SSH verifies RAM boot next.
            reply=b''
        if reply and reply!=b'OKAY': raise RuntimeError('RAM boot rejected: '+repr(reply))
    finally: usb.util.dispose_resources(dev)
