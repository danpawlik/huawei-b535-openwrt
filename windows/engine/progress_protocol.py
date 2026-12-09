"""Bounded, allowlisted UI NDJSON. Child output/stderr never forwarded."""
import json
import subprocess
import threading
import time

MODES=frozenset({'OfflineCheck','NativePreflight','BackUp','Install','Restore','USBPrepare'})
def public_result(value, exit_code):
    # Project known data only; never pass arbitrary messages, paths or exceptions.
    if not isinstance(value,dict) or type(value.get('ok')) is not bool:
        return {'ok':False,'code':'protocol_error'}
    if exit_code!=0 or not value['ok']:
        return {'ok':False,'code':'restore_verification_failed' if value.get('code')=='restore_verification_failed' else ('blocked' if value.get('blocked') is True else 'failed')}
    out={'ok':True,'code':'completed','can_install':value.get('can_install') is True,'activated':value.get('activated') is True,'can_restore':value.get('can_restore') is True}
    p=value.get('package')
    if p is not None:
        if not isinstance(p,dict) or p.get('release_id') not in ('own414-20261111','own414-20261209-r4') or type(p.get('file_count')) is not int or not 0<=p['file_count']<=20000 or p.get('hashes_verified') is not True:
            return {'ok':False,'code':'protocol_error'}
        out['package']={'release_id':'own414-20261111','file_count':p['file_count'],'hashes_verified':True,
                        'finalized':p.get('finalized') is True,'release_approved':p.get('release_approved') is True}
        out['core_validation_passed']=value.get('core_validation_passed') is True
    session=value.get('session')
    if session is not None:
        import re
        if not isinstance(session,dict) or not re.fullmatch('[0-9a-f]{32}',session.get('session_id','')) or session.get('port') not in (2222,2223):return {'ok':False,'code':'protocol_error'}
        out['session']={'session_id':session['session_id'],'port':session['port']}
    return out

def supervise(command, request, emit, heartbeat=10, cancel_event=None):
    mode=request.get('mode') if request.get('mode') in MODES else 'OfflineCheck'
    start=time.monotonic();output_lock=threading.Lock()
    def event(kind,**extra):
        with output_lock:emit({'event':kind,'mode':mode,'elapsed_seconds':int(time.monotonic()-start),**extra})
    event('progress',stage='started')
    try:
        child=subprocess.Popen(command,stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True,encoding='utf-8',errors='replace')
    except OSError:
        event('result',result={'ok':False,'code':'worker_unavailable'});return 2
    records=[];invalid=False
    def output_reader():
        nonlocal invalid
        for line in iter(lambda:child.stdout.readline(65537),''):
            if len(line)>65536:invalid=True;continue
            try:
                value=json.loads(line)
                if value=={'event':'boot_release_required'} and mode=='USBPrepare':
                    import re
                    if re.fullmatch('[0-9a-f]{32}',request.get('session_id','')):event('boot_release_required',session_id=request['session_id'])
                    continue
                if isinstance(value,dict) and value.get('event')=='stage' and value.get('stage') in ('rom_found','rom_upload','fastboot_found','ram_image','waiting_lan','lan_up'):
                    event('stage',stage=value['stage']);continue
                if len(records)<2:records.append(value)
                else:invalid=True
            except (ValueError,TypeError):invalid=True
    def discard_errors():
        while child.stderr.read(8192):pass
    readers=[threading.Thread(target=output_reader),threading.Thread(target=discard_errors)]
    for reader in readers:reader.start()
    try:
        child.stdin.write(json.dumps(request)+'\n');child.stdin.close()
    except (BrokenPipeError,OSError):pass
    cancellation_reported=False
    while True:
        try:
            code=child.wait(timeout=heartbeat);break
        except subprocess.TimeoutExpired:
            if cancel_event is not None and cancel_event.is_set():cancellation_reported=True
            event('progress',stage='cancellation_pending' if cancellation_reported else 'running')
            # Never kill a possibly writing backend on cancellation or UI disconnect.
    for reader in readers:reader.join()
    child.stdout.close();child.stderr.close()
    result=public_result(records[0],code) if len(records)==1 and not invalid else {'ok':False,'code':'protocol_error'}
    event('result',result=result)
    return 0 if result['ok'] else 2
