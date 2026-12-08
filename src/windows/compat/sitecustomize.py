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
