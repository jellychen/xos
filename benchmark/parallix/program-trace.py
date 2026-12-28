"""Check complete program-major device logs without loading a compute runtime."""


def verify_programs(path, required, backends, suite, prefix, done, expected, *, key_fields=1):
    """Learn a CPU-first roster from the first program, then enforce that order on every case."""
    first = expected[0].split(",", key_fields)[:key_fields]
    devices = []
    index = column = 0
    passed = False
    with path.open(encoding="utf-8") as stream:
        for line in stream:
            text = line.rstrip("\n")
            if text.startswith((suite.capitalize() + " mismatch", suite.capitalize() + " comparison failed",
                                "Traceback (most recent call last)")):
                raise ValueError(f"Failed {suite} run")
            if text == done:
                if passed or not devices or column or index != len(expected):
                    raise ValueError(f"Incomplete or repeated {suite} run")
                passed = True
                continue
            if not text.startswith(prefix):
                continue
            fields = text.split(",", 3)
            if (passed or len(fields) != 4 or fields[0] != prefix or fields[1] not in backends
                    or not fields[2].isdecimal() or index == len(expected)):
                raise ValueError(f"Unexpected {suite} record")
            device = (fields[1], int(fields[2]))
            if device[0] in {"CPU", "CPU JIT", "cpp-jit-llvm"} and device[1]:
                raise ValueError(f"Unexpected {suite} host index")
            if index == 0 and fields[3].split(",", key_fields)[:key_fields] != first:
                if not devices:
                    raise ValueError(f"Missing first {suite} program")
                index, column = 1, 0
            if index == 0:
                if device in devices or (not devices and device != ("CPU", 0)):
                    raise ValueError(f"Duplicate or unexpected {suite} device")
                devices.append(device)
            elif device != devices[column]:
                raise ValueError(f"Changed {suite} device order")
            if fields[3] != expected[index]:
                raise ValueError(f"{suite.capitalize()} Warp mismatch at {expected[index].partition(',')[0]}")
            column += 1
            if index and column == len(devices):
                index += 1
                column = 0
    if not passed or not set(required) <= set(devices):
        raise ValueError(f"Missing {suite} results")
    return tuple(devices)

