"""Instrument actual reviewed USB wait; signal only at real BOOT-release wait."""
import json,sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parent/'core'))
import native_usb_entry as usb
wait=usb._wait
def observed(predicate,seconds,description):
 if description=='BOOT contact release file':print(json.dumps({'event':'boot_release_required'}),flush=True)
 return wait(predicate,seconds,description)
usb._wait=observed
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
_R.rom_ports,_R.usb_upload,_R.usb_boot,_R.check_lan=rom_ports,usb_upload,usb_boot,check_lan
try:
 result=usb.main(sys.argv[1:]);print(json.dumps(result),flush=True)
except Exception as exc:
 try:(Path(__file__).resolve().parents[1]/'B535-last-error.txt').write_text('USB prepare: '+type(exc).__name__+': '+str(exc)+'\n',encoding='utf-8')
 except OSError:pass
 print(json.dumps({'ok':False}),flush=True);raise SystemExit(2)
