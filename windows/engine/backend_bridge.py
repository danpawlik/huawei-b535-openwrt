"""Frozen CLI adapter; CLI owns hardware lease. No outer hardware mutex."""
import ast,json,os,subprocess,sys,threading
from pathlib import Path
import safety_state as safety
import restore_binding
CORE=safety.CORE
# approvals.json is the sole code-owned authorization source.
toolchain_digest=safety.tree_digest

def commands():
 try:
  for n in ast.walk(ast.parse((CORE/'native_file_cli.py').read_text())):
   if isinstance(n,ast.Call) and n.args and isinstance(n.args[0],ast.Constant) and n.args[0].value=='command':
    for k in n.keywords:
     if k.arg=='choices':return set(ast.literal_eval(k.value))
 except (OSError,ValueError,SyntaxError):pass
 return set()
def status():return {'present':bool(commands()),'commands':sorted(commands()),'reviewed':safety.reviewed()}
def run_cli(argv,runner=subprocess.run):
 code="import runpy,sys;sys.path.insert(0,sys.argv[1]);sys.argv=sys.argv[2:];runpy.run_path(sys.argv[0],run_name='__main__')"
 return runner([sys.executable,'-I','-c',code,str(CORE),str(CORE/'native_file_cli.py'),*argv],capture_output=True,text=True,timeout=None if '--apply' in argv else 3600)
def offline_validate(release_dir):return run_cli(['validate','--release-dir',str(release_dir)]).returncode==0
def parsed(result,command):
 records=[]
 for line in result.stdout.splitlines():
  try:value=json.loads(line)
  except ValueError:continue
  if isinstance(value,dict) and value.get('command')==command:records.append(value)
 if len(records)!=1:
  try:(Path(__file__).resolve().parents[1]/'B535-last-error.txt').write_text(command+': '+'\n'.join((result.stderr or '').strip().splitlines()[-3:])+'\n',encoding='utf-8')
  except Exception:pass
  raise ValueError('Invalid CLI result count')
 body=records[0]
 if result.returncode or not isinstance(body,dict) or body.get('ok') is not True or body.get('command')!=command or body.get('applied') is not True:
  try:
   err=(body.get('error') if isinstance(body,dict) else None) or (result.stderr or '').strip().splitlines()[-1:]
   (Path(__file__).resolve().parents[1]/'B535-last-error.txt').write_text(command+': '+str(err)+'\n',encoding='utf-8')
  except Exception:pass
  raise ValueError('CLI failure')
 return body
STAGES=('rom_found','rom_upload','fastboot_found','ram_image','waiting_lan','lan_up')
def boot(request):
 if not safety.reviewed() or not safety.approvals().get('allow_readonly') or os.name!='nt':return {'ok':False,'blocked':True}
 token=request['session_id'];root=safety.protect(safety.session_dir(token))
 if (root/'state.json').exists():raise ValueError('Session already exists')
 release=root/'boot-released';release.unlink(missing_ok=True)
 report=safety.protect(root/'recovery');raw=report/'nand-backup'
 state={'session_id':token,'report':str(report),'backup':str(raw),'core_sha256':safety.tree_digest()}
 safety.save(token,state)
 command=[sys.executable,'-u',str(Path(__file__).parent/'usb_worker.py'),'--boot-ram','--host','192.168.8.1','--source-address','192.168.8.100','--report-dir',str(report),'--raw-backup-dir',str(raw),'--boot-release-file',str(release)]
 child=subprocess.Popen(command,stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
 def drain():
  while child.stderr.read(8192):pass
 reader=threading.Thread(target=drain);reader.start();final=None;requested=False
 for line in iter(lambda:child.stdout.readline(1048577),''):
  if len(line)>1048576:continue
  try:body=json.loads(line)
  except ValueError:continue
  if body=={'event':'boot_release_required'} and not requested:
   requested=True;print(json.dumps({'event':'boot_release_required'}),flush=True)
  elif isinstance(body,dict) and body.get('event')=='stage' and body.get('stage') in STAGES:
   print(json.dumps({'event':'stage','stage':body['stage']}),flush=True)
  elif isinstance(body,dict):final=body
 child.wait();reader.join()
 if child.returncode or not final or final.get('owner') is not True or final.get('ok') is not True or final.get('port') not in (2222,2223):return {'ok':False,'blocked':True}
 for key,name in [('known_hosts','ram-known-hosts'),('root_password_file','ram-root-password')]:
  expected=report/name
  if Path(final.get(key,''))!=expected or not safety.plain(expected).is_file():raise ValueError('Invalid RAM session')
 state.update(known_hosts=final['known_hosts'],password_file=final['root_password_file'],port=final['port'],owner=True)
 safety.save(token,state)
 return {'ok':True,'session':{'session_id':token,'port':state['port']},'can_install':False}
def risk_requested():
 f=Path(__file__).resolve().parent.parent/'RISK-MINIMAL-BACKUP.txt'
 try:return f.is_file() and not f.is_symlink() and f.read_text(encoding='utf-8-sig').strip().upper()=='RISK'
 except (OSError,UnicodeError):return False
def cli_arguments(command,state,manifest=None):
 argv=[command,'--apply','--host','192.168.8.1','--source-address','192.168.8.100','--port',str(state['port']),'--known-hosts',state['known_hosts'],'--root-password-file',state['password_file']]
 if command!='preflight':argv+=['--report-dir',state['report'],'--raw-backup-dir',state['backup']]
 if command=='backup' and (risk_requested() or state.get('minimal_backup') is True):argv+=['--risk-minimal-backup']
 if command=='install':
  argv+=['--release-dir',str(Path(manifest).parent)]
  chosen=safety.route(state)
  if chosen is None:raise ValueError('Unverified backup/device')
  if chosen=='factory':argv+=['--factory-initialize']
 return argv
def live(request,package=None):
 mode=request['mode']
 if mode=='USBPrepare':return boot(request)
 command={'NativePreflight':'preflight','BackUp':'backup','Install':'install','Restore':'restore'}[mode]
 if not safety.reviewed() or os.name!='nt' or not safety.approvals().get('allow_readonly'):return {'ok':False,'blocked':True}
 if command in ('install','restore') and not safety.boundary():return {'ok':False,'blocked':True}
 state=safety.load(request['session_id'])
 if state.get('owner') is not True or state.get('core_sha256')!=safety.tree_digest():return {'ok':False,'blocked':True}
 if command=='install' and not safety.eligible(package,state):return {'ok':False,'blocked':True}
 if command=='install':
  journal=Path(state['report'])/'native-file-journal.json'
  if journal.exists() and json.loads(journal.read_text()).get('phase') in ('restoring','failed-needs-restore','factory-recovery-required','factory-format-started'):return {'ok':False,'blocked':True}
 if command=='backup':state['minimal_backup']=request.get('minimal_backup') is True
 call_state=restore_binding.restore_arguments(state) if command=='restore' else state
 result=parsed(run_cli(cli_arguments(command,call_state,request.get('manifest'))),command)
 if command=='preflight':
  profile=result.get('profile')
  if not isinstance(profile,dict) or not safety.binding(profile.get('device')):raise ValueError('Invalid preflight')
  state['profile']=profile
  state.pop('restore_binding',None)
  source=request.get('restore_source_id')
  if source:
   try:restore_binding.bind(state,source)
   except Exception:
    safety.save(request['session_id'],state)
    return {'ok':False,'blocked':True,'code':'restore_verification_failed','session':{'session_id':request['session_id'],'port':state['port']}}
 elif command=='backup':
  # Core has captured AND verified original29 raw + exact logical snapshot.
  backup=result.get('result',{});device=backup.get('device')
  if not device:
   journal=json.loads((Path(state['report'])/'native-file-journal.json').read_text());device=journal.get('binding')
  if not safety.binding(device):raise ValueError('Invalid backup binding')
  state['backup_device']=device
 if command in ('install','restore'):
  state.pop('profile',None);state.pop('restore_binding',None)
 safety.save(request['session_id'],state)
 phase=result.get('result',{}).get('phase')
 return {'ok':True,'can_install':safety.eligible(package,state),'activated':command=='install' and phase=='activated','can_restore':bool(state.get('restore_binding')), 'session':{'session_id':request['session_id'],'port':state['port']}}
