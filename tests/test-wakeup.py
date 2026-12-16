import errno
import os
import threading

path = "/dev/sbpipe0"
writer = os.open(path, os.O_WRONLY)
reader = os.open(path, os.O_RDONLY)
started = threading.Event()
result = []

def read_once():
    started.set()
    try:
        result.append(os.read(reader, 3))
    except OSError as exc:
        result.append(exc.errno)

thread = threading.Thread(target=read_once)
thread.start()
assert started.wait(2), "reader did not start"
thread.join(0.2)
assert thread.is_alive(), "reader returned before writer sent data"
assert os.write(writer, b"XYZ") == 3
thread.join(3)
assert not thread.is_alive(), "reader is still blocked"
os.close(writer)
os.close(reader)

if result == [errno.ETIMEDOUT]:
    raise SystemExit("FAIL: reader timed out while waiting for XYZ")
assert result == [b"XYZ"], result
print("PASS: reader received XYZ")
