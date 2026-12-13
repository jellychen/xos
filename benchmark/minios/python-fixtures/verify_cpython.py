"""A thread must import the app module and publish the result through the filesystem."""
import _thread
import sys

assert sys.implementation.name == "cpython" and sys.version_info[:2] == (3, 11)
done = _thread.allocate_lock()
done.acquire()
main = _thread.get_ident()
results = []


def run():
    try:
        import minios_math
        assert main != _thread.get_ident()
        value = minios_math.sum_of_squares(10)
        with open("/py-result", "w", encoding="utf-8") as output:
            output.write("value=%d\n" % value)
        results.append(value)
    finally:
        done.release()


_thread.start_new_thread(run, ())
done.acquire()
assert results == [385]
with open("/py-result", encoding="utf-8") as source:
    assert source.read() == "value=385\n"
print("CPython import, thread and files OK")
