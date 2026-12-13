"""Exercise driver rebinding and QEMU pc ACPI PCI insertion and eject."""

from contextlib import ExitStack
import os
from pathlib import Path
import select
import tempfile
import time
from types import SimpleNamespace

from desktop import Monitor


def check_rebind(console, arch):
    pc = arch in ("x86", "x64")
    name = b"pci-uart" if pc else b"board-reg"
    loaded = name + (b" loaded 0\r\n" if pc else b" loaded 1\r\n")
    console.command(b"drivers", loaded)
    console.command(b"driver load " + name, b"driver error\r\n")
    console.command(b"driver unload " + name, b"ok\r\n")
    console.command(b"drivers", name + b" unloaded\r\n")
    console.command(b"aux test" if pc else b"board", b"unavailable\r\n")
    console.command(b"driver load " + name, b"ok\r\n")
    console.command(b"driver retry", b"ok\r\n")
    console.command(b"drivers", loaded)
    if not pc:
        console.send(b"board\r")
        console.expect(b"board\r\n")
        value = console.line()
        if not value.isdigit() or (arch.startswith("arm") and not int(value)):
            raise AssertionError(f"Unexpected board register on {arch}: {value!r}")
        console.expect(b"mini> ")


def check_hotplug(boot, settings, arch, timeout):
    with tempfile.TemporaryDirectory() as tmp, ExitStack() as stack:
        def channel(name):
            path = Path(tmp) / name
            os.mkfifo(path)
            return stack.enter_context(open(path, "r+b", buffering=0))

        monitor = SimpleNamespace(stdin=channel("control.in"), stdout=channel("control.out"))
        incoming = channel("aux.in")
        outgoing = channel("aux.out")

        def exercise(console):
            console.expect(f"MiniOS {arch}\r\nmini> ".encode())
            qmp = Monitor(monitor, timeout)
            def verify_pci():
                expected = []
                def collect(devices):
                    for item in devices:
                        ident = item["id"]
                        name = f'{item["bus"]}.{item["slot"]}.{item["function"]}'
                        expected.append(f'{name} {ident["vendor"] | (ident["device"] << 16)}')
                        collect(item.get("pci_bridge", {}).get("devices", []))
                collect(qmp.command("query-pci")[0]["devices"])
                console.send(b"pci\r")
                console.expect(b"pci\r\n")
                found = [console.line().decode().strip() for _ in expected]
                console.expect(b"mini> ")
                if sorted(found) != sorted(expected):
                    raise AssertionError((found, expected))

            verify_pci()
            console.command(b"pci-rng", b"unavailable\r\n")
            for cycle in range(2):
                qmp.command("device_add", driver="pci-serial", id="uart", addr=hex(5 + cycle), chardev="aux")
                time.sleep(0.12)
                console.command(b"drivers", b"pci-uart loaded 1\r\n")
                console.command(b"driver unload pci-uart", b"ok\r\n")
                console.command(b"aux closed", b"unavailable\r\n")
                console.command(b"driver load pci-uart", b"ok\r\n")
                payload = f"round{cycle}".encode()
                console.command(b"aux " + payload, b"ok\r\n")
                if not select.select([outgoing], [], [], timeout)[0] or outgoing.read(64) != payload:
                    raise AssertionError("PCI serial transmit failed")
                incoming.write(b"A")
                time.sleep(0.05)
                console.command(b"aux-read", b"65\r\n")
                qmp.command("device_add", driver="virtio-rng-pci", id="entropy",
                            addr=hex(8 + cycle), **{"disable-modern": True})
                time.sleep(0.12)
                verify_pci()
                samples = []
                observed = set()
                for _ in range(16):
                    start = time.monotonic_ns()
                    console.send(b"pci-rng\r")
                    console.expect(b"pci-rng\r\n")
                    value = console.line()
                    if not value.isdigit():
                        raise AssertionError(value)
                    observed.add(int(value))
                    console.expect(b"mini> ")
                    samples.append(time.monotonic_ns() - start)
                if len(observed) < 2:
                    raise AssertionError("Entropy samples did not change")
                print(f"{arch} PCI RNG {cycle} ns {samples}", flush=True)
                qmp.command("device_del", id="entropy")
                deadline = time.monotonic() + timeout
                while any(d["qdev_id"] == "entropy" for d in qmp.command("query-pci")[0]["devices"]):
                    if time.monotonic() > deadline:
                        raise AssertionError("Entropy device eject timed out")
                    time.sleep(0.02)
                console.command(b"pci-rng", b"unavailable\r\n")
                console.command(b"mem", b"free pages 16/16\r\n")
                verify_pci()
                qmp.command("device_del", id="uart")
                deadline = time.monotonic() + timeout
                while any(item["qdev_id"] == "uart" for item in qmp.command("query-pci")[0]["devices"]):
                    if time.monotonic() > deadline:
                        raise AssertionError("Guest did not acknowledge PCI eject")
                    time.sleep(0.02)
                console.command(b"drivers", b"pci-uart loaded 0\r\n")
                console.command(b"aux removed", b"unavailable\r\n")

        boot(settings, "run-command", timeout, exercise, (
            "-device", "pci-bridge,chassis_nr=1,id=bridge,addr=0x4",
            "-device", "pci-testdev,bus=bridge",
            "-chardev", f"pipe,id=control,path={tmp}/control", "-mon", "chardev=control,mode=control",
            "-chardev", f"pipe,id=aux,path={tmp}/aux",
        ))
    print(f"{arch} PCI UART insert, rebind, TX/RX, eject and reinsertion: PASS", flush=True)
