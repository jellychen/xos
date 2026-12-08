#!/usr/bin/env python3
"""Verify XInput2 scrolling in an isolated Xorg session with a virtual input device."""

import os
from pathlib import Path
import select
import subprocess
import sys
import tempfile
import time

from evdev import AbsInfo, UInput, ecodes as ev


def stop(process: subprocess.Popen) -> None:
    """Stop one test child before releasing its virtual display or input device."""
    if process.poll() is None:
        process.terminate()
        try:
            process.wait(timeout=3)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()


def wait_for_marker(app: subprocess.Popen, marker: bytes) -> None:
    """Wait for the next input stage while preserving application diagnostics."""
    deadline = time.monotonic() + 10
    while (remaining := deadline - time.monotonic()) > 0:
        if not select.select([app.stdout], [], [], remaining)[0]:
            break
        line = app.stdout.readline()
        if line.strip() == marker:
            return
        if not line:
            break
        print(line.decode(errors="replace"), end="")
    raise RuntimeError(f"UI test did not reach {marker.decode()}")


def send_wheel(app: subprocess.Popen, wheel: UInput) -> None:
    """Cross two detents in fractional steps and exercise both directions and axes."""
    wait_for_marker(app, b"X11 scroll fixture ready")
    for index in range(4):
        wheel.write(ev.EV_REL, ev.REL_WHEEL_HI_RES, -60)
        if index % 2 == 1:
            wheel.write(ev.EV_REL, ev.REL_WHEEL, -1)
        wheel.syn()
        time.sleep(0.04)
    wheel.write(ev.EV_REL, ev.REL_HWHEEL_HI_RES, -60)
    wheel.syn()
    time.sleep(0.04)
    wheel.write(ev.EV_REL, ev.REL_WHEEL_HI_RES, 60)
    wheel.syn()
    wait_for_marker(app, b"X11 paced scroll fixture ready")
    wheel.write(ev.EV_REL, ev.REL_WHEEL_HI_RES, -60)
    wheel.syn()


def send_touchpad(pad: UInput, direction: int, pause: float) -> None:
    """Move two separate contacts together and release them after the requested pause."""
    def update(slot: int, x: int, y: int, tracking_id: int | None = None) -> None:
        """Write one contact in a type-B multitouch slot."""
        pad.write(ev.EV_ABS, ev.ABS_MT_SLOT, slot)
        if tracking_id is not None:
            pad.write(ev.EV_ABS, ev.ABS_MT_TRACKING_ID, tracking_id)
        if tracking_id != -1:
            pad.write(ev.EV_ABS, ev.ABS_MT_POSITION_X, x)
            pad.write(ev.EV_ABS, ev.ABS_MT_POSITION_Y, y)

    update(0, 600, 1000, 1)
    pad.write(ev.EV_ABS, ev.ABS_X, 600)
    pad.write(ev.EV_ABS, ev.ABS_Y, 1000)
    pad.write(ev.EV_KEY, ev.BTN_TOUCH, 1)
    pad.write(ev.EV_KEY, ev.BTN_TOOL_FINGER, 1)
    pad.syn()
    time.sleep(0.012)
    update(1, 920, 1000, 2)
    pad.write(ev.EV_KEY, ev.BTN_TOOL_FINGER, 0)
    pad.write(ev.EV_KEY, ev.BTN_TOOL_DOUBLETAP, 1)
    pad.syn()
    time.sleep(0.020)
    for step in range(1, 10):
        y = 1000 + direction * step * 30
        update(0, 600, y)
        update(1, 920, y)
        pad.write(ev.EV_ABS, ev.ABS_Y, y)
        pad.syn()
        time.sleep(0.012)
    time.sleep(pause)
    update(0, 0, 0, -1)
    update(1, 0, 0, -1)
    pad.write(ev.EV_KEY, ev.BTN_TOUCH, 0)
    pad.write(ev.EV_KEY, ev.BTN_TOOL_DOUBLETAP, 0)
    pad.syn()


def run_fixture(tests: Path, device: UInput, scratch: Path, touchpad: bool) -> int:
    """Route evdev reports through Xorg's libinput driver using a private display."""
    config = scratch / "xorg.conf"
    scroll_options = ('    Option "ScrollMethod" "twofinger"\n'
                      '    Option "NaturalScrolling" "false"\n' if touchpad else "")
    config.write_text(f'''Section "ServerFlags"
    Option "AutoAddDevices" "false"
EndSection
Section "ServerLayout"
    Identifier "test"
    Screen "screen"
    InputDevice "pointer" "CorePointer"
EndSection
Section "InputDevice"
    Identifier "pointer"
    Driver "libinput"
    Option "Device" "{device.device.path}"
    Option "AccelProfile" "flat"
{scroll_options}EndSection
Section "Device"
    Identifier "video"
    Driver "dummy"
    VideoRam 16000
EndSection
Section "Monitor"
    Identifier "monitor"
    HorizSync 30-80
    VertRefresh 50-75
    Modeline "1280x800" 83.50 1280 1352 1480 1680 800 803 809 831 -HSync +Vsync
EndSection
Section "Screen"
    Identifier "screen"
    Device "video"
    Monitor "monitor"
    DefaultDepth 24
    SubSection "Display"
        Depth 24
        Modes "1280x800"
    EndSubSection
EndSection
''')
    log = scratch / "xorg.log"
    display_read, display_write = os.pipe()
    with os.fdopen(display_read, "r") as display_pipe, os.fdopen(display_write, "w") as display_fd:
        server = subprocess.Popen(
            ["Xorg", "-config", str(config), "-logfile", str(log), "-displayfd",
             str(display_fd.fileno()), "-nolisten", "tcp", "-noreset", "-ac", "-novtswitch",
             "-sharevts"],
            pass_fds=(display_fd.fileno(),),
        )
        display_fd.close()
        try:
            if not select.select([display_pipe], [], [], 10)[0]:
                raise RuntimeError("Xorg did not allocate a display")
            display = display_pipe.readline().strip()
            if not display.isdecimal():
                raise RuntimeError("Xorg exited before allocating a display")
            app = subprocess.Popen(
                [str(tests), "--native-x11-scroll", "touchpad" if touchpad else "precise"],
                env={**os.environ, "DISPLAY": f":{display}"},
                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, bufsize=0,
            )
            try:
                if touchpad:
                    wait_for_marker(app, b"X11 touchpad fixture ready")
                    send_touchpad(device, -1, 0.14)
                    wait_for_marker(app, b"X11 touchpad fling fixture ready")
                    send_touchpad(device, 1, 0)
                else:
                    send_wheel(app, device)
                output, _ = app.communicate(timeout=8)
                print(output.decode(errors="replace"), end="")
                return app.returncode
            finally:
                stop(app)
        except (RuntimeError, subprocess.TimeoutExpired) as error:
            print(error, file=sys.stderr)
            if log.exists():
                print("\n".join(log.read_text().splitlines()[-55:]), file=sys.stderr)
            return 1
        finally:
            stop(server)


def main() -> int:
    """Run only against a private display and a device created for this test."""
    if len(sys.argv) != 2 and sys.argv[2:] != ["--touchpad"]:
        print("Usage: x11-scroll-uinput.py UI_TESTS [--touchpad]", file=sys.stderr)
        return 2
    tests = Path(sys.argv[1]).resolve(strict=True)
    touchpad = len(sys.argv) == 3
    if touchpad:
        position = AbsInfo(0, 0, 2000, 0, 0, 20)
        capabilities = {
            ev.EV_KEY: [ev.BTN_LEFT, ev.BTN_TOOL_FINGER, ev.BTN_TOOL_DOUBLETAP, ev.BTN_TOUCH],
            ev.EV_ABS: [(ev.ABS_X, position), (ev.ABS_Y, position),
                        (ev.ABS_MT_POSITION_X, position), (ev.ABS_MT_POSITION_Y, position),
                        (ev.ABS_MT_SLOT, AbsInfo(0, 0, 1, 0, 0, 0)),
                        (ev.ABS_MT_TRACKING_ID, AbsInfo(0, 0, 65535, 0, 0, 0))],
        }
        input_properties = [ev.INPUT_PROP_POINTER, ev.INPUT_PROP_BUTTONPAD]
    else:
        capabilities = {
            ev.EV_KEY: [ev.BTN_LEFT, ev.BTN_RIGHT, ev.BTN_MIDDLE],
            ev.EV_REL: [ev.REL_X, ev.REL_Y, ev.REL_WHEEL, ev.REL_HWHEEL,
                        ev.REL_WHEEL_HI_RES, ev.REL_HWHEEL_HI_RES],
        }
        input_properties = []
    with tempfile.TemporaryDirectory(prefix="nxr-xinput2-") as scratch, UInput(
        capabilities, name="NXR XInput2 test touchpad" if touchpad else "NXR XInput2 test wheel",
        bustype=ev.BUS_USB, input_props=input_properties,
    ) as device:
        if device.device is None:
            print("The virtual device has no evdev event node. Check the guest's evdev driver "
                  "and /dev/input device access.", file=sys.stderr)
            return 1
        return run_fixture(tests, device, Path(scratch), touchpad)


if __name__ == "__main__":
    sys.exit(main())
