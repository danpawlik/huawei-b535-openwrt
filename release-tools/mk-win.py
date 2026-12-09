#!/usr/bin/env python3
"""r3 Windows kit: r2 EXE + Windows Python runtime (unchanged) + r3 engine + r3 firmware.

The EXE only launches runtime\\python.exe engine\\native_ui.py and preselects firmware\\manifest.json,
so nothing inside it has to change. Authorization stays code-owned in engine/approvals.json.
"""
import hashlib, json, shutil, sys, zipfile
sys.dont_write_bytecode = True
from pathlib import Path

W = Path(__file__).resolve().parent
R2 = W / 'win/r2/Huawei-B535-232a-OpenWrt-4.14'
NAME = 'Huawei-B535-232a-OpenWrt-4.14-r4'
OUT = W / 'win' / NAME
H = lambda b: hashlib.sha256(b).hexdigest()

shutil.rmtree(OUT, ignore_errors=True)
OUT.mkdir(parents=True)
shutil.copy2(W / 'win/ui/out/B535-Installer.exe', OUT)  # new r3 UI (win/ui, .NET 8 WinForms)
shutil.copytree(R2 / 'runtime', OUT / 'runtime')
shutil.copytree(W / 'engine', OUT / 'engine', ignore=shutil.ignore_patterns('__pycache__', '*.pyc'))
shutil.copytree(W / 'release', OUT / 'firmware')
shutil.copytree(W / 'win/drivers', OUT / 'drivers')
(OUT / 'tools').mkdir()
for f in (W / 'win/extra').iterdir():
    t = f.read_bytes()
    if f.suffix == '.py':
        t = t.replace(b"here = Path(__file__).resolve().parent\n", b"here = Path(__file__).resolve().parent.parent\n")
    if f.suffix == '.bat':
        t = t.replace(b'runtime\\python.exe ', b'..\\runtime\\python.exe ')
    (OUT / 'tools' / f.name).write_bytes(t)
E = OUT / 'engine'


def patch(p, pairs):
    s = p.read_text()
    for a, b in pairs:
        assert s.count(a) == 1, (p.name, a[:60])
        s = s.replace(a, b)
    p.write_text(s)


import importlib.util
spec = importlib.util.spec_from_file_location('eng', W / 'engine/core/native_file_release.py')
eng = importlib.util.module_from_spec(spec); sys.path.insert(0, str(W / 'engine/core')); spec.loader.exec_module(eng)

# GUI-side offline package validator: r3 release id and the extra informational manifest keys
patch(E / 'firmware_package.py', [
    ("'release_id':'own414-20261111'", "'release_id':%r" % eng.RELEASE_ID),
    ("set(m)-set(expected)-{'payload_sha256','files','managed_roots','finalized','status','provision_root_password_empty'}",
     "set(m)-set(expected)-{'payload_sha256','files','managed_roots','finalized','status','provision_root_password_empty','retired_roots','root_squashfs_sha256','launch_sha256'}"),
])
# Risk mode for the GUI (the EXE has no button for it): a file next to the EXE, containing the word
# RISK, turns "Сделать бэкап" into the minimal backup (oeminfo + webui only).
patch(E / 'backend_bridge.py', [
    (" if command!='preflight':argv+=['--report-dir',state['report'],'--raw-backup-dir',state['backup']]",
     " if command!='preflight':argv+=['--report-dir',state['report'],'--raw-backup-dir',state['backup']]\n"
     " if command=='backup' and risk_requested():argv+=['--risk-minimal-backup']"),
    ("def cli_arguments(command,state,manifest=None):",
     "def risk_requested():\n"
     " f=Path(__file__).resolve().parent.parent/'RISK-MINIMAL-BACKUP.txt'\n"
     " try:return f.is_file() and not f.is_symlink() and f.read_text(encoding='utf-8-sig').strip().upper()=='RISK'\n"
     " except (OSError,UnicodeError):return False\n"
     "def cli_arguments(command,state,manifest=None):"),
])

# reviewed list of core files, then the code-owned approvals (core digest + exact release pair)
core = E / 'core'
lines = []
for p in sorted(core.rglob('*')):
    if p.is_file() and p.name != 'SHA256SUMS.reviewed' and 'usb-assets' not in p.parts:
        lines.append('%s  %s' % (H(p.read_bytes()), p.relative_to(core).as_posix()))
(core / 'SHA256SUMS.reviewed').write_text('\n'.join(lines) + '\n')
# The r2 EXE accepts only its own release token in UI results. Validate the real release
# here (r2 or r3) and hand the EXE the token it understands; the engine checks the package itself.
patch(E / 'progress_protocol.py', [
    ("if not isinstance(p,dict) or p.get('release_id')!='own414-20261111' or",
     "if not isinstance(p,dict) or p.get('release_id') not in ('own414-20261111',%r) or" % eng.RELEASE_ID),
])
# The EXE can show only fixed phrases; keep the real reason in a file next to it.
patch(E / 'usb_worker.py', [
    ("""except Exception:
 print(json.dumps({'ok':False}),flush=True);raise SystemExit(2)""",
     """except Exception as exc:
 try:(Path(__file__).resolve().parents[1]/'B535-last-error.txt').write_text('USB prepare: '+type(exc).__name__+': '+str(exc)+'\\n',encoding='utf-8')
 except OSError:pass
 print(json.dumps({'ok':False}),flush=True);raise SystemExit(2)"""),
])
patch(E / 'backend_bridge.py', [
    (""" if len(records)!=1:raise ValueError('Invalid CLI result count')""",
     """ if len(records)!=1:
  try:(Path(__file__).resolve().parents[1]/'B535-last-error.txt').write_text(command+': '+'\\n'.join((result.stderr or '').strip().splitlines()[-3:])+'\\n',encoding='utf-8')
  except Exception:pass
  raise ValueError('Invalid CLI result count')"""),
    (""" if result.returncode or not isinstance(body,dict) or body.get('ok') is not True or body.get('command')!=command or body.get('applied') is not True:raise ValueError('CLI failure')""",
     """ if result.returncode or not isinstance(body,dict) or body.get('ok') is not True or body.get('command')!=command or body.get('applied') is not True:
  try:
   err=(body.get('error') if isinstance(body,dict) else None) or (result.stderr or '').strip().splitlines()[-1:]
   (Path(__file__).resolve().parents[1]/'B535-last-error.txt').write_text(command+': '+str(err)+'\\n',encoding='utf-8')
  except Exception:pass
  raise ValueError('CLI failure')"""),
])
# New UI support. Sessions (RAM keys, NAND backup, journals) live next to the program in
# backup\<date>_<session>; ACL tightening is best effort (the folder may be on a share).
patch(E / 'safety_state.py', [
    (""" return plain(Path(os.environ['LOCALAPPDATA'])/'B535Native/private-sessions'/token)""",
     """ base=Path(__file__).resolve().parents[1]/'backup'
 found=sorted(base.glob('*_'+token)) if base.is_dir() else []
 if found:return plain(found[0])
 legacy=Path(os.environ.get('LOCALAPPDATA',''))/'B535Native/private-sessions'/token
 if os.environ.get('LOCALAPPDATA') and legacy.is_dir():return plain(legacy)
 import time
 return plain(base/(time.strftime('%Y-%m-%d_%H-%M')+'_'+token))"""),
    ("""  subprocess.run(['icacls.exe',str(p),'/inheritance:r','/grant:r','*'+sid+':(OI)(CI)F','*S-1-5-18:(OI)(CI)F'],check=True,capture_output=True)""",
     """  subprocess.run(['icacls.exe',str(p),'/inheritance:r','/grant:r','*'+sid+':(OI)(CI)F','*S-1-5-18:(OI)(CI)F'],check=False,capture_output=True)"""),
])
# Minimal backup chosen in the UI per request (the RISK file still works).
patch(E / 'backend_bridge.py', [
    (""" if command=='backup' and risk_requested():argv+=['--risk-minimal-backup']""",
     """ if command=='backup' and (risk_requested() or state.get('minimal_backup') is True):argv+=['--risk-minimal-backup']"""),
    (""" call_state=restore_binding.restore_arguments(state) if command=='restore' else state""",
     """ if command=='backup':state['minimal_backup']=request.get('minimal_backup') is True
 call_state=restore_binding.restore_arguments(state) if command=='restore' else state"""),
    ("""  if body=={'event':'boot_release_required'} and not requested:
   requested=True;print(json.dumps({'event':'boot_release_required'}),flush=True)""",
     """  if body=={'event':'boot_release_required'} and not requested:
   requested=True;print(json.dumps({'event':'boot_release_required'}),flush=True)
  elif isinstance(body,dict) and body.get('event')=='stage' and body.get('stage') in STAGES:
   print(json.dumps({'event':'stage','stage':body['stage']}),flush=True)"""),
    ("""def boot(request):""",
     """STAGES=('rom_found','rom_upload','fastboot_found','ram_image','waiting_lan','lan_up')
def boot(request):"""),
])
patch(E / 'progress_protocol.py', [
    ("""                if len(records)<2:records.append(value)""",
     """                if isinstance(value,dict) and value.get('event')=='stage' and value.get('stage') in ('rom_found','rom_upload','fastboot_found','ram_image','waiting_lan','lan_up'):
                    event('stage',stage=value['stage']);continue
                if len(records)<2:records.append(value)"""),
])
# Stage reporting from the USB worker (wraps the runtime hooks; behaviour unchanged).
patch(E / 'usb_worker.py', [
    ("""usb._wait=observed""",
     """usb._wait=observed
def _stage(name):print(json.dumps({'event':'stage','stage':name}),flush=True)
_R=usb.WindowsRuntime
_ports,_upload,_boot,_lan=_R.rom_ports,_R.usb_upload,_R.usb_boot,_R.check_lan
_seen={'lan':False}
def rom_ports(self):
 p=_ports(self)
 if p:_stage('rom_found')
 return p
def usb_upload(self,*a):
 _stage('rom_upload');return _upload(self,*a)
def usb_boot(self,*a):
 _stage('fastboot_found');_stage('ram_image');return _boot(self,*a)
def check_lan(self,*a):
 if not _seen['lan']:_seen['lan']=True;_stage('waiting_lan')
 r=_lan(self,*a);_stage('lan_up');return r
_R.rom_ports,_R.usb_upload,_R.usb_boot,_R.check_lan=rom_ports,usb_upload,usb_boot,check_lan"""),
])
# Windows Path ordering is case-insensitive; hash in an explicit, OS-independent order.
patch(E / 'safety_state.py', [(" for p in sorted(root.rglob('*')):", " for p in sorted(root.rglob('*'),key=lambda q:q.relative_to(root).as_posix()):")])
sys.path.insert(0, str(E))
spec = importlib.util.spec_from_file_location('safety_state_r3', E / 'safety_state.py')
ss = importlib.util.module_from_spec(spec); spec.loader.exec_module(ss)
digest = ss.tree_digest(core)
man = (OUT / 'firmware/manifest.json').read_bytes()
m = json.loads(man)
approvals = {
    'schema': 1, 'reviewed_core_sha256': digest, 'allow_readonly': True, 'write_boundary_core_sha256': digest,
    'release_pairs': [[H(man), m['payload_sha256']]],
    'scope': 'Huawei B535-232a SP12 original29; zero bad WEBUI blocks; r4 single-image launch chain',
    'authorization': 'r4 09.12.2026: engine adapted by mk-engine.py (Codex text review applied), host fault-injection '
                     'tests at every mutation point. Not yet installed on hardware; Windows GUI not physically tested.',
}
(E / 'approvals.json').write_text(json.dumps(approvals, indent=2) + '\n')
(OUT / 'release-status.json').write_text(json.dumps({
    'finalized': True, 'release_id': eng.RELEASE_ID, 'release_pair': approvals['release_pairs'][0],
    'core_sha256': digest, 'root_squashfs_sha256': m['root_squashfs_sha256'], 'launch_sha256': m['launch_sha256'],
    'windows_gui_physically_tested': False, 'hardware_installed': False,
    'scope': approvals['scope']}, indent=2) + '\n')
shutil.copy2(W / 'win/README-RU-r3.txt', OUT / 'README-RU.txt')
files = {p.relative_to(OUT).as_posix(): H(p.read_bytes()) for p in sorted(OUT.rglob('*'))
         if p.is_file() and not p.relative_to(OUT).as_posix().startswith('runtime/')}
(OUT / 'files-sha256.json').write_text(json.dumps(files, indent=1) + '\n')

z = W / 'win' / (NAME.removesuffix('-r4') + '-Windows-20261209-r4.zip')
z.unlink(missing_ok=True)
with zipfile.ZipFile(z, 'w', zipfile.ZIP_DEFLATED, compresslevel=6) as zf:
    for p in sorted(OUT.rglob('*')):
        if p.is_file():
            zf.write(p, (NAME + '/' + p.relative_to(OUT).as_posix()))
print('kit', OUT, '\nzip', z, z.stat().st_size, H(z.read_bytes()))
print('core', digest, 'manifest', H(man), 'payload', m['payload_sha256'])
