"""Losing the GUI's output pipes must not interrupt device work or cleanup."""
import io
import sys
import threading


class ResilientOutput:
    def __init__(self, stream):
        self._stream = stream
        self._failed = False
        self._guard = threading.RLock()
        self._binary = None

    def __getattr__(self, name):
        return getattr(self._stream, name)

    @property
    def buffer(self):
        with self._guard:
            if self._binary is None:
                self._binary = ResilientOutput(self._stream.buffer)
            return self._binary

    def write(self, value):
        with self._guard:
            if not self._failed:
                try:
                    return self._stream.write(value)
                except OSError:
                    self._failed = True
                except ValueError:
                    if not self._stream.closed:
                        raise
                    self._failed = True
            return len(value)

    def flush(self):
        with self._guard:
            if self._failed:
                return
            try:
                self._stream.flush()
            except OSError:
                self._failed = True
            except ValueError:
                if not self._stream.closed:
                    raise
                self._failed = True


def install():
    for name in ('stdout', 'stderr'):
        stream = getattr(sys, name)
        if stream is not None and not isinstance(stream, ResilientOutput):
            setattr(sys, name, ResilientOutput(stream))
