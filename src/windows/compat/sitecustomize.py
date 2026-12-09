import os
import time

if os.name == "nt":
    _replace = os.replace
    _rename = os.rename

    def _retrying(call):
        def wrapper(src, dst, *args, **kwargs):
            if isinstance(dst, (str, bytes, os.PathLike)) and os.path.islink(dst) and os.path.isdir(dst) and os.path.islink(src):
                try:
                    os.unlink(dst)
                except OSError:
                    os.rmdir(dst)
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

    _fsync = os.fsync

    def _fsync_any_mode(fd):
        try:
            return _fsync(fd)
        except OSError as error:
            if error.errno != 9:
                raise
            os.fstat(fd)

    os.fsync = _fsync_any_mode

    _symlink = os.symlink

    def _symlink_native_separators(src, dst, target_is_directory=False, *, dir_fd=None):
        if isinstance(src, str):
            src = src.replace("/", "\\")
        elif isinstance(src, bytes):
            src = src.replace(b"/", b"\\")
        if not target_is_directory and dir_fd is None:
            base = os.path.dirname(os.fsdecode(dst))
            target_is_directory = os.path.isdir(os.path.join(base, os.fsdecode(src)))
        return _symlink(src, dst, target_is_directory, dir_fd=dir_fd)

    os.symlink = _symlink_native_separators

    _readlink = os.readlink

    def _readlink_posix_relative(path, *, dir_fd=None):
        target = _readlink(path, dir_fd=dir_fd)
        text = os.fsdecode(target)
        if text and not os.path.isabs(text) and not os.path.splitdrive(text)[0]:
            text = text.replace("\\", "/")
            return os.fsencode(text) if isinstance(target, bytes) else text
        return target

    os.readlink = _readlink_posix_relative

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

        def _which(program, search):
            extensions = [""] if ntpath.splitext(program)[1] else os.environ.get("PATHEXT", ".EXE").split(os.pathsep)
            for directory in (search or "").split(os.pathsep):
                if not directory:
                    continue
                for extension in extensions:
                    candidate = ntpath.join(directory, program + extension)
                    if ntpath.isfile(candidate):
                        return candidate
            return None

        def _patch_subprocess(subprocess):
            popen_init = subprocess.Popen.__init__

            def _popen(self, args, *rest, **kwargs):
                if not kwargs.get("shell") and kwargs.get("executable") is None and isinstance(args, (list, tuple)) and args:
                    program = os.fspath(args[0]) if not isinstance(args[0], bytes) else os.fsdecode(args[0])
                    if "/" not in program and "\\" not in program:
                        env = kwargs.get("env")
                        search = (env if env is not None else os.environ).get("PATH", os.environ.get("PATH"))
                        found = _which(program, search)
                        if found:
                            args = [found, *args[1:]]
                return popen_init(self, args, *rest, **kwargs)

            subprocess.Popen.__init__ = _popen

        _home = os.environ.get("HOME", "")
        _expanduser = ntpath.expanduser

        def _linux_expanduser(path):
            text = os.fsdecode(os.fspath(path)) if not isinstance(path, str) else path
            if _home and (text == "~" or text.startswith(("~/", "~\\"))):
                expanded = _home + text[1:]
                return os.fsencode(expanded) if isinstance(path, bytes) else expanded
            return _expanduser(path)

        ntpath.expanduser = _linux_expanduser

        def _hypr_pipe(path):
            import ctypes

            text = os.fsdecode(os.fspath(path)).replace("\\", "/")
            if text.endswith("/.socket2.sock"):
                suffix = ".socket2"
            elif text.endswith("/.socket.sock"):
                suffix = ".socket"
            else:
                return None
            session = ctypes.c_ulong(0)
            ctypes.windll.kernel32.ProcessIdToSessionId(os.getpid(), ctypes.byref(session))
            ending = f".{session.value}{suffix}"
            pipes = r"\\.\pipe" + "\\"
            for name in os.listdir(pipes):
                if name.startswith("riceport-wm.") and name.endswith(ending):
                    return pipes + name
            raise FileNotFoundError(f"riceport-wm is not running ({text})")

        class _UnixSocket:
            def __init__(self, family=1, type=1, proto=0, fileno=None):
                self.family = family
                self.type = type
                self._pipe = None

            def connect(self, address):
                pipe = _hypr_pipe(address)
                if pipe is None:
                    raise ConnectionRefusedError(f"no Unix socket at {address}")
                deadline = time.monotonic() + 2.0
                while True:
                    try:
                        self._pipe = open(pipe, "r+b", buffering=0)
                        return
                    except OSError:
                        if time.monotonic() > deadline:
                            raise
                        time.sleep(0.02)

            def sendall(self, data, flags=0):
                self._pipe.write(bytes(data))

            def send(self, data, flags=0):
                return self._pipe.write(bytes(data))

            def recv(self, size, flags=0):
                try:
                    return self._pipe.read(size) or b""
                except (BrokenPipeError, OSError):
                    return b""

            def makefile(self, mode="r", buffering=None, encoding=None, errors=None, newline=None):
                import io

                raw = self._pipe
                if "b" in mode:
                    return io.BufferedReader(raw) if "r" in mode else io.BufferedWriter(raw)
                return io.TextIOWrapper(io.BufferedReader(raw), encoding=encoding or "utf-8", errors=errors, newline=newline)

            def settimeout(self, value):
                pass

            def setblocking(self, flag):
                pass

            def close(self):
                if self._pipe is not None:
                    self._pipe.close()
                    self._pipe = None

            def __enter__(self):
                return self

            def __exit__(self, *exc):
                self.close()

        def _patch_socket(socket):
            if not hasattr(socket, "AF_UNIX"):
                socket.AF_UNIX = 1

            class _Socket(socket.socket):
                def __new__(cls, family=-1, type=-1, proto=-1, fileno=None):
                    if family == socket.AF_UNIX:
                        return _UnixSocket(family, type, proto, fileno)
                    return super().__new__(cls, family, type, proto, fileno)

            socket.socket = _Socket

        def _patch_ctypes(ctypes):
            class CDLL(ctypes.CDLL):
                def __init__(self, name, *args, **kwargs):
                    super().__init__("ucrtbase.dll" if name is None else name, *args, **kwargs)

            ctypes.CDLL = CDLL

        import sys

        _patches = {"subprocess": _patch_subprocess, "socket": _patch_socket, "ctypes": _patch_ctypes}

        class _PatchOnImport:
            @staticmethod
            def find_spec(name, path=None, target=None):
                patch = _patches.get(name)
                if patch is None:
                    return None
                for finder in sys.meta_path:
                    if finder is _PatchOnImport or not hasattr(finder, "find_spec"):
                        continue
                    spec = finder.find_spec(name, path, target)
                    if spec is None or spec.loader is None:
                        continue
                    if isinstance(spec.loader, type):
                        return None
                    exec_module = spec.loader.exec_module

                    def _exec(module, exec_module=exec_module, patch=patch):
                        exec_module(module)
                        patch(module)

                    spec.loader.exec_module = _exec
                    return spec
                return None

        for _name, _patch in _patches.items():
            if _name in sys.modules:
                _patch(sys.modules[_name])
        sys.meta_path.insert(0, _PatchOnImport)
