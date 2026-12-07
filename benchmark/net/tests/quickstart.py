"""Run the public HTTP example against a disposable local server."""

import json
import os
import subprocess
import sys
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *_args):
        pass

    def do_GET(self):
        body = b"Hello from Net"
        self.send_response(200)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_POST(self):
        if self.path != "/users" or self.headers.get("Content-Type") != "application/json":
            self.send_error(400)
            return
        payload = self.rfile.read(int(self.headers.get("Content-Length", "0")))
        try:
            parsed = json.loads(payload)
        except ValueError:
            self.send_error(400)
            return
        if parsed != {"name": "Ada"}:
            self.send_error(400)
            return
        self.send_response(201)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(payload)))
        self.end_headers()
        self.wfile.write(payload)


def main():
    with ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server:
        thread = threading.Thread(target=server.serve_forever)
        thread.start()
        try:
            env = dict(os.environ, NO_PROXY="127.0.0.1", no_proxy="127.0.0.1")
            result = subprocess.run(
                [sys.argv[1], f"http://127.0.0.1:{server.server_port}/"],
                env=env, capture_output=True, text=True, timeout=10,
            )
        except subprocess.TimeoutExpired:
            print("The Net quickstart timed out waiting for the local HTTP service", file=sys.stderr)
            return 1
        finally:
            server.shutdown()
            thread.join()
    expected = ["HTTP 201", "Ada"] if "--json" in sys.argv[2:] else ["HTTP 200", "Hello from Net"]
    if result.returncode or result.stdout.splitlines() != expected:
        print(result.stderr or f"Unexpected quickstart output: {result.stdout!r}", file=sys.stderr)
        return result.returncode or 1
    print(result.stdout, end="")
    return 0


if __name__ == "__main__":
    sys.exit(main())
