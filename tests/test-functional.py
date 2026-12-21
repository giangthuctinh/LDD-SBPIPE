import ctypes
import errno
import os
import select
from contextlib import ExitStack


def expect_errno(expected, operation, *args):
    try:
        operation(*args)
    except OSError as exc:
        assert exc.errno == expected, (expected, exc.errno)
    else:
        raise AssertionError(f"expected errno {expected}")


def events(fd, requested):
    waiter = select.poll()
    waiter.register(fd, requested)
    return dict(waiter.poll(0)).get(fd, 0)


def main():
    path0 = "/dev/sbpipe0"
    path1 = "/dev/sbpipe1"
    nb = os.O_NONBLOCK

    with open("/sys/module/sbpipe/parameters/capacity") as param:
        assert int(param.read()) == 127, "load with capacity=127"

    with ExitStack() as stack:
        def open_device(path, flags):
            fd = os.open(path, flags | nb)
            stack.callback(os.close, fd)
            return fd

        r = open_device(path0, os.O_RDONLY)
        other = open_device(path1, os.O_RDWR)

        # dong rieng writer de kiem tra hup va eof
        w = os.open(path0, os.O_WRONLY | nb)
        try:
            expect_errno(errno.ESPIPE, os.lseek, r, 0, os.SEEK_SET)
            print("PASS: lseek tra ESPIPE")

            expect_errno(errno.EAGAIN, os.read, r, 1)
            assert events(r, select.POLLIN) == 0
            assert events(w, select.POLLOUT) & select.POLLOUT

            # fifo moi nap, ghi va doc 100 byte de dua chi so den 100
            assert os.write(w, b"A" * 100) == 100
            assert os.read(r, 127) == b"A" * 100

            data = bytes(range(64))
            assert os.write(w, data) == 64
            assert os.write(other, b"RIGHT") == 5
            assert os.read(other, 127) == b"RIGHT"
            assert os.read(r, 127) == data
            print("PASS: fifo quay vong va hai thiet bi doc lap")

            # con trong 30 byte, lenh ghi 64 byte phai tra eagain
            assert os.write(w, b"B" * 97) == 97
            expect_errno(errno.EAGAIN, os.write, w, b"C" * 64)
            assert events(w, select.POLLOUT) & select.POLLOUT
            assert os.write(w, b"D" * 65) == 30
            assert events(w, select.POLLOUT) == 0
            assert os.read(r, 1) == b"B"
            assert events(w, select.POLLOUT) & select.POLLOUT
            assert os.read(r, 127) == b"B" * 96 + b"D" * 30
            print("PASS: nonblocking, ghi ngan nguyen tu va POLLOUT")

            libc = ctypes.CDLL(None, use_errno=True)
            for operation in (libc.read, libc.write):
                operation.argtypes = (
                    ctypes.c_int, ctypes.c_void_p, ctypes.c_size_t
                )
                operation.restype = ctypes.c_ssize_t

            assert os.write(w, b"ABC") == 3
            assert libc.write(w, None, 3) == -1
            assert ctypes.get_errno() == errno.EFAULT
            assert libc.read(r, None, 3) == -1
            assert ctypes.get_errno() == errno.EFAULT
            assert os.write(w, b"DEF") == 3
            assert events(r, select.POLLIN) & select.POLLIN
            print("PASS: doc va ghi bang con tro NULL tra EFAULT")
        finally:
            os.close(w)

        mask = events(r, select.POLLIN)
        assert mask & select.POLLIN
        assert mask & select.POLLHUP
        assert os.read(r, 127) == b"ABCDEF"
        mask = events(r, select.POLLIN)
        assert mask & select.POLLHUP
        assert not (mask & select.POLLIN)
        assert os.read(r, 1) == b""
        print("PASS: fifo giu dung du lieu sau EFAULT, doc het thi EOF")


if __name__ == "__main__":
    main()
