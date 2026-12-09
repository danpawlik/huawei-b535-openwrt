"""Read-only validation of an original protected restore job against NEW RAM identity.
No old journal/backup/state is changed. Only caller's new session stores the binding.
"""
import csv,ctypes,hashlib,json,os,re,subprocess,sys
from pathlib import Path
import safety_state as safety
sys.path.insert(0,str(safety.CORE))
import native_file_release as core
import backup_validation as rawcheck

def private_acl(path,protected=False):
    path=safety.plain(path)
    if os.name!='nt':
        st=path.stat()
        if st.st_uid!=os.getuid() or st.st_mode & 0o077:raise ValueError('Backup is not private')
        return
    # Read the real DACL; never reset/modify the old job's permissions.
    import ctypes.wintypes as w
    adv=ctypes.WinDLL('advapi32',use_last_error=True);kernel=ctypes.WinDLL('kernel32',use_last_error=True)
    adv.GetNamedSecurityInfoW.argtypes=[w.LPWSTR,w.DWORD,w.DWORD,ctypes.c_void_p,ctypes.c_void_p,ctypes.POINTER(ctypes.c_void_p),ctypes.c_void_p,ctypes.POINTER(ctypes.c_void_p)]
    adv.GetNamedSecurityInfoW.restype=w.DWORD
    adv.GetAce.argtypes=[ctypes.c_void_p,w.DWORD,ctypes.POINTER(ctypes.c_void_p)];adv.GetAce.restype=w.BOOL
    adv.ConvertSidToStringSidW.argtypes=[ctypes.c_void_p,ctypes.POINTER(w.LPWSTR)];adv.ConvertSidToStringSidW.restype=w.BOOL
    adv.GetSecurityDescriptorControl.argtypes=[ctypes.c_void_p,ctypes.POINTER(w.WORD),ctypes.POINTER(w.DWORD)];adv.GetSecurityDescriptorControl.restype=w.BOOL
    kernel.LocalFree.argtypes=[ctypes.c_void_p];kernel.LocalFree.restype=ctypes.c_void_p
    current=next(csv.reader([subprocess.check_output(['whoami.exe','/user','/fo','csv','/nh'],text=True).strip()]))[1]
    if not current.startswith('S-1-5-'):raise ValueError('User unavailable')
    acl=ctypes.c_void_p();sd=ctypes.c_void_p()
    if adv.GetNamedSecurityInfoW(str(path),1,4,None,None,ctypes.byref(acl),None,ctypes.byref(sd)):raise ValueError('Cannot inspect private ACL')
    try:
        if not acl.value:raise ValueError('Public backup ACL')
        control=w.WORD();revision=w.DWORD()
        if not adv.GetSecurityDescriptorControl(sd,ctypes.byref(control),ctypes.byref(revision)) or (protected and not control.value&0x1000):raise ValueError('Unprotected backup ACL')
        count=ctypes.c_ushort.from_address(acl.value+4).value;seen=set()
        for i in range(count):
            ace=ctypes.c_void_p()
            if not adv.GetAce(acl,i,ctypes.byref(ace)):raise ValueError('Invalid ACL')
            kind=ctypes.c_ubyte.from_address(ace.value).value
            if kind==1:continue # deny ACE cannot grant public access
            if kind!=0:raise ValueError('Unsupported private ACL')
            text=w.LPWSTR()
            if not adv.ConvertSidToStringSidW(ctypes.c_void_p(ace.value+8),ctypes.byref(text)):raise ValueError('Invalid private SID')
            try:principal=text.value
            finally:kernel.LocalFree(ctypes.cast(text,ctypes.c_void_p))
            if principal not in (current,'S-1-5-18'):raise ValueError('Backup grants other principals')
            seen.add(principal)
        if not {current,'S-1-5-18'}<=seen:raise ValueError('Private ACL incomplete')
    finally:kernel.LocalFree(sd)

def canonical_source(token):
    root=safety.session_dir(token)
    private_acl(root,protected=True)
    state_path=safety.plain(root/'state.json');private_acl(state_path)
    state=json.loads(state_path.read_text())
    report=root/'recovery';raw=report/'nand-backup'
    if state.get('session_id')!=token or Path(state.get('report',''))!=report or Path(state.get('backup',''))!=raw:raise ValueError('Moved or foreign source job')
    private_acl(report,protected=True)
    for p in report.rglob('*'):private_acl(p)
    return report,raw

def verify(token,device):
    if not safety.binding(device):raise ValueError('Missing actual RAM device identity')
    report,raw=canonical_source(token)
    journal=core._load_journal(report)
    if not journal or not journal.get('snapshot_index_sha256'):raise ValueError('Missing original job')
    keys=('mac_sha256','oeminfo_sha256')
    if any(journal['binding'][k]!=device[k] for k in keys):raise ValueError('Foreign RAM device')
    path=rawcheck._plain_path(raw/rawcheck.MANIFEST)
    manifest=json.loads(path.read_text())
    rows=rawcheck.verify_manifest_files(manifest,raw,core.bundled_layout())
    if next(row for row in rows if row['name']=='webui').get('bad_block_offsets')!=[]:raise ValueError('Unsupported WEBUI backup')
    identity=manifest.get('device_identity',{})
    oem=next(row for row in rows if row['name']=='oeminfo')
    if identity.get('kind')!='wlan0-mac-sha256-v1' or identity.get('mac_sha256')!=device['mac_sha256'] or oem['sha256']!=device['oeminfo_sha256']:raise ValueError('Raw backup binding mismatch')
    core._load_snapshot(report,journal) # verifies index, every exact root blob and all logical bytes
    hashes={}
    for p in [report/'native-file-journal.json',path,report/'private-managed'/journal['job']/'index.json']:
        hashes[p.relative_to(report).as_posix()]=hashlib.sha256(p.read_bytes()).hexdigest()
    return {'source_session_id':token,'report':str(report),'backup':str(raw),'job':journal['job'],
            'device':{k:device[k] for k in keys},'source_hashes':hashes}

def bind(state,source_token):
    if source_token==state.get('session_id'):raise ValueError('Restore requires a new verified RAM session')
    if state.get('owner') is not True or state.get('core_sha256')!=safety.tree_digest():raise ValueError('Unverified RAM session')
    proof=verify(source_token,state.get('profile',{}).get('device'))
    state['restore_binding']=proof
    return proof

def restore_arguments(state):
    old=state.get('restore_binding')
    if not old:raise ValueError('Original restore job not verified')
    verified=verify(old['source_session_id'],state.get('profile',{}).get('device'))
    if verified!=old:raise ValueError('Original job changed since verification')
    rebound=dict(state) # transport remains NEW; only data paths come from old job
    rebound['report']=verified['report'];rebound['backup']=verified['backup']
    return rebound
