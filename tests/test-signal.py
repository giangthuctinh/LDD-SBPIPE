import ctypes
import errno
import os
import signal
from contextlib import ExitStack


PATH = "/dev/sbpipe0"
CAPACITY = 127

libc = ctypes.CDLL(None, use_errno=True)

for operation in (libc.read, libc.write):
    operation.argtypes = (
        ctypes.c_int,
        ctypes.c_void_p,
        ctypes.c_size_t
    )
    operation.restype = ctypes.c_ssize_t


signal_received = False


def handler(signum, frame):
    global signal_received
    signal_received = True


def check_interrupt(operation, fd, buf, count):
    global signal_received

    signal_received = False
    ctypes.set_errno(0)

    # gui tin hieu sau 0.5 giay
    signal.setitimer(signal.ITIMER_REAL, 0.5)

    try:
        ret = operation(fd, buf, count)
        err = ctypes.get_errno()
    finally:
        signal.setitimer(signal.ITIMER_REAL, 0)

    assert signal_received, "signal not received"
    assert ret == -1, f"unexpected return: {ret}"
    assert err == errno.EINTR, f"unexpected errno: {err}"


def main():
    with open("/sys/module/sbpipe/parameters/capacity") as param:
        assert int(param.read()) == CAPACITY

    signal.signal(signal.SIGALRM, handler)
    signal.siginterrupt(signal.SIGALRM, True)

    with ExitStack() as stack:
        r = os.open(PATH, os.O_RDONLY)
        stack.callback(os.close, r)

        w = os.open(PATH, os.O_WRONLY)
        stack.callback(os.close, w)

        buf = ctypes.create_string_buffer(1)

        # fifo rong va van con writer
        check_interrupt(libc.read, r, buf, 1)
        print("PASS: signal ngat blocking read tra EINTR")

        # kiem tra doc ghi sau khi bi ngat
        assert os.write(w, b"ABC") == 3
        assert os.read(r, 3) == b"ABC"
        print("PASS: doc ghi binh thuong sau khi ngat read")

        # ghi day fifo de writer phai cho
        data = b"A" * CAPACITY
        assert os.write(w, data) == CAPACITY

        src = ctypes.create_string_buffer(b"B")

        check_interrupt(libc.write, w, src, 1)
        print("PASS: signal ngat blocking write tra EINTR")

        # du lieu cu phai duoc giu nguyen
        assert os.read(r, CAPACITY) == data
        print("PASS: fifo bao toan du lieu sau khi ngat write")

        assert os.write(w, b"XYZ") == 3
        assert os.read(r, 3) == b"XYZ"
        print("PASS: driver van hoat dong sau khi nhan signal")

    print("PASS: tat ca signal test")


if __name__ == "__main__":
    main()
