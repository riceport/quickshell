import os
import time

if os.name == "nt":
    _replace = os.replace
    _rename = os.rename

    def _retrying(call):
        def wrapper(src, dst, *args, **kwargs):
            deadline = time.monotonic() + 2.0
            while True:
                try:
                    return call(src, dst, *args, **kwargs)
                except PermissionError as error:
                    if getattr(error, "winerror", None) not in (5, 32) or time.monotonic() > deadline:
                        raise
                    time.sleep(0.02)

        wrapper.__name__ = call.__name__
        wrapper.__doc__ = call.__doc__
        return wrapper

    os.replace = _retrying(_replace)
    os.rename = _retrying(_rename)

    _root = os.environ.get("RICEPORT_ROOT", "").replace("\\", "/").rstrip("/")
    if _root:
        import builtins
        import io
        import ntpath

        _linux_dirs = frozenset(
            ("bin", "dev", "etc", "home", "lib", "mnt", "opt", "proc", "root", "run", "sbin", "srv", "sys", "tmp", "usr", "var")
        )

        def _linux_text(path):
            if len(path) < 2 or path[0] not in "/\\" or path[1] in "/\\":
                return None
            rest = path[1:].replace("\\", "/")
            first = rest.split("/", 1)[0]
            if first in _linux_dirs:
                return _root + "/" + rest
            if len(first) == 1 and first.isalpha():
                return first.upper() + ":/" + rest[2:] if len(rest) > 1 else first.upper() + ":/"
            return None

        def _native(path):
            if isinstance(path, int):
                return path
            try:
                raw = os.fspath(path)
            except TypeError:
                return path
            if isinstance(raw, bytes):
                mapped = _linux_text(os.fsdecode(raw))
                return os.fsencode(mapped) if mapped is not None else path
            mapped = _linux_text(raw)
            return mapped if mapped is not None else path

        def _first(call):
            def wrapper(path, *args, **kwargs):
                return call(_native(path), *args, **kwargs)

            wrapper.__name__ = getattr(call, "__name__", "wrapper")
            wrapper.__doc__ = getattr(call, "__doc__", None)
            return wrapper

        def _two(call):
            def wrapper(src, dst, *args, **kwargs):
                return call(_native(src), _native(dst), *args, **kwargs)

            wrapper.__name__ = getattr(call, "__name__", "wrapper")
            wrapper.__doc__ = getattr(call, "__doc__", None)
            return wrapper

        builtins.open = _first(builtins.open)
        io.open = builtins.open
        for _name in ("stat", "lstat", "mkdir", "listdir", "scandir", "remove", "unlink", "rmdir", "access",
                      "chmod", "utime", "readlink", "open", "chdir", "startfile"):
            if hasattr(os, _name):
                setattr(os, _name, _first(getattr(os, _name)))
        for _name in ("rename", "replace", "symlink", "link"):
            if hasattr(os, _name):
                setattr(os, _name, _two(getattr(os, _name)))
        for _name in ("exists", "lexists", "isdir", "isfile", "islink", "isjunction", "abspath", "realpath",
                      "getsize", "getmtime", "getatime", "getctime"):
            if hasattr(ntpath, _name):
                setattr(ntpath, _name, _first(getattr(ntpath, _name)))

        import shutil
        import subprocess

        _popen_init = subprocess.Popen.__init__

        def _popen(self, args, *rest, **kwargs):
            if not kwargs.get("shell") and kwargs.get("executable") is None and isinstance(args, (list, tuple)) and args:
                program = os.fspath(args[0]) if not isinstance(args[0], bytes) else os.fsdecode(args[0])
                if "/" not in program and "\\" not in program:
                    env = kwargs.get("env")
                    search = (env if env is not None else os.environ).get("PATH", os.environ.get("PATH"))
                    found = shutil.which(program, path=search)
                    if found:
                        args = [found, *args[1:]]
            return _popen_init(self, args, *rest, **kwargs)

        subprocess.Popen.__init__ = _popen
