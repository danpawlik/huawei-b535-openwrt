import native_runtime
from operation_lock import exclusive_hardware
"""Read-only B535 NAND backups. Never flashes or erases; no third-party dependencies."""
import datetime,hashlib,json,os,pathlib,shlex,shutil,subprocess,tarfile,io,re
READER='/run/b535-read-nand'

from backup_validation import digest,validate_layout,verify_manifest_files,expected_file,MANIFEST,_plain_path,RISK_FORMAT,RISK_PARTS

def metadata(data):
 lines=[l.split('=',1)[1] for l in data.decode(errors='replace').splitlines() if l.startswith('B535_BACKUP_META=')]
 if len(lines)!=1:raise RuntimeError('Backup reader metadata missing/ambiguous')
 return json.loads(lines[0])

def device_identity(ssh,env):
 r=subprocess.run(ssh+['cat /sys/class/net/wlan0/address'],env=env,capture_output=True,timeout=30)
 mac=r.stdout.decode(errors='strict').strip().lower()
 if r.returncode or not re.fullmatch(r'(?:[0-9a-f]{2}:){5}[0-9a-f]{2}',mac) or mac in ['00:00:00:00:00:00','ff:ff:ff:ff:ff:ff'] or int(mac[:2],16)&1:raise RuntimeError('Cannot read a valid hardware identity; firmware writes forbidden')
 return {'kind':'wlan0-mac-sha256-v1','interface':'wlan0','mac_sha256':hashlib.sha256(mac.encode()).hexdigest()}


def capture_files(ssh,env,directory):
 directory=pathlib.Path(directory)
 snapshot=directory/'files-before.private.tar.gz'
 script="""set -e
set -- /system/etc/passwd /system/etc/autorun.sh
for item in /system/custom /online/forkop-state /online/b535-launch.sha /online/b535-own414-autostart /app/b535-openwrt /app/webroot/b535-openwrt; do
 [ ! -e "$item" ] || set -- "$@" "$item"
done
/system/bin/busybox tar -czf - "$@"
"""
 with snapshot.open('xb') as f:
  native_runtime.private_file(f)
  subprocess.run(ssh+[script],env=env,stdout=f,check=True,timeout=300)
  f.flush();os.fsync(f.fileno())
 command='if [ -d /owner ]; then cat /run/b535-usb-system/etc/passwd; else cat /system/etc/passwd; fi'
 actual=subprocess.check_output(ssh+[command],env=env,timeout=30)
 temp=snapshot.with_suffix('.repack')
 with tarfile.open(snapshot,'r:gz') as src,tarfile.open(temp,'w:gz') as dst:
  names=src.getnames()
  if 'system/etc/passwd' not in names or 'system/etc/autorun.sh' not in names:raise RuntimeError('Required original SYSTEM files missing from backup')
  for member in src:
   if member.name=='system/etc/passwd':member.size=len(actual);dst.addfile(member,io.BytesIO(actual))
   else:dst.addfile(member,src.extractfile(member) if member.isfile() else None)
 temp.chmod(0o600);temp.replace(snapshot)
 return {'file':snapshot.name,'sha256':digest(snapshot),'size':snapshot.stat().st_size,'contains_original_NAND_passwd':True}


@exclusive_hardware
def backup_all(ssh,env,directory,layout,mirror=None,risk=False):
 directory=pathlib.Path(directory)/'nand-backup';directory.mkdir(mode=0o700,parents=True,exist_ok=True);_plain_path(directory,directory=True);directory.chmod(0o700)
 layout=validate_layout(layout)
 current_identity=device_identity(ssh,env)
 manifest=directory/'backup-manifest.private.json'
 mirror=pathlib.Path(mirror)/'nand-backup' if mirror else None
 if mirror:
  mirror.mkdir(parents=True,exist_ok=True)
  _plain_path(mirror,directory=True)
  if mirror.resolve()==directory.resolve():raise RuntimeError('Backup mirror must be a separate directory')
 def save(report):
  temp=directory/'backup-manifest.private.json.tmp'
  with temp.open('w') as f:native_runtime.private_file(f);json.dump(report,f,indent=2);f.write('\n');f.flush();os.fsync(f.fileno())
  temp.replace(manifest)
 if manifest.exists():
  report=json.loads(expected_file(directory,MANIFEST,MANIFEST).read_text())
  if not isinstance(report,dict) or report.get('device_identity')!=current_identity:raise RuntimeError('Original backup device identity differs or is missing; refusing to reuse it')
  verify_manifest_files(report,directory,layout)
  r=subprocess.run(ssh+[READER+' --hash-only 8'],env=env,capture_output=True,timeout=120)
  if r.returncode:raise RuntimeError('Could not verify the device identity against the existing backup')
  anchor=metadata(r.stdout)
  prior=next(x for x in report['partitions'] if x['index']==8)
  if anchor['sha256']!=prior['sha256']:raise RuntimeError('OEMINFO differs from the original backup; refusing to reuse it for another device')
  if mirror:
   verify_manifest_files(report,mirror,layout)
  print('Original complete NAND backup reverified; preserved without overwriting.',flush=True)
  return report
 need=sum(layout[i]['size'] for i in RISK_PARTS) if risk else 268435456
 for base in [directory]+([mirror] if mirror else []):
  if shutil.disk_usage(base).free<need+64*1024*1024:raise RuntimeError('Not enough free space at the NAND backup destination')
 if any(directory.iterdir()):raise RuntimeError('NAND backup directory is not empty; refusing to overwrite')
 report={'device_identity':current_identity,'format':'B535-232a-SP12-readonly-partition-backup-v1','created_UTC':datetime.datetime.now(datetime.timezone.utc).isoformat(),'complete':False,'bytes_expected':268435456,'read_mode':'explicit 2048-byte pread; ECC-corrected main data','OOB_included':False,'atomic_snapshot':False,'consistency_note':'Live partition reads, not an atomic filesystem/NV snapshot. Do not blindly raw-flash mounted filesystems or another device.','partitions':[]}
 report['files_snapshot']=capture_files(ssh,env,directory)
 if risk:
  report.update(format=RISK_FORMAT,bytes_expected=need,risk_mode='owner skipped the full NAND backup; only oeminfo+webui kept')
 save(report)
 # OEMINFO first, then boot/NV and every remaining partition. Never write to a device.
 ordered=[layout[8]]+[x for x in layout if x['index']!=8 and (not risk or x['index'] in RISK_PARTS)]
 for row in ordered:
  name='mtd%02d-%s.bin'%(row['index'],row['name']);target=directory/name;partial=directory/(name+'.partial')
  print('Backup %s (%d KiB)'%(row['name'],row['size']//1024),flush=True)
  try:
   with partial.open('xb') as f:
    native_runtime.private_file(f)
    r=subprocess.run(ssh+[READER+' --partition '+str(row['index'])],env=env,stdout=f,stderr=subprocess.PIPE,timeout=300)
    f.flush();os.fsync(f.fileno())
   if r.returncode:raise RuntimeError('NAND reader failed for '+row['name']+': '+r.stderr.decode(errors='replace')[-600:])
   meta=metadata(r.stderr)
   for key in ['index','name','offset','size']:
    if meta[key]!=row[key]:raise RuntimeError('Backup geometry mismatch: '+row['name'])
   if meta['failed_delta'] or partial.stat().st_size!=row['size'] or digest(partial)!=meta['sha256']:raise RuntimeError('Backup size/hash/ECC verification failed: '+row['name'])
   partial.replace(target);meta['file']=name;meta['verified']=True
   report['partitions'].append(meta);save(report)
  except BaseException:
   report['failed_partition']=row['name'];save(report);raise
 if mirror:
  for entry in [report['files_snapshot']]+report['partitions']:
   dst=mirror/entry['file']
   if dst.exists():raise RuntimeError('Refusing to overwrite backup mirror: '+str(dst))
   temp=dst.with_suffix('.bin.partial');shutil.copyfile(directory/entry['file'],temp)
   with temp.open('r+b') as f:os.fsync(f.fileno())
   if temp.stat().st_size!=entry['size'] or digest(temp)!=entry['sha256']:raise RuntimeError('Windows backup mirror verification failed: '+entry['file'])
   temp.replace(dst)
  report['mirror_verified_before_firmware_writes']=True
 report['complete']=True;report['bytes_saved']=sum(x['size'] for x in report['partitions'])
 verify_manifest_files(report,directory,layout)
 save(report)
 if mirror:shutil.copyfile(manifest,mirror/manifest.name)
 if risk:
  print('RISK MODE: minimal backup verified (oeminfo+webui only); other partitions NOT backed up',flush=True)
  return report
 print('NAND BACKUP VERIFIED: 29 partitions, 256MiB, host/device SHA256 match'+(' + Windows mirror verified' if mirror else ''),flush=True)
 return report
