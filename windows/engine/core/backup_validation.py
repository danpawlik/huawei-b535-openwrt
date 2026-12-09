"""Shared offline validation for complete, device-specific NAND backup files."""
import hashlib,json,pathlib,re,stat
HERE=pathlib.Path(__file__).resolve().parent
NAND_BYTES=268435456
FORMAT='B535-232a-SP12-readonly-partition-backup-v1'
# r3 risk mode: owner chose to skip the full 256MiB backup; only the partitions the installer
# erases (webui) or binds to (oeminfo) are kept. Never accepted for raw restore of other partitions.
RISK_FORMAT='B535-232a-SP12-risk-minimal-backup-v1'
RISK_PARTS=(8, 25)
SNAPSHOT='files-before.private.tar.gz'
MANIFEST='backup-manifest.private.json'

def digest(p):
 h=hashlib.sha256()
 with pathlib.Path(p).open('rb') as f:
  for b in iter(lambda:f.read(1024*1024),b''):h.update(b)
 return h.hexdigest()

def _plain_path(path,directory=False):
 """Reject symlinks and Windows reparse points, including parent junctions."""
 p=pathlib.Path(path).absolute()
 for component in [*reversed(p.parents),p]:
  info=component.lstat()
  if stat.S_ISLNK(info.st_mode) or getattr(info,'st_file_attributes',0)&0x400:
   raise RuntimeError('Backup path contains a symlink or Windows reparse point: '+str(component))
 info=p.lstat()
 if not (stat.S_ISDIR(info.st_mode) if directory else stat.S_ISREG(info.st_mode)):
  raise RuntimeError('Backup path is not a regular '+('directory: ' if directory else 'file: ')+str(p))
 return p

def expected_file(base,name,expected):
 if not isinstance(name,str) or not re.fullmatch(r'[A-Za-z0-9._-]+',name) or name!=expected:
  raise RuntimeError('Unexpected or unsafe backup filename: '+str(name))
 return _plain_path(_plain_path(base,directory=True)/name)

def validate_layout(layout):
 """The supplied table must exactly match the bundled full SP12 geometry."""
 wanted=json.loads((HERE/'nand-layout.json').read_text())
 def checked(rows):
  if not isinstance(rows,list) or len(rows)!=29:
   raise RuntimeError('Expected all 29 NAND partition layout entries')
  for r in rows:
   if not isinstance(r,dict) or any(type(r.get(k)) is not int for k in ['index','offset','size']) or not isinstance(r.get('name'),str):
    raise RuntimeError('NAND layout metadata missing or invalid')
  rows=sorted(rows,key=lambda r:r['index'])
  if [r['index'] for r in rows]!=list(range(29)):
   raise RuntimeError('NAND partition indices must be unique and cover 0 through 28')
  offset=0
  for r in rows:
   if r['offset']!=offset or r['size']<=0 or r['size']%2048 or not re.fullmatch(r'[A-Za-z0-9_]+',r['name']):
    raise RuntimeError('Unsafe or incomplete NAND partition geometry')
   offset+=r['size']
  if offset!=NAND_BYTES:raise RuntimeError('Expected exactly 256MiB NAND data')
  return rows
 rows=checked(layout);wanted=checked(wanted)
 if any(any(row[k]!=original[k] for k in ['index','name','offset','size']) for row,original in zip(rows,wanted)):
  raise RuntimeError('NAND layout does not match the bundled SP12 geometry')
 return rows

def verify_entry(entry,base,expected):
 if not isinstance(entry,dict) or type(entry.get('size')) is not int or entry['size']<0 or not isinstance(entry.get('sha256'),str) or not re.fullmatch(r'[0-9a-f]{64}',entry['sha256']):
  raise RuntimeError('Backup file size/hash metadata missing or invalid')
 p=expected_file(base,entry.get('file'),expected)
 if p.stat().st_size!=entry['size'] or digest(p)!=entry['sha256']:
  raise RuntimeError('Backup file size/checksum mismatch: '+expected)
 return p

def validate_manifest(report,layout,restore=False):
 layout=validate_layout(layout)
 if isinstance(report,dict) and report.get('format')==RISK_FORMAT:
  return _validate_risk(report,layout,restore)
 if not isinstance(report,dict) or report.get('format')!=FORMAT or report.get('complete') is not True or type(report.get('bytes_saved')) is not int or report['bytes_saved']!=NAND_BYTES:
  raise RuntimeError('Selected backup is incomplete or unsupported')
 rows=report.get('partitions')
 if not isinstance(rows,list) or len(rows)!=29 or any(not isinstance(r,dict) or type(r.get('index')) is not int for r in rows):
  raise RuntimeError('Backup must contain all 29 uniquely indexed partitions')
 rows=sorted(rows,key=lambda r:r['index'])
 if [r['index'] for r in rows]!=list(range(29)):
  raise RuntimeError('Backup partition indices must be unique and cover 0 through 28')
 for row,wanted in zip(rows,layout):
  if any(type(row.get(k)) is not type(wanted[k]) or row[k]!=wanted[k] for k in ['index','name','offset','size']) or type(row.get('failed_delta')) is not int or row['failed_delta']!=0:
   raise RuntimeError('Backup layout/ECC metadata rejected for partition '+str(wanted['index']))
  expected='mtd%02d-%s.bin'%(wanted['index'],wanted['name'])
  if row.get('file')!=expected:raise RuntimeError('Unexpected backup partition filename: '+str(row.get('file')))
 snapshot=report.get('files_snapshot')
 if not isinstance(snapshot,dict) or snapshot.get('file')!=SNAPSHOT:
  raise RuntimeError('Backup lacks the required original file snapshot')
 if restore and rows[24].get('bad_block_offsets')!=[]:
  raise RuntimeError('Automatic APP restoration requires explicit empty bad_block_offsets')
 return rows

def _validate_risk(report,layout,restore):
 if restore:raise RuntimeError('Risk-mode minimal backup cannot drive a full raw NAND restore')
 layout=validate_layout(layout)
 rows=report.get('partitions')
 if report.get('complete') is not True or not isinstance(rows,list) or sorted(r.get('index') for r in rows if isinstance(r,dict))!=sorted(RISK_PARTS) or len(rows)!=len(RISK_PARTS):
  raise RuntimeError('Risk-mode backup must contain exactly the oeminfo and webui partitions')
 rows=sorted(rows,key=lambda r:r['index'])
 for row in rows:
  wanted=layout[row['index']]
  if any(type(row.get(k)) is not type(wanted[k]) or row[k]!=wanted[k] for k in ['index','name','offset','size']) or type(row.get('failed_delta')) is not int or row['failed_delta']!=0:
   raise RuntimeError('Backup layout/ECC metadata rejected for partition '+str(wanted['index']))
  if row.get('file')!='mtd%02d-%s.bin'%(wanted['index'],wanted['name']):raise RuntimeError('Unexpected backup partition filename')
 if report.get('bytes_saved')!=sum(r['size'] for r in rows):raise RuntimeError('Risk-mode backup size mismatch')
 snapshot=report.get('files_snapshot')
 if not isinstance(snapshot,dict) or snapshot.get('file')!=SNAPSHOT:
  raise RuntimeError('Backup lacks the required original file snapshot')
 return rows

def verify_manifest_files(report,base,layout,restore=False):
 rows=validate_manifest(report,layout,restore=restore)
 verify_entry(report['files_snapshot'],base,SNAPSHOT)
 for row in rows:verify_entry(row,base,'mtd%02d-%s.bin'%(row['index'],row['name']))
 if report.get('format')==RISK_FORMAT:return rows
 return rows
