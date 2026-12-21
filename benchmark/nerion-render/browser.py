"""Run the WebGPU smoke test in an isolated headless Chromium profile on loopback."""

import argparse
from contextlib import contextmanager
import errno
import hashlib
from http.server import BaseHTTPRequestHandler, HTTPServer
import json
from pathlib import Path
import subprocess
import tempfile
import time

PAGE = b"""<!doctype html><meta charset="utf-8"><canvas id="canvas"></canvas><script>
function report(line) {
    fetch('/result', {method: 'POST', body: String(line)});
}
var Module = {print: report, printErr: report, onAbort: report};
Module.onMixFrame = (spatial, frame, data) => {
    fetch('/frame/' + spatial + '/' + frame, {method: 'POST', body: data})
        .then(response => { if (!response.ok) report("Error capturing canvas"); })
        .catch(report);
};
console.error = (...line) => report("Error " + line.join(" "));
window.onerror = report;
window.onunhandledrejection = e => report(e.reason);
</script><script src="/nerion_render_webgpu.js"></script>"""


@contextmanager
def profile_directory(folder):
    """Allow Chromium helpers to finish closing cache files before cleaning this profile."""
    profile = tempfile.TemporaryDirectory(dir=folder)
    try:
        yield profile.name
    finally:
        for attempt in range(10):
            try:
                profile.cleanup()
                break
            except OSError as error:
                if error.errno != errno.ENOTEMPTY or attempt == 9:
                    raise
                time.sleep(0.1)


def playback_hashes(path, backend):
    """Require stable, full-size linear frames for the same nested graph on the native device."""
    result = {}
    for entry in json.loads(path.read_text(encoding="utf-8")):
        preset = entry["preset"]
        if entry["backend"] != backend or preset not in ("forward", "spatial"):
            continue
        runs = entry["runs"]
        if (preset in result or entry["frames"] != 60 or entry["transfer"] != "linear"
                or entry["msaa"] != 1 or not runs):
            raise ValueError(f"Incompatible native playback data for {backend} {preset}")
        reference = runs[0]["hashes"]
        if (set(reference) != {"initial", "middle", "final"} or len(set(reference.values())) != 3
                or any(r["hashes"] != reference for r in runs)):
            raise ValueError(f"Inconsistent native frame hashes for {backend} {preset}")
        result[preset] = reference
    if len(result) != 2:
        raise ValueError(f"Missing native playback data for {backend}")
    return result


def run(executable, folder, capture=None, reference=None):
    """Serve only the compiled test, collecting its result before releasing the browser."""
    messages = []
    expected = {f"/frame/{variant}/{number}": (name, label)
                for variant, name in enumerate(("forward", "spatial"))
                for number, label in zip((0, 30, 60), ("initial", "middle", "final"))}
    received = {}
    resources = {
        "/": ("text/html", PAGE),
        "/nerion_render_webgpu.js": ("text/javascript", (folder/"nerion_render_webgpu.js").read_bytes()),
        "/nerion_render_webgpu.wasm": ("application/wasm", (folder/"nerion_render_webgpu.wasm").read_bytes()),
    }

    class Handler(BaseHTTPRequestHandler):
        """Serve the two files and allow the test to signal completion."""

        def do_GET(self):
            if self.path not in resources:
                self.send_error(404)
                return
            content_type, data = resources[self.path]
            self.send_response(200)
            self.send_header("Content-Type", content_type)
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)

        def do_POST(self):
            size = int(self.headers.get("Content-Length", 0))
            if self.path in expected and self.path not in received and size == 1280 * 720 * 4:
                pixels = self.rfile.read(size)
                if len(pixels) != size:
                    self.send_error(400)
                    return
                preset, label = expected[self.path]
                if capture:
                    destination = capture / preset
                    destination.mkdir(parents=True, exist_ok=True)
                    (destination / (label + ".rgba")).write_bytes(pixels)
                received[self.path] = hashlib.sha256(pixels).hexdigest()
                self.send_response(204)
                self.end_headers()
                return
            if self.path != "/result" or not 0 < size <= 65536:
                self.send_error(400)
                return
            line = self.rfile.read(size).decode("utf-8", errors="replace")
            print(line, flush=True)
            messages.append(line)
            self.send_response(204)
            self.end_headers()

        def log_message(self, *_):
            pass

    with profile_directory(folder) as profile, HTTPServer(("127.0.0.1", 0), Handler) as server:
        server.timeout = 0.25
        command = [executable, "--headless", "--enable-gpu", "--no-first-run",
                   "--no-default-browser-check", "--disable-background-networking",
                   "--user-data-dir=" + profile, f"http://127.0.0.1:{server.server_port}/"]
        stop = time.monotonic() + 40
        with subprocess.Popen(command) as browser:
            try:
                while time.monotonic() < stop and browser.poll() is None:
                    server.handle_request()
                    if any("failed" in line.lower() or "error" in line.lower() for line in messages):
                        return 1
                    if len(received) == len(expected) and any(
                            line.startswith("Verified WebGPU GGX on ") for line in messages):
                        if reference:
                            changed = [name for name, (preset, label) in expected.items()
                                       if received[name] != reference[preset][label]]
                            if changed:
                                raise ValueError(f"WebGPU canvas differs from native frames {changed}")
                            print("Verified six full WebGPU canvas frames against native playback")
                        return 0
                raise RuntimeError("Browser exited or WebGPU timed out")
            finally:
                browser.terminate()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable")
    parser.add_argument("folder", type=Path)
    parser.add_argument("--capture", type=Path, help="Retain six browser canvas RGBA8 snapshots")
    parser.add_argument("--compare-study", type=Path, help="Native playback.py --save-study JSON")
    parser.add_argument("--backend", default="dawn", help="Native reference device in the study")
    args = parser.parse_args()
    reference = playback_hashes(args.compare_study, args.backend) if args.compare_study else None
    raise SystemExit(run(args.executable, args.folder.resolve(), args.capture, reference))
