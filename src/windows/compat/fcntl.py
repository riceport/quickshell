import errno
import msvcrt
import os

LOCK_SH = 1
LOCK_EX = 2
LOCK_NB = 4
LOCK_UN = 8


def _fd(file):
    return file if isinstance(file, int) else file.fileno()


def flock(file, operation):
    fd = _fd(file)
    position = os.lseek(fd, 0, os.SEEK_CUR)
    os.lseek(fd, 0, os.SEEK_SET)
    try:
        if operation & LOCK_UN:
            try:
                msvcrt.locking(fd, msvcrt.LK_UNLCK, 1)
            except OSError:
                pass
            return
        try:
            msvcrt.locking(fd, msvcrt.LK_NBLCK if operation & LOCK_NB else msvcrt.LK_LOCK, 1)
        except OSError as error:
            if operation & LOCK_NB and error.errno in (errno.EACCES, errno.EDEADLK):
                raise BlockingIOError(errno.EAGAIN, "Resource temporarily unavailable") from None
            raise
    finally:
        os.lseek(fd, position, os.SEEK_SET)


def lockf(file, operation, length=0, start=0, whence=0):
    flock(file, operation)
