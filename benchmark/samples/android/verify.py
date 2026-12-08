"""Verify NativeActivity presentation on one dedicated Android emulator."""

import argparse
from pathlib import Path
import re
import struct
import subprocess
import time


PACKAGE = "org.nxr.render.smoke"
ACTIVITY = f"{PACKAGE}/android.app.NativeActivity"


def run_adb(adb, *args, binary=False):
    """Return the result from the selected device and keep waits bounded."""
    return subprocess.check_output([*adb, *args], text=not binary, timeout=45)


def wait_for_log(adb, pid, path, pattern):
    """Wait for a marker from this Activity only and retain its logs for diagnosis."""
    deadline = time.monotonic() + 35
    while time.monotonic() < deadline:
        log = run_adb(adb, "logcat", "-d", "-v", "brief", "--pid", pid,
                      "-s", "NXRRenderSmoke:I", "AndroidRuntime:E")
        path.write_text(log, encoding="utf-8")
        if "NXR_WINDOW_FAILED" in log or "FATAL EXCEPTION" in log:
            raise RuntimeError(f"NativeActivity failed. See {path}")
        if match := re.search(pattern, log):
            return match
        time.sleep(0.3)
    raise RuntimeError(f"Missing {pattern!r} from pid {pid}. See {path}")


def decode_rgb(png):
    """Decode an Android screenshot into tightly packed RGB bytes."""
    return subprocess.check_output(
        ["ffmpeg", "-v", "error", "-i", "pipe:0", "-frames:v", "1",
         "-f", "rawvideo", "-pix_fmt", "rgb24", "pipe:1"],
        input=png, timeout=8)


def capture_visible_frame(adb, path, landscape):
    """Save a stable frame only when the box and HUD reach their screen positions."""
    deadline = time.monotonic() + 15
    previous = None
    while time.monotonic() < deadline:
        png = run_adb(adb, "exec-out", "screencap", "-p", binary=True)
        width, height = struct.unpack_from(">II", png, 16)
        if (width > height) == landscape:
            pixels = decode_rgb(png)
            offset = (width * (height // 2) + width // 2) * 3
            red, green, blue = pixels[offset:offset + 3]
            hud_offset = (width * 12 + 12) * 3
            hud = tuple(pixels[hud_offset:hud_offset + 3])
            # The orange center alone also matches a rotated or stretched swapchain image.
            box_visible = red >= 180 and 25 <= green <= 180 and blue < 115
            hud_in_corner = hud[0] < 90 and hud[1] > 150 and hud[2] > 175
            frame = width, height, red, green, blue, hud
            if box_visible and hud_in_corner:
                if frame == previous:
                    path.write_bytes(png)
                    return
                previous = frame
            else:
                previous = None
        time.sleep(0.35)
    raise RuntimeError(f"No visible render at the expected orientation for {path}")


def verify_backend(adb, backend, output, skia, required_driver):
    """Check one explicit backend through attach, reattach and landscape resize."""
    path = output / f"{backend}-activity.log"
    present = rf"NXR_WINDOW_PRESENTED backend={backend} generation="
    launch = ["-n", ACTIVITY, "--ez", "vulkan", str(backend == "vulkan").lower(),
              "--ez", "skia", str(skia).lower()]
    run_adb(adb, "shell", "cmd", "window", "user-rotation", "lock", "0")
    run_adb(adb, "shell", "am", "force-stop", PACKAGE)
    launch_result = run_adb(adb, "shell", "am", "start", "-W", *launch)
    try:
        pid = run_adb(adb, "shell", "pidof", "-s", PACKAGE).strip()
    except subprocess.CalledProcessError as error:
        # A library load error can kill the Activity before pidof can return its PID.
        startup = run_adb(adb, "logcat", "-d", "-t", "600",
                          "-s", "NXRRenderSmoke:I", "AndroidRuntime:E", "libc:F")
        path.write_text(launch_result + "\n" + startup, encoding="utf-8")
        raise RuntimeError(f"NativeActivity exited before its first frame. See {path}") from error
    first = wait_for_log(
        adb, pid, path, present + r"1 extent=(\d+)x(\d+) source=repainted driver=([^\n]+)")
    width, height, driver = first.groups()
    # A backend can be available while running on a software device. Pin the reported driver
    # when qualifying a particular GPU, and require it to survive both window changes.
    driver = driver.rstrip("\r")
    if required_driver and required_driver.casefold() not in driver.casefold():
        raise RuntimeError(f"{backend} selected {driver!r}, expected {required_driver!r}. See {path}")
    same_driver = re.escape(driver) + r"(?=\r?\n|\Z)"
    log = path.read_text(encoding="utf-8")
    if (not int(width) < int(height) or "NXR_FBX_ASCII_LOADED" not in log
            or "NXR_DRACO_ANIMATION_MATCHED" not in log):
        raise RuntimeError(f"Missing portrait setup, FBX import or animated Draco comparison. See {path}")
    if skia != ("NXR_GPU_SKIA_ACTIVE" in log):
        raise RuntimeError(f"Activity did not exercise the requested HUD painter. See {path}")
    capture_visible_frame(adb, output / f"{backend}-presented.png", landscape=False)

    run_adb(adb, "shell", "input", "keyevent", "KEYCODE_HOME")
    wait_for_log(adb, pid, path, r"NXR_WINDOW_DETACHED generation=1\b")
    if "NXR_DETACHED_VIEWS_RETAINED generation=1" not in path.read_text(encoding="utf-8"):
        raise RuntimeError(f"View images were not checked after detaching. See {path}")
    run_adb(adb, "shell", "am", "start", "-W", "--activity-reorder-to-front", *launch)
    wait_for_log(
        adb, pid, path, present + rf"2 extent={width}x{height} source=retained driver=" + same_driver)
    capture_visible_frame(adb, output / f"{backend}-reattached.png", landscape=False)
    compare_reattached(output, backend)

    run_adb(adb, "shell", "cmd", "window", "user-rotation", "lock", "1")
    wait_for_log(
        adb, pid, path,
        present + rf"\d+ extent={height}x{width} source=repainted driver=" + same_driver)
    capture_visible_frame(adb, output / f"{backend}-landscape.png", landscape=True)
    painter = "Skia" if skia else "Canvas2D"
    print(f"{backend}/{painter}: pid {pid}, {width}×{height} → {height}×{width}, {driver}",
          flush=True)


def region_error(first, second, width, bounds):
    """Measure the mean RGB byte difference over a rectangle in the screenshot."""
    left, top, right, bottom = bounds
    errors = 0
    for y in range(top, bottom):
        start, end = (y * width + left) * 3, (y * width + right) * 3
        errors += sum(abs(a - b) for a, b in zip(first[start:end], second[start:end]))
    return errors / ((right - left) * (bottom - top) * 3)


def compare_reattached(output, backend):
    """Check retained scene and HUD pixels across a same-size native window replacement."""
    before = (output / f"{backend}-presented.png").read_bytes()
    after = (output / f"{backend}-reattached.png").read_bytes()
    width, height = struct.unpack_from(">II", before, 16)
    if (width, height) != struct.unpack_from(">II", after, 16):
        raise RuntimeError(f"{backend} replaced the window with a different extent")
    before_rgb, after_rgb = decode_rgb(before), decode_rgb(after)
    # Compare the scene interior and HUD separately to exclude system navigation overlays.
    scene = (width // 8, height // 8, width * 7 // 8, height * 7 // 8)
    hud = (7, 7, 41, 21)
    if any(region_error(before_rgb, after_rgb, width, region) for region in (scene, hud)):
        raise RuntimeError(f"{backend} changed retained scene or HUD pixels after reattaching")


def compare_landscape(output, skia):
    """Compare the scene and HUD separately, away from the Android navigation bar."""
    gles_png = (output / "gles-landscape.png").read_bytes()
    vulkan_png = (output / "vulkan-landscape.png").read_bytes()
    width, height = struct.unpack_from(">II", gles_png, 16)
    if (width, height) != struct.unpack_from(">II", vulkan_png, 16):
        raise RuntimeError("The GLES and Vulkan screenshots have different extents")

    gles = decode_rgb(gles_png)
    vulkan = decode_rgb(vulkan_png)
    scene = (width // 8, height // 8, width * 7 // 8, height * 7 // 8)
    scene_error = region_error(gles, vulkan, width, scene)
    hud_error = region_error(gles, vulkan, width, (7, 7, 41, 21))
    print(f"Landscape GLES/Vulkan mean RGB error, scene {scene_error:.4f}/255, "
          f"HUD {hud_error:.4f}/255", flush=True)
    if max(scene_error, hud_error) > 0.5:
        raise RuntimeError("Landscape scene or HUD differs between GLES and Vulkan")

    # The small dot only exists in the Skia painter. Check it in both actual window screenshots.
    dot = (14 * width + 36) * 3
    expected = (32, 191, 223) if skia else (32, 48, 64)
    if any(abs(a - b) > 2 for frame in (gles, vulkan)
           for a, b in zip(frame[dot:dot + 3], expected)):
        raise RuntimeError("Presented HUD does not match the requested painter")


def main():
    """Install the signed sample and capture both backends on the specified emulator."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("apk", type=Path)
    parser.add_argument("--serial", required=True)
    parser.add_argument("--adb", default="adb")
    parser.add_argument("--port", type=int, default=5037)
    parser.add_argument("--output", type=Path, default=Path("build/model-reference/android-surface"))
    parser.add_argument("--skia", action="store_true", help="Require the GPU Ganesh HUD")
    parser.add_argument("--gles-driver", help="Required substring in the reported GLES driver")
    parser.add_argument("--vulkan-driver", help="Required substring in the reported Vulkan device")
    args = parser.parse_args()
    adb = [args.adb, "-P", str(args.port), "-s", args.serial]
    if run_adb(adb, "shell", "getprop", "ro.kernel.qemu").strip() != "1":
        parser.error("Select a dedicated Android emulator for the rotation test")
    args.output.mkdir(parents=True, exist_ok=True)
    prior_rotation = run_adb(adb, "shell", "cmd", "window", "user-rotation").split()
    run_adb(adb, "install", "--no-streaming", "-r", str(args.apk))
    run_adb(adb, "shell", "input", "keyevent", "82")
    try:
        for backend, driver in (("gles", args.gles_driver), ("vulkan", args.vulkan_driver)):
            verify_backend(adb, backend, args.output, args.skia, driver)
        compare_landscape(args.output, args.skia)
    finally:
        run_adb(adb, "shell", "cmd", "window", "user-rotation", *prior_rotation)


if __name__ == "__main__":
    main()
