import errno
import os
import threading
from contextlib import ExitStack

PATH = "/dev/sbpipe0"
CAPACITY = 127


def start_job(operation):
    started = threading.Event()
    done = threading.Event()
    result = []

    def worker():
        started.set()
        try:
            result.append(operation())
        except BaseException as exc:
            result.append(exc)
        finally:
            done.set()

    thread = threading.Thread(target=worker, daemon=True)
    thread.start()

    assert started.wait(2), "thread did not start"
    assert not done.wait(0.2), "operation did not block"

    return thread, done, result


def finish_job(job, expected):
    thread, done, result = job

    assert done.wait(3), "operation timed out"
    thread.join(1)

    assert not thread.is_alive()
    assert result == [expected], result


def main():
    with open("/sys/module/sbpipe/parameters/capacity") as param:
        assert int(param.read()) == CAPACITY

    with ExitStack() as stack:
        def open_device(flags):
            fd = os.open(PATH, flags)
            stack.callback(os.close, fd)
            return fd

        r = open_device(os.O_RDONLY)
        w = open_device(os.O_WRONLY)
        nb = open_device(os.O_WRONLY | os.O_NONBLOCK)

        # doc va ghi 0 byte
        assert os.read(r, 0) == b""
        assert os.write(w, b"") == 0
        print("PASS: doc va ghi 0 byte")

        # ghi day fifo
        assert os.write(w, b"A" * 127) == 127

        try:
            os.write(nb, b"B")
        except OSError as exc:
            assert exc.errno == errno.EAGAIN
        else:
            raise AssertionError("expected EAGAIN")

        print("PASS: fifo day tra EAGAIN khi ghi nonblocking")

        # writer phai cho den khi co cho trong
        job = start_job(lambda: os.write(w, b"B"))

        assert os.read(r, 1) == b"A"

        finish_job(job, 1)

        assert os.read(r, 127) == b"A" * 126 + b"B"
        print("PASS: reader danh thuc writer khi fifo co cho")

        # fifo con trong 63 byte
        assert os.write(w, b"C" * 64) == 64

        try:
            os.write(nb, b"D" * 64)
        except OSError as exc:
            assert exc.errno == errno.EAGAIN
        else:
            raise AssertionError("atomic write should fail")

        print("PASS: ghi 64 byte khi con 63 byte tra EAGAIN")

        job = start_job(lambda: os.write(w, b"D" * 64))

        # doc them 1 byte de du 64 byte trong
        assert os.read(r, 1) == b"C"

        finish_job(job, 64)

        assert os.read(r, 127) == b"C" * 63 + b"D" * 64
        print("PASS: ghi nguyen tu khi du 64 byte trong")

    # kiem tra eof voi nhieu writer
    with ExitStack() as stack:
        r = os.open(PATH, os.O_RDONLY)
        stack.callback(os.close, r)

        w1 = os.open(PATH, os.O_WRONLY)
        w2 = os.open(PATH, os.O_WRONLY)

        try:
            job = start_job(lambda: os.read(r, 1))

            os.close(w1)
            w1 = None

            assert not job[1].wait(0.2), "premature EOF"
            print("PASS: dong mot writer chua tra EOF")

            os.close(w2)
            w2 = None

            finish_job(job, b"")
            print("PASS: writer cuoi dong danh thuc reader va tra EOF")

        finally:
            if w1 is not None:
                os.close(w1)
            if w2 is not None:
                os.close(w2)

    print("PASS: tat ca blocking test")


if __name__ == "__main__":
    main()
