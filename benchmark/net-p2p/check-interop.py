"""Exercise both connection directions with a locally built Rust iroh peer."""

import subprocess
import sys
from queue import Empty, Queue
from tempfile import TemporaryFile
from threading import Thread


def check(server: str, client: str) -> None:
    """Start a peer, pass its advertised address to the client, and check both exit codes."""
    with TemporaryFile() as server_log:
        with subprocess.Popen(
            [server, "server"], stdout=subprocess.PIPE, stderr=server_log, text=True
        ) as process:
            ready = Queue()
            Thread(target=lambda: ready.put(process.stdout.readline().split()), daemon=True).start()
            try:
                identity, port = ready.get(timeout=15)
                subprocess.run([client, "client", identity, port], timeout=15, check=True)
                if process.wait(timeout=15):
                    raise RuntimeError("Server failed after accepting the connection")
            except (Empty, ValueError, RuntimeError, subprocess.SubprocessError):
                if process.poll() is None:
                    process.kill()
                process.wait()
                server_log.seek(0)
                print(server_log.read().decode(errors="replace"), file=sys.stderr)
                raise
    print(f"Server {server} interoperates with client {client}")

if __name__ == "__main__":
    cpp, rust = sys.argv[1:]
    check(cpp, rust)
    check(rust, cpp)
