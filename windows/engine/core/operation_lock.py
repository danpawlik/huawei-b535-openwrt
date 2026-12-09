"""Engine-process exclusion, independent of GUI lifetime and release directory.

Windows uses one machine-wide named mutex. Non-Windows flock exists solely for
portable process-lifetime regressions; live engine actions still require Windows.
Nested entry points may join only on the current owning thread. Never pass an
inherited environment flag to bypass acquisition in a new process.
"""
from contextlib import contextmanager
import ctypes
import os
from pathlib import Path
import runpy
import sys
import tempfile
import threading

NAME = r'Global\B535Installer-SP12-HardwareOperation-v1'
_state = threading.Lock()
_owner = None
_depth = 0
_resource = None
_poisoned = False


def _windows_acquire():
    from ctypes import wintypes
    api = ctypes.WinDLL('kernel32', use_last_error=True)
    api.CreateMutexW.argtypes = [ctypes.c_void_p, wintypes.BOOL, wintypes.LPCWSTR]
    api.CreateMutexW.restype = wintypes.HANDLE
    api.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
    api.WaitForSingleObject.restype = wintypes.DWORD
    api.ReleaseMutex.argtypes = [wintypes.HANDLE]
    api.ReleaseMutex.restype = wintypes.BOOL
    api.CloseHandle.argtypes = [wintypes.HANDLE]
    api.CloseHandle.restype = wintypes.BOOL
    handle = api.CreateMutexW(None, False, NAME)
    if not handle:
        raise ctypes.WinError(ctypes.get_last_error())
    result = api.WaitForSingleObject(handle, 0)
    if result not in (0, 0x80):
        api.CloseHandle(handle)
        if result == 0x102:
            raise RuntimeError('Another B535 engine operation is still running; no device operation started')
        raise RuntimeError('Cannot acquire B535 engine exclusion; no device operation started')
    if result == 0x80:
        # The old owning thread ended, rather than merely losing its GUI. Never silently
        # treat that as proof the router is safe for an automatic new operation.
        _release(('windows', api, handle))
        raise RuntimeError('Previous B535 engine owner ended unexpectedly; inspect recovery state before retrying')
    return ('windows', api, handle)


def _host_acquire():
    import fcntl
    path = Path(tempfile.gettempdir()) / ('b535-installer-host-operation-' + str(os.getuid()) + '.lock')
    fd = os.open(path, os.O_RDWR | os.O_CREAT | os.O_CLOEXEC | os.O_NOFOLLOW, 0o600)
    try:
        fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except BlockingIOError:
        os.close(fd)
        raise RuntimeError('Another B535 engine operation is still running; no device operation started') from None
    except BaseException:
        os.close(fd)
        raise
    return ('host', fd)


def _release(resource):
    if resource[0] == 'windows':
        _, api, handle = resource
        try:
            if not api.ReleaseMutex(handle):
                raise ctypes.WinError(ctypes.get_last_error())
        finally:
            api.CloseHandle(handle)
    else:
        import fcntl
        fd = resource[1]
        try:
            fcntl.flock(fd, fcntl.LOCK_UN)
        finally:
            os.close(fd)


@contextmanager
def hardware_operation():
    global _owner, _depth, _resource, _poisoned
    thread = threading.get_ident()
    with _state:
        if _poisoned:
            raise RuntimeError('B535 engine lock cleanup failed; this engine process cannot start another operation')
        if _depth:
            if _owner != thread:
                raise RuntimeError('Another thread owns the B535 engine operation')
            _depth += 1
        else:
            resource = _windows_acquire() if os.name == 'nt' else _host_acquire()
            _owner, _depth, _resource = thread, 1, resource
    try:
        yield
    finally:
        with _state:
            if _owner != thread or _depth < 1:
                raise RuntimeError('B535 engine lock ownership mismatch')
            _depth -= 1
            if not _depth:
                resource = _resource
                try:
                    _release(resource)
                except BaseException:
                    _poisoned = True
                    raise
                finally:
                    _owner = None
                    if not _poisoned:
                        _resource = None


def exclusive_hardware(function):
    from functools import wraps
    @wraps(function)
    def wrapped(*args, **kwargs):
        with hardware_operation():
            return function(*args, **kwargs)
    return wrapped


def run_owned_script(path, arguments):
    """Keep one process/OS owner across the former parent->child Python handoff."""
    path = Path(path).resolve()
    previous_argv, previous_path = sys.argv, sys.path
    with hardware_operation():
        try:
            sys.argv = [str(path), *arguments]
            sys.path = [str(path.parent), *previous_path]
            try:
                return runpy.run_path(str(path), run_name='__main__')
            except SystemExit as exc:
                if exc.code is None or exc.code == 0:
                    return None
                raise RuntimeError('Nested installer exited unsuccessfully') from exc
        finally:
            sys.argv, sys.path = previous_argv, previous_path


def _after_host_fork():
    # flock belongs to an open file description. Close the child's duplicate,
    # WITHOUT LOCK_UN (which would also unlock the parent's description).
    global _state, _owner, _depth, _resource, _poisoned
    resource = _resource
    if resource is not None and resource[0] == 'host':
        os.close(resource[1])
    _state = threading.Lock()
    _owner = _resource = None
    _depth = 0
    _poisoned = False


if hasattr(os, 'register_at_fork'):
    os.register_at_fork(after_in_child=_after_host_fork)
