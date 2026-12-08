"""Drive the MiniOS desktop with QMP and check the actual framebuffer."""

import json
import os
from pathlib import Path
import select
import shlex
import subprocess
import tempfile
import time


class Monitor:
    """Minimal QEMU Machine Protocol client with bounded waits."""

    def __init__(self, process, timeout):
        self.process = process
        self.timeout = timeout
        self.buffer = bytearray()
        if "QMP" not in self.receive():
            raise AssertionError("QEMU did not send its QMP greeting")
        self.command("qmp_capabilities")

    def receive(self):
        deadline = time.monotonic() + self.timeout
        while (end := self.buffer.find(b"\n")) < 0:
            wait = max(0, deadline - time.monotonic())
            ready, _, _ = select.select([self.process.stdout], [], [], wait)
            if not ready:
                raise AssertionError("Timed out waiting for QMP")
            data = os.read(self.process.stdout.fileno(), 4096)
            if not data:
                raise AssertionError("QEMU closed the monitor")
            self.buffer.extend(data)
        line = bytes(self.buffer[:end])
        del self.buffer[:end + 1]
        return json.loads(line)

    def command(self, name, **arguments):
        request = {"execute": name, "arguments": arguments}
        self.process.stdin.write(json.dumps(request).encode() + b"\n")
        self.process.stdin.flush()
        while True:
            reply = self.receive()
            if "return" in reply:
                return reply["return"]
            if "error" in reply:
                raise AssertionError(f"QMP {name}: {reply['error']}")

    def key(self, name, modifier=None):
        def event(code, down):
            return {"type": "key", "data": {"down": down, "key": {"type": "qcode", "data": code}}}
        events = [event(name, True), event(name, False)]
        modifiers = (modifier,) if isinstance(modifier, str) else modifier or ()
        events = [*(event(code, True) for code in modifiers), *events,
                  *(event(code, False) for code in reversed(modifiers))]
        self.command("input-send-event", events=events)

    def type_line(self, text):
        """Type a US-layout command followed by Return."""
        keys = {" ": ("spc", None), "-": ("minus", None), ".": ("dot", None),
                "/": ("slash", None), "|": ("backslash", "shift"), ">": ("dot", "shift"),
                "=": ("equal", None), "_": ("minus", "shift")}
        for character in text:
            default = (character.lower(), "shift") if character.isupper() else (character, None)
            key, modifier = keys.get(character, default)
            self.key(key, modifier)
            # Send human-paced reports within the bounded VirtIO event queue.
            time.sleep(0.015)
        self.key("ret")

    def pointer(self, x, y, pressed=None):
        events = [
            {"type": "abs", "data": {"axis": "x", "value": round(x * 32767 / 799)}},
            {"type": "abs", "data": {"axis": "y", "value": round(y * 32767 / 599)}},
        ]
        if pressed is not None:
            events.append({"type": "btn", "data": {"button": "left", "down": pressed}})
        self.command("input-send-event", events=events)

    def capture(self, filename):
        self.command("screendump", filename=str(filename))
        magic, size, max_value, pixels = filename.read_bytes().split(b"\n", 3)
        if magic != b"P6" or size != b"800 600" or max_value != b"255":
            return None
        if len(pixels) != 800 * 600 * 3:
            raise AssertionError("Truncated graphical framebuffer")
        return pixels


def expect_pixel(monitor, capture, x, y, color):
    """Wait for a specific UI state rather than depending on repaint timing."""
    deadline = time.monotonic() + monitor.timeout
    wanted = color.to_bytes(3, byteorder="big")
    offset = (y * 800 + x) * 3
    observed = None
    while time.monotonic() < deadline:
        pixels = monitor.capture(capture)
        if pixels is not None:
            observed = pixels[offset:offset + 3]
            if observed == wanted:
                return
        time.sleep(0.02)
    raise AssertionError(f"Desktop pixel ({x}, {y}) is {observed!r}, expected {wanted!r}")


def expect_ink(monitor, capture, x, y, width, height, color):
    """Wait for foreground glyph pixels inside a known terminal row."""
    deadline = time.monotonic() + monitor.timeout
    wanted = color.to_bytes(3, byteorder="big")
    while time.monotonic() < deadline:
        pixels = monitor.capture(capture)
        if pixels is not None:
            for row in range(y, y + height):
                for column in range(x, x + width):
                    offset = (row * 800 + column) * 3
                    if pixels[offset:offset + 3] == wanted:
                        return
        time.sleep(0.02)
    raise AssertionError(f"No terminal glyph drawn in region ({x}, {y}, {width}, {height})")


def check_terminal_tabs(monitor, capture):
    """Drive independent shells and wait for an inactive tab to drain a long write."""
    monitor.type_line("mkdir /first")
    monitor.type_line("cd /first")
    monitor.type_line("pwd > /tab-a")

    monitor.pointer(480, 141, True)  # Add a second tab.
    monitor.pointer(480, 141, False)
    expect_pixel(monitor, capture, 467, 154, 0xF1DCD6)
    expect_ink(monitor, capture, 252, 180, 36, 12, 0xF1E7F6)
    monitor.type_line("pwd > /tab-b")

    monitor.key("pgup", modifier="ctrl")
    expect_pixel(monitor, capture, 387, 154, 0xF1DCD6)
    monitor.type_line("pty-check stream")
    monitor.key("pgdn", modifier="ctrl")
    expect_pixel(monitor, capture, 467, 154, 0xF1DCD6)
    monitor.type_line("echo go > /tab-go")
    monitor.type_line("pty-check wait")
    # This marker cannot appear until the inactive tab has accepted all its output.
    expect_ink(monitor, capture, 252, 180, 108, 305, 0x80CAD1)

    monitor.pointer(396, 141, True)
    monitor.pointer(396, 141, False)
    expect_pixel(monitor, capture, 387, 154, 0xF1DCD6)
    expect_ink(monitor, capture, 252, 180, 60, 305, 0xCC6066)
    monitor.key("pgup", modifier="shift")
    expect_ink(monitor, capture, 252, 180, 84, 305, 0x8ED6A0)
    monitor.key("pgdn", modifier="shift")
    expect_ink(monitor, capture, 252, 180, 60, 305, 0xCC6066)

    monitor.key("t", modifier=("ctrl", "shift"))
    expect_pixel(monitor, capture, 547, 154, 0xF1DCD6)
    expect_ink(monitor, capture, 252, 180, 36, 12, 0xF1E7F6)
    monitor.key("t", modifier=("ctrl", "shift"))  # The tab limit leaves the selected shell intact.
    monitor.key("w", modifier=("ctrl", "shift"))
    expect_pixel(monitor, capture, 467, 154, 0xF1DCD6)
    expect_ink(monitor, capture, 252, 180, 108, 305, 0x80CAD1)
    monitor.pointer(530, 141, True)  # Close the selected tab using its title bar control.
    monitor.pointer(530, 141, False)
    expect_pixel(monitor, capture, 387, 154, 0xF1DCD6)
    expect_ink(monitor, capture, 252, 180, 60, 305, 0xCC6066)

    # Reuse the released tab and leave a live shell for the desktop teardown.
    monitor.key("t", modifier=("ctrl", "shift"))
    expect_pixel(monitor, capture, 467, 154, 0xF1DCD6)
    expect_ink(monitor, capture, 252, 180, 36, 12, 0xF1E7F6)
    expect_pixel(monitor, capture, 252, 214, 0x211925)
    monitor.key("pgup", modifier="ctrl")
    expect_pixel(monitor, capture, 387, 154, 0xF1DCD6)


def check_desktop(make, boot, settings, timeout, build, cwd, python=False, uefi=False, pty=False):
    """Verify damage rendering, pointer input, the shell, and disk persistence."""
    disk = Path(build) / "desktop-data.raw"
    disk.write_bytes(bytes(1024 * 1024))
    settings = (*settings, f"DISK={disk}")
    serial = Path(build) / "desktop-serial.log"
    capture = Path(build) / "desktop.ppm"
    if uefi:
        make(*settings, "uefi-image")
    run_target = "run-uefi-desktop-command" if uefi else "run-desktop-command"
    launch = shlex.split(make(*settings, run_target, capture=True))
    launch.extend(["-display", "none", "-qmp", "stdio", "-serial", f"file:{serial}"])
    with tempfile.TemporaryFile() as diagnostics:
        process = subprocess.Popen(launch, cwd=cwd, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                   stderr=diagnostics)
        try:
            monitor = Monitor(process, max(timeout, 15) if uefi else timeout)
            expect_pixel(monitor, capture, 12, 85, 0x47334A)  # Files is active
            expect_pixel(monitor, capture, 2, 594, 0x2B222D)  # First complete frame
            monitor.timeout = timeout

            monitor.key("meta_l")
            expect_pixel(monitor, capture, 239, 186, 0x2F2536)
            monitor.key("down")
            expect_pixel(monitor, capture, 260, 303, 0x47334A)
            monitor.key("esc")  # Return to Files without opening the selection.
            expect_pixel(monitor, capture, 239, 186, 0xFBF8FB)

            monitor.pointer(43, 150, True)
            monitor.pointer(43, 150, False)
            expect_pixel(monitor, capture, 12, 153, 0x47334A)  # Notes opened by the tablet

            monitor.pointer(351, 131, True)
            monitor.pointer(390, 168)
            monitor.pointer(390, 168, False)
            expect_pixel(monitor, capture, 231, 114, 0x614D61)  # title underneath was exposed
            expect_pixel(monitor, capture, 480, 157, 0x36263B)  # moved title in front

            monitor.key("up", modifier="meta_l")
            expect_pixel(monitor, capture, 95, 43, 0x36263B)  # Work area is covered
            monitor.key("down", modifier="meta_l")
            expect_pixel(monitor, capture, 480, 157, 0x36263B)  # Floating bounds restored
            expect_pixel(monitor, capture, 95, 43, 0x2E1837)  # Wallpaper exposed again

            monitor.key("tab", modifier="meta_l")
            expect_pixel(monitor, capture, 12, 85, 0x47334A)  # Switch to Files
            monitor.key("tab", modifier="meta_l")
            expect_pixel(monitor, capture, 12, 153, 0x47334A)  # Switch back to Notes

            for key in ("m", "i", "n", "i", "o", "s"):
                monitor.key(key)
            expect_pixel(monitor, capture, 775, 202, 0x9B3D28)  # Save becomes active
            monitor.key("s", modifier="ctrl")
            expect_pixel(monitor, capture, 775, 202, 0xFBF8FB)  # Save succeeded

            monitor.key("f3")
            expect_pixel(monitor, capture, 12, 227, 0x47334A)  # Terminal is active
            expect_ink(monitor, capture, 252, 180, 36, 12, 0xF1E7F6)  # sh$ arrived
            monitor.type_line("echo abc | wc -c > /terminal.txt")
            monitor.type_line("cat /terminal.txt")
            expect_ink(monitor, capture, 252, 214, 12, 12, 0xF1E7F6)  # command output
            monitor.key("z")
            monitor.key("c", modifier="ctrl")
            expect_ink(monitor, capture, 252, 248, 36, 12, 0xF1E7F6)  # fresh prompt

            # Minimize and restore from the dock while keeping the same terminal transcript.
            monitor.pointer(682, 145, True)
            monitor.pointer(682, 145, False)
            expect_pixel(monitor, capture, 12, 227, 0x2B222D)
            monitor.pointer(44, 227, True)
            monitor.pointer(44, 227, False)
            expect_pixel(monitor, capture, 12, 227, 0x47334A)
            expect_ink(monitor, capture, 252, 214, 12, 12, 0xF1E7F6)

            # Tear down a still-blocked shell and reopen without leaking a descriptor or process.
            monitor.pointer(756, 141, True)
            monitor.pointer(756, 141, False)
            expect_pixel(monitor, capture, 12, 227, 0x2B222D)
            monitor.key("meta_l")
            expect_pixel(monitor, capture, 239, 186, 0x2F2536)
            monitor.key("down")
            monitor.key("ret")
            expect_ink(monitor, capture, 252, 180, 36, 12, 0xF1E7F6)
            expect_pixel(monitor, capture, 252, 214, 0x211925)
            if python:
                monitor.type_line("micropython -X heapsize=64K /bin/verify_python.py")
                expect_ink(monitor, capture, 252, 214, 60, 12, 0xF1E7F6)
            if pty:
                monitor.type_line("pty-check screen")
                expect_pixel(monitor, capture, 252, 180, 0x211925)  # CSI erased the initial prompt
                expect_ink(monitor, capture, 324, 214, 72, 12, 0x8ED6A0)
                monitor.key("up")
                expect_ink(monitor, capture, 252, 180, 96, 12, 0xF1E7F6)  # Primary screen restored
                expect_ink(monitor, capture, 252, 231, 36, 12, 0xF1E7F6)  # App read the arrow key
                monitor.type_line("cat > /ptyjob")
                monitor.type_line("before")
                expect_ink(monitor, capture, 252, 248, 72, 12, 0xF1E7F6)
                monitor.key("z", modifier="ctrl")
                expect_ink(monitor, capture, 252, 265, 72, 12, 0xF1E7F6)  # Job stopped
                monitor.type_line("fg")
                monitor.type_line("after")
                monitor.key("d", modifier="ctrl")  # Canonical EOF finishes cat
                monitor.type_line("echo resumed > /ptydone")
                check_terminal_tabs(monitor, capture)
            monitor.key("d", modifier="ctrl")

            # Changing and saving the note commits the directory alongside the terminal result.
            monitor.key("f2")
            monitor.key("1", modifier="shift")
            expect_pixel(monitor, capture, 775, 202, 0x9B3D28)
            monitor.key("s", modifier="ctrl")
            expect_pixel(monitor, capture, 775, 202, 0xFBF8FB)

            monitor.pointer(707, 17, True)
            monitor.pointer(707, 17, False)
            deadline = time.monotonic() + timeout
            while b"mini> " not in serial.read_bytes():
                if time.monotonic() >= deadline:
                    raise AssertionError("Desktop did not return to the console")
                time.sleep(0.02)
        except (AssertionError, OSError) as error:
            diagnostics.seek(0)
            log = serial.read_text(errors="replace") if serial.exists() else ""
            raise RuntimeError(f"{error}\n{log}{diagnostics.read().decode(errors='replace')}") from error
        finally:
            process.terminate()
            try:
                process.communicate(timeout=2)
            except subprocess.TimeoutExpired:
                process.kill()
                process.communicate()

    def check_saved_note(console):
        console.expect(b"MiniOS arm64\r\nmini> ")
        console.send(b"sh\r")
        console.expect(b"sh\r\nsh$ ")
        console.send(b"cat /notes.txt\r")
        console.expect(b"cat /notes.txt\r\nminios!sh$ ")
        console.send(b"cat /terminal.txt\r")
        console.expect(b"cat /terminal.txt\r\n4\r\nsh$ ")
        if pty:
            console.send(b"cat /ptyjob\r")
            console.expect(b"cat /ptyjob\r\nbefore\r\nafter\r\nsh$ ")
            console.send(b"cat /ptydone\r")
            console.expect(b"cat /ptydone\r\nresumed\r\nsh$ ")
            console.send(b"cat /tab-a\r")
            console.expect(b"cat /tab-a\r\n/first\r\nsh$ ")
            console.send(b"cat /tab-b\r")
            console.expect(b"cat /tab-b\r\n/\r\nsh$ ")
        if python:
            console.send(b"cat /python-result\r")
            console.expect(b"cat /python-result\r\nMiniOS Python\r\nsh$ ")

    boot(settings, "run-disk-command", timeout, check_saved_note)
    make(*settings, "uefi-size-check" if uefi else "size-check")
    mode = "UEFI " if uefi else ""
    print(f"arm64 {mode}desktop launcher, window controls, terminal pipeline and persistent files: PASS", flush=True)
    if pty:
        print(f"arm64 {mode}desktop PTY, ANSI screen, Ctrl+Z/fg, isolated tabs and scrollback: PASS",
              flush=True)
    if python:
        print("arm64 MicroPython via the desktop terminal: PASS", flush=True)
