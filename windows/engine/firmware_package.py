"""Offline own4.14 native file release validation. No network or writes to device."""
import gzip
import hashlib
import json
import io
import zlib
import safety_state
import posixpath
import re
import tarfile
from pathlib import Path

FORMAT='b535-native-file-release-v1'
MODEL='Huawei B535-232a'
ROOTS=('/system/custom','/system/etc/autorun.sh','/system/etc/passwd','/online/hash-files-arm','/online/b535-launch.tar.gz','/online/b535-launch.sha','/online/forkop-state','/online/b535-chainload-20261029','/online/b535-own414-autostart','/online/b535-autonomous-lte-lab','/online/b535-clean-70564460','/online/b535-lte-nat-0711','/online/openwrt-standalone-4.14-v1','/app/webroot/openwrt-root.squashfs')
DIRECTORIES=frozenset(ROOTS)-{'/system/etc/autorun.sh','/system/etc/passwd','/online/hash-files-arm','/online/b535-launch.tar.gz','/online/b535-launch.sha','/app/webroot/openwrt-root.squashfs'}
LIMIT=512*1024*1024
# Release authorization is code-owned in approvals.json via safety_state.

class InvalidPackage(ValueError): pass

def reject():raise InvalidPackage('Native package rejected; installation blocked')
def unique(pairs):
    out={}
    for k,v in pairs:
        if k in out:reject()
        out[k]=v
    return out

def digest(data):return hashlib.sha256(data).hexdigest()
def hexhash(value):return isinstance(value,str) and re.fullmatch('[0-9a-f]{64}',value) is not None

def destination(name):
    if not isinstance(name,str) or not name or '\\' in name or '\x00' in name:reject()
    parts=name.split('/')
    if any(p in ('','.','..') for p in parts) or parts[0] not in ('system','online','webui') or len(parts)<2:reject()
    dest=('/app/webroot/'+ '/'.join(parts[1:])) if parts[0]=='webui' else '/'+name
    if not any(dest==r or (r in DIRECTORIES and dest.startswith(r+'/')) for r in ROOTS):reject()
    # passwd is changed locally by a reviewed backend, never cloned from payload.
    if dest=='/system/etc/passwd':reject()
    return dest

def validate(manifest_path, approved_sha256=None):
    try:
        path=Path(manifest_path)
        if path.is_symlink() or not 0<path.stat().st_size<=4*1024*1024:reject()
        raw=path.read_bytes(); mh=digest(raw)
        if approved_sha256 is not None and (not hexhash(approved_sha256) or mh!=approved_sha256):reject()
        m=json.loads(raw.decode('utf-8'),object_pairs_hook=unique)
        expected={'format':FORMAT,'model':MODEL,'release_id':'own414-20261209-r4','kernel_release':'4.14.280+','native_profile':'B535-232a-SP12-4.14.280+'}
        if not isinstance(m,dict) or not set(expected)|{'payload_sha256','files','managed_roots'} <= set(m) or set(m)-set(expected)-{'payload_sha256','files','managed_roots','finalized','status','provision_root_password_empty','retired_roots','root_squashfs_sha256','launch_sha256'}:reject()
        if any(m.get(k)!=v for k,v in expected.items()) or not hexhash(m['payload_sha256']):reject()
        if not isinstance(m['managed_roots'],list) or len(m['managed_roots'])!=len(ROOTS) or set(m['managed_roots'])!=set(ROOTS):reject()
        if type(m.get('finalized',False)) is not bool or not isinstance(m.get('status',''),str) or type(m.get('provision_root_password_empty',False)) is not bool:reject()
        files=m['files']
        if not isinstance(files,dict) or not files or len(files)>20000:reject()
        canonical=set()
        for name,spec in files.items():
            dest=destination(name)
            # Case collisions are unsafe when staged by a Windows filesystem.
            if dest.casefold() in canonical:reject()
            canonical.add(dest.casefold())
            if not isinstance(spec,dict) or type(spec.get('mode')) is not int or not 0<=spec['mode']<=0o777:reject()
            if spec.get('type')=='file':
                if set(spec)!={'type','mode','sha256','size'} or not hexhash(spec['sha256']) or type(spec['size']) is not int or not 0<=spec['size']<=LIMIT:reject()
            elif spec.get('type')=='symlink':
                if set(spec)!={'type','mode','target'} or not isinstance(spec['target'],str) or not spec['target'] or '\\' in spec['target'] or any(c in spec['target'] for c in ('\x00','\n','\r')):reject()
                target=spec['target']; resolved=posixpath.normpath(target if target.startswith('/') else posixpath.join(posixpath.dirname(dest),target))
                upper='/online/openwrt-standalone-4.14-v1/upper/'
                if target.startswith('/'):
                    if not dest.startswith(upper) or resolved!=target:reject()
                elif not any(resolved==r or (r in DIRECTORIES and resolved.startswith(r+'/')) for r in ROOTS) or resolved=='/system/etc/passwd':reject()
            else:reject()
        # No payload may descend through another payload symlink/file.
        for name in files:
            if any('/'.join(name.split('/')[:i]) in files for i in range(1,len(name.split('/')))):reject()
        payload=path.parent/'payload.tar.gz'
        if payload.is_symlink() or not 0<payload.stat().st_size<=LIMIT:reject()
        with payload.open('rb') as stream:
            h=hashlib.sha256()
            for block in iter(lambda:stream.read(1024*1024),b''):h.update(block)
            if h.hexdigest()!=m['payload_sha256']:reject()
            stream.seek(0);seen=set();dirs=set();directory_modes={};total=0
            with gzip.GzipFile(fileobj=stream) as gz:
                unpacked=gz.read(LIMIT+1024*1024+1)
                if len(unpacked)>LIMIT+1024*1024:reject()
            with tarfile.open(fileobj=io.BytesIO(unpacked),mode='r:') as tar:
                for entry in tar:
                    name=entry.name.rstrip('/') if entry.isdir() else entry.name
                    if entry.pax_headers:reject()
                    if entry.isdir():
                        if name in dirs or name in seen or entry.mode & ~0o777:reject()
                        if name not in ('system','online','webui','system/etc'):destination(name)
                        if any('/'.join(name.split('/')[:i]) in files for i in range(1,len(name.split('/')))):reject()
                        if any(p in ('','.','..') for p in name.split('/')) or '\\' in name or name.split('/')[0] not in ('system','online','webui'):reject()
                        dirs.add(name);directory_modes[name]=entry.mode;continue
                    destination(name)
                    if name in seen or name in dirs or name not in files:reject()
                    seen.add(name);s=files[name]
                    if entry.mode!=s['mode']:reject()
                    if s['type']=='file':
                        if not entry.isfile() or entry.size!=s['size']:reject()
                        total+=entry.size
                        if total>LIMIT:reject()
                        f=tar.extractfile(entry);h=hashlib.sha256()
                        for block in iter(lambda:f.read(1024*1024),b''):h.update(block)
                        if h.hexdigest()!=s['sha256']:reject()
                    elif not entry.issym() or entry.linkname!=s['target'] or entry.size!=0:reject()
                if seen!=set(files):reject()
                tail=unpacked[tar.offset:]
                if len(tail)<1024 or any(tail):reject()
        return {**expected,'manifest_sha256':mh,'payload_sha256':m['payload_sha256'],'file_count':len(files),'hashes_verified':True,
                'finalized':m.get('finalized',False),'status':m.get('status',''),'directory_modes':directory_modes,
                'release_approved':m.get('finalized') is True and safety_state.release_approved(mh,m['payload_sha256']),'destination_mapping':'system→/system; online→/online; webui→/app/webroot',
                'passwd_policy':'backup original; patch only local root empty password; preserve other accounts', 'app_kernel_nv':'untouched'}
    except InvalidPackage:raise
    except (OSError,ValueError,TypeError,KeyError,AttributeError,EOFError,tarfile.TarError,zlib.error):reject()

def plan(path,approved_sha256=None):
    package=validate(path,approved_sha256)
    blockers=[]
    if not package['finalized']:blockers.append('Release is not finalized')
    if not package['release_approved']:blockers.append('Exact release approval required')
    if not safety_state.reviewed():blockers.append('Reviewed recursive backend digest mismatch')
    if not safety_state.boundary():blockers.append('Exact write boundary approval required')
    # Offline package checks alone never prove a live device or a full backup.
    blockers.append('Live native preflight and matching verified backup required')
    return {'package':package,'offer_install':False,'raw_flash_allowed':False,
            'blockers':blockers,'backend_ready':safety_state.reviewed()}
