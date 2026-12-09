"""Private stdin JSON UI boundary; no credentials in argv or output."""
import json
import sys
from pathlib import Path
from firmware_package import InvalidPackage,plan
import backend_bridge
MODES={'OfflineCheck','NativePreflight','BackUp','Install','Restore','USBPrepare'}
def dispatch(request):
    if not isinstance(request,dict) or request.get('mode') not in MODES:
        return {'ok':False,'error':'Invalid request'}
    try:
        mode=request['mode']
        if mode in ('OfflineCheck','Install'):
            checked=plan(request.get('manifest',''))
            if mode=='OfflineCheck':
                state=backend_bridge.status()
                core_ok=backend_bridge.offline_validate(Path(request['manifest']).parent) if state['present'] else False
                session={}
                if request.get('session_id'):
                    try:session=backend_bridge.safety.load(request['session_id'])
                    except Exception:pass
                return {'ok':True,**checked,'backend':state,'core_validation_passed':core_ok,'can_install':core_ok and backend_bridge.safety.eligible(checked['package'],session),'usb_ready':state['reviewed']}
            return backend_bridge.live(request,checked['package'])
        package=None
        if request.get('manifest'):
            try:package=plan(request['manifest'])['package']
            except Exception:pass
        return backend_bridge.live(request,package)
    except Exception:
        return {'ok':False,'blocked':True,'error':'Native validation or operation failed; no credentials exported'}
def read_request():
    raw=sys.stdin.readline(1048577)
    if len(raw)>1048576:raise ValueError()
    request=json.loads(raw)
    if not isinstance(request,dict):raise ValueError()
    return request

def main():
    if '--worker' in sys.argv:
        try:result=dispatch(read_request())
        except Exception:result={'ok':False,'blocked':True}
        print(json.dumps(result),flush=True)
        return 0 if result.get('ok') else 2
    from progress_protocol import supervise
    try:request=read_request()
    except Exception:request={'mode':'invalid'}
    engine=Path(__file__).resolve().parent
    code="import runpy,sys;sys.path.insert(0,sys.argv[1]);sys.argv=[sys.argv[2],'--worker'];runpy.run_path(sys.argv[0],run_name='__main__')"
    def emit(event):
        try:print(json.dumps(event),flush=True)
        except (BrokenPipeError,OSError):pass
    return supervise([sys.executable,'-I','-u','-c',code,str(engine),str(engine/'native_ui.py')],request,emit)
if __name__=='__main__':raise SystemExit(main())
