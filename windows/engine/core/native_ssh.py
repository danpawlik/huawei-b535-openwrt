"""SSH subprocess adapter. Binary streams, source bind, pinned keys, no shell on PC."""
import os, socket, subprocess, threading, time
from contextvars import ContextVar
_last_completion=ContextVar("b535_last_ssh_completion",default=None)

def last_remote_completion():
    value=_last_completion.get()
    return dict(value) if value is not None else None

def reset_remote_completion():
    _last_completion.set(None)

_real_run = subprocess.run

def run(args, **kw):
    if not isinstance(args, (list, tuple)) or not args or args[0] not in ('ssh', 'sshpass'):
        return _real_run(args, **kw)
    import paramiko
    argv = list(args)
    if argv[0] == 'sshpass':
        if argv[:3] != ['sshpass', '-e', 'ssh']: raise ValueError('Unsupported SSH invocation')
        argv = argv[2:]
    opts = {}; port = 22; source = None; i = 1
    while i < len(argv) and argv[i].startswith('-'):
        flag = argv[i]; i += 1
        if flag in ('-p', '-b', '-o'):
            value = argv[i]; i += 1
            if flag == '-p': port = int(value)
            elif flag == '-b': source = value
            else:
                k, v = value.split('=', 1); opts[k] = v
        elif flag.startswith('-o'):
            k, v = flag[2:].split('=', 1); opts[k] = v
        else: raise ValueError('Unsupported SSH flag: ' + flag)
    user, host = argv[i].split('@', 1); command = ' '.join(argv[i+1:])
    if user != 'root' or host != '192.168.8.1' or port not in (2222, 2223):
        raise ValueError('Unexpected SSH target')
    timeout = kw.get('timeout', 90); deadline = time.monotonic() + timeout
    output = bytearray(); errors = bytearray(); client = None; channel = None; sock = None
    command_requested=False; exit_observed=False
    def completion():
        return {'remote_command_requested':command_requested,
                'remote_exit_status_observed':exit_observed,
                'remote_completion_unknown':command_requested and not exit_observed}
    stdin = kw.get('stdin'); data = kw.get('input')
    if isinstance(data, str): data = data.encode('utf-8')
    text_mode = kw.get('text') or kw.get('universal_newlines') or kw.get('encoding')
    capture = kw.get('capture_output', False)
    outdest = subprocess.PIPE if capture else kw.get('stdout')
    errdest = subprocess.PIPE if capture else kw.get('stderr')
    def emit(block, dest, collected, fallback):
        if dest == subprocess.PIPE: collected.extend(block)
        elif dest == subprocess.DEVNULL: pass
        elif dest is None:
            import sys
            getattr(sys, fallback).buffer.write(block); getattr(sys, fallback).flush()
        else: dest.write(block)
    try:
        connect_timeout = min(float(opts.get('ConnectTimeout', 12)), timeout)
        sock = socket.socket(); sock.settimeout(connect_timeout)
        if source: sock.bind((source, 0))
        sock.connect((host, port))
        client = paramiko.SSHClient()
        known = opts.get('UserKnownHostsFile')
        if not known or not os.path.isfile(known): raise RuntimeError('Host key verification failed: pinned host file missing')
        client.load_host_keys(known)
        # Deliberately reject unknown keys even if old scripts request accept-new.
        client.set_missing_host_key_policy(paramiko.RejectPolicy())
        password = (kw.get('env') or os.environ).get('SSHPASS', '')
        if opts.get('PreferredAuthentications') == 'none':
            transport = paramiko.Transport(sock)
            client._transport = transport
            transport.start_client(timeout=connect_timeout)
            key = transport.get_remote_server_key()
            expected = client.get_host_keys().lookup(f'[{host}]:{port}')
            if not expected or expected.get(key.get_name()) != key:
                raise RuntimeError('Host key verification failed')
            transport.auth_none(user)
        else:
            client.connect(host, port=port, username=user, password=password, sock=sock,
                           allow_agent=False, look_for_keys=False, timeout=connect_timeout,
                           banner_timeout=connect_timeout, auth_timeout=connect_timeout)
        transport = client.get_transport(); transport.set_keepalive(5)
        channel = transport.open_session(timeout=max(.1, deadline-time.monotonic()))
        channel.settimeout(max(.1, deadline-time.monotonic()))
        command_requested=True
        channel.exec_command(command)
        send_errors = []
        def send():
            try:
                if data is not None: channel.sendall(data)
                elif stdin is not None:
                    for block in iter(lambda: stdin.read(65536), b''): channel.sendall(block)
                channel.shutdown_write()
            except Exception as exc: send_errors.append(exc)
        sender = threading.Thread(target=send, daemon=True); sender.start()
        while True:
            if time.monotonic() >= deadline: raise subprocess.TimeoutExpired(args, timeout)
            if channel.recv_ready(): emit(channel.recv(65536), outdest, output, 'stdout')
            if channel.recv_stderr_ready():
                block = channel.recv_stderr(65536)
                emit(block, outdest if errdest == subprocess.STDOUT else errdest,
                     output if errdest == subprocess.STDOUT else errors, 'stderr')
            if channel.exit_status_ready() and not channel.recv_ready() and not channel.recv_stderr_ready(): break
            time.sleep(.002)
        code = channel.recv_exit_status(); exit_observed=code>=0
        sender.join(timeout=max(.1, deadline-time.monotonic()))
        if sender.is_alive(): raise subprocess.TimeoutExpired(args, timeout)
        if send_errors and code == 0: raise send_errors[0]
    except subprocess.TimeoutExpired as exc:
        exc.remote_completion=completion()
        exc.output=bytes(output);exc.stderr=bytes(errors)
        raise
    except Exception as exc:
        message = str(exc)
        if isinstance(exc, (paramiko.BadHostKeyException,)) or 'known_hosts' in message:
            message = 'Host key verification failed: ' + message
        emit((message+'\n').encode(), errdest, errors, 'stderr'); code = 255
    finally:
        # Local transport cleanup does not constitute a remote writer stop fence.
        for resource in (channel,client,sock):
            if resource is not None:
                try: resource.close()
                except Exception: pass
        _last_completion.set(completion())
    stdout = bytes(output) if outdest == subprocess.PIPE else None
    stderr = bytes(errors) if errdest == subprocess.PIPE else None
    if text_mode:
        stdout = stdout.decode('utf-8', errors='replace') if stdout is not None else None
        stderr = stderr.decode('utf-8', errors='replace') if stderr is not None else None
    result = subprocess.CompletedProcess(args, code, stdout, stderr)
    result.remote_completion=completion()
    if kw.get('check'):
        try: result.check_returncode()
        except subprocess.CalledProcessError as exc:
            exc.remote_completion=completion()
            raise
    return result

def check_output(args, **kw):
    kw['stdout'] = subprocess.PIPE; kw['check'] = True
    return run(args, **kw).stdout
