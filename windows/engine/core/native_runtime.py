"""Runtime bootstrap for the Windows and Linux installers; never loaded by the offline kit."""
import contextlib, ctypes, os, socket, struct, subprocess
from resilient_output import install as install_resilient_output
install_resilient_output()
import native_ssh
subprocess.run = native_ssh.run
subprocess.check_output = native_ssh.check_output

def private_file(file):
    # Windows privacy comes from the containing directory's protected ACL.
    if os.name != 'nt': os.fchmod(file.fileno(),0o600)

def check_lan(host,source):
    if host!='192.168.8.1' or source!='192.168.8.100': raise RuntimeError('Only the dedicated 192.168.8.100 LAN is supported')
    if os.name!='nt': return _check_lan_linux(host,source)
    class Route(ctypes.Structure):
        _fields_=[(n,ctypes.c_uint32) for n in ('dest','mask','policy','next','index','type','proto','age','asnum','metric1','metric2','metric3','metric4','metric5')]
    row=Route();api=ctypes.WinDLL('iphlpapi')
    addr=lambda value: struct.unpack('<I',socket.inet_aton(value))[0]
    result=api.GetBestRoute(addr(host),addr(source),ctypes.byref(row))
    if result or row.next!=0: raise RuntimeError('No direct LAN route; configure Ethernet 192.168.8.100/24 without gateway')
    interface=ctypes.create_string_buffer(2048);struct.pack_into('<I',interface,512,row.index)
    if api.GetIfEntry(interface) or struct.unpack_from('<I',interface,516)[0]!=6:
        raise RuntimeError('Router route must use a dedicated Ethernet adapter')
    with socket.socket() as probe: probe.bind((source,0))

def usb_upload(port,components,log):
    from native_usb import upload
    with contextlib.redirect_stdout(log_text(log)):
        upload(port,components)

def usb_boot(image,log):
    from native_usb import boot
    with contextlib.redirect_stdout(log_text(log)):
        boot(image)

class log_text:
    def __init__(self,file): self.file=file
    def write(self,text): self.file.write(text.encode('utf-8'));return len(text)
    def flush(self): self.file.flush()


def _check_lan_linux(host, source):
    """The route to the router must leave through the interface that owns the pinned source address."""
    out = subprocess.run(['ip', '-4', '-o', 'route', 'get', host, 'from', source], capture_output=True, text=True, timeout=10)
    if out.returncode != 0 or ' dev ' not in out.stdout or ' via ' in out.stdout:
        raise RuntimeError('Pinned maintenance route is not direct through %s' % source)
    dev = out.stdout.split(' dev ', 1)[1].split()[0]
    addrs = subprocess.run(['ip', '-4', '-o', 'addr', 'show', 'dev', dev], capture_output=True, text=True, timeout=10).stdout
    if (' %s/' % source) not in addrs:
        raise RuntimeError('Pinned source address is not on the route interface')
    return True
