"""Compare desktop HTTP routing and CSS layout in the native demo and Chrome."""

from __future__ import annotations

import argparse
from contextlib import contextmanager
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
from pathlib import Path
from queue import Empty, Queue
import subprocess
from tempfile import TemporaryDirectory
from threading import Thread
from urllib.parse import urlsplit


DESKTOP_PAGE = b"""<!doctype html>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<style>
  body { margin: 0 }
  main { width: min(360px, 100%); display: grid; grid-template-columns: 1fr 2fr; gap: 12px }
  section { height: 40px; display: flex; align-items: center; justify-content: center }
  span { width: 28px; height: 18px; background: #2460a0; border-radius: 4px }
</style>
<main><section><span></span></section><section><span></span></section></main>
<script>
  requestAnimationFrame(() => {
    const rectangles = Array.from(document.querySelectorAll('section, span'), element => {
      const {x, y, width, height} = element.getBoundingClientRect();
      return [x, y, width, height];
    });
    fetch('/metrics', {method: 'POST', body: JSON.stringify(rectangles)});
  });
</script>
"""

FALLBACK_PAGE = b"""<!doctype html>
<p>Limited page</p>
<script>fetch('/metrics', {method: 'POST', body: 'null'});</script>
"""


class Fixture(BaseHTTPRequestHandler):
    """Serve the full document only to clients with a desktop browser product token."""

    results: Queue = Queue()

    def do_GET(self):
        if urlsplit(self.path).path != "/":
            self.send_error(404)
            return
        agent = self.headers.get("User-Agent", "")
        desktop = "Mobile/" not in agent and (
            "Chrome/" in agent or ("Version/" in agent and "Safari/" in agent)
        )
        body = DESKTOP_PAGE if desktop else FALLBACK_PAGE
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_POST(self):
        length = int(self.headers.get("Content-Length", "0"))
        if self.path != "/metrics" or length <= 0 or length > 2048:
            self.send_error(400)
            return
        data = json.loads(self.rfile.read(length))
        self.results.put((self.headers.get("User-Agent", ""), data))
        self.send_response(204)
        self.end_headers()

    def log_message(self, _format, *_args):
        pass


@contextmanager
def launch(arguments: list[str]):
    """Keep browser processes inside the test's lifetime."""
    with subprocess.Popen(arguments) as browser:
        try:
            yield
        finally:
            browser.terminate()
            try:
                browser.wait(timeout=5)
            except subprocess.TimeoutExpired:
                browser.kill()
                browser.wait()


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("demo", type=Path, help="Path to the built ui_web_demo executable")
    parser.add_argument(
        "--chrome",
        default="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome",
    )
    args = parser.parse_args()
    with ThreadingHTTPServer(("127.0.0.1", 0), Fixture) as server, TemporaryDirectory() as profile:
        worker = Thread(target=server.serve_forever)
        worker.start()
        url = f"http://127.0.0.1:{server.server_port}/"
        try:
            with launch([str(args.demo.resolve()), "--url", url]):
                webview_agent, webview_layout = Fixture.results.get(timeout=15)
            with launch([
                args.chrome, "--headless", "--window-size=1100,720", "--no-first-run",
                "--no-default-browser-check",
                f"--user-data-dir={profile}", url,
            ]):
                chrome_agent, chrome_layout = Fixture.results.get(timeout=15)
        except Empty:
            raise SystemExit("Browser did not report its fixture layout within 15 seconds") from None
        finally:
            server.shutdown()
            worker.join()

    expected = [[0, 0, 116, 40], [44, 11, 28, 18], [128, 0, 232, 40], [230, 11, 28, 18]]
    print(f"WebView: {webview_agent}\n{webview_layout}")
    print(f"Chrome: {chrome_agent}\n{chrome_layout}")
    if webview_layout != expected or chrome_layout != expected:
        raise SystemExit("Desktop variant or CSS layout differs")


if __name__ == "__main__":
    main()
