"""Code-owned approvals and private session state, never request proof booleans."""
import csv,hashlib,json,os,re,stat,subprocess
from pathlib import Path
HERE=Path(__file__).resolve().parent
CORE=HERE/'core'
def tree_digest(root=CORE):
 h=hashlib.sha256()
 for p in sorted(root.rglob('*'),key=lambda q:q.relative_to(root).as_posix()):
  if '__pycache__' in p.parts or p.suffix in ('.pyc','.log'):continue
  if p.is_symlink():raise ValueError('Unsafe core link')
  if p.is_file():h.update(p.relative_to(root).as_posix().encode()+b'\0'+hashlib.sha256(p.read_bytes()).digest())
 return h.hexdigest()
def approvals():
 try:return json.loads((HERE/'approvals.json').read_text())
 except (OSError,ValueError):return {}
def reviewed():return approvals().get('reviewed_core_sha256')==tree_digest()
def boundary():return reviewed() and approvals().get('write_boundary_core_sha256')==tree_digest()
def release_approved(mh,ph):return [mh,ph] in approvals().get('release_pairs',[])
def plain(path):
 p=Path(path).absolute()
 for c in [*reversed(p.parents),p]:
  if not c.exists():continue
  s=c.lstat()
  if stat.S_ISLNK(s.st_mode) or getattr(s,'st_file_attributes',0)&0x400:raise ValueError('Unsafe private path')
 return p
def protect(path):
 p=plain(path);p.mkdir(parents=True,exist_ok=True)
 if os.name=='nt':
  sid=next(csv.reader([subprocess.check_output(['whoami.exe','/user','/fo','csv','/nh'],text=True).strip()]))[1]
  if not sid.startswith('S-1-5-'):raise ValueError('Identity unavailable')
  subprocess.run(['icacls.exe',str(p),'/inheritance:r','/grant:r','*'+sid+':(OI)(CI)F','*S-1-5-18:(OI)(CI)F'],check=False,capture_output=True)
 else:p.chmod(0o700)
 return p
def session_dir(token):
 if not isinstance(token,str) or not re.fullmatch('[0-9a-f]{32}',token):raise ValueError('Invalid session')
 base=Path(__file__).resolve().parents[1]/'backup'
 found=sorted(base.glob('*_'+token)) if base.is_dir() else []
 if found:return plain(found[0])
 legacy=Path(os.environ.get('LOCALAPPDATA',''))/'B535Native/private-sessions'/token
 if os.environ.get('LOCALAPPDATA') and legacy.is_dir():return plain(legacy)
 import time
 return plain(base/(time.strftime('%Y-%m-%d_%H-%M')+'_'+token))
def load(token):return json.loads((session_dir(token)/'state.json').read_text())
def save(token,state):
 p=protect(session_dir(token));tmp=p/'state.next';tmp.write_text(json.dumps(state));
 if os.name!='nt':tmp.chmod(0o600)
 tmp.replace(p/'state.json')
def binding(value):
 return isinstance(value,dict) and all(isinstance(value.get(k),str) and re.fullmatch('[0-9a-f]{64}',value[k]) for k in ('mac_sha256','oeminfo_sha256'))
def route(state):
 pre=state.get('profile',{});backup=state.get('backup_device')
 if not binding(pre.get('device')) or not binding(backup) or any(pre['device'][k]!=backup[k] for k in ('mac_sha256','oeminfo_sha256')):return None
 if pre.get('prepared_layout') is True:return 'prepared'
 if pre.get('prepared_layout') is False and pre.get('factory_supported') is True:return 'factory'
 return None
def eligible(package,state):
 return bool(package and package.get('finalized') is True and release_approved(package.get('manifest_sha256'),package.get('payload_sha256')) and state.get('owner') is True and state.get('core_sha256')==tree_digest() and boundary() and route(state))
