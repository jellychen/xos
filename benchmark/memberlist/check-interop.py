"""Exercise native C++ and fixed-version Go peers in both directions."""

import argparse
import queue
import subprocess
import threading
from pathlib import Path


def check_pair(server: Path, client: Path, version: str, encryption: str) -> None:
    with subprocess.Popen(
        [str(server), "server", version, encryption],
        stdout=subprocess.PIPE,
        text=True,
    ) as listening:
        try:
            response = queue.Queue(maxsize=1)
            reader = threading.Thread(target=lambda: response.put(listening.stdout.readline()),
                                      daemon=True)
            reader.start()
            try:
                seed = response.get(timeout=5).strip()
            except queue.Empty as error:
                raise TimeoutError(f"{server.name} did not start listening") from error
            if not seed:
                raise RuntimeError(f"{server.name} exited before publishing a seed")
            subprocess.run(
                [str(client), "client", version, encryption, seed],
                check=True,
                timeout=10,
            )
            remainder, _ = listening.communicate(timeout=10)
            if listening.returncode or "OK" not in remainder.splitlines():
                raise RuntimeError(f"{server.name} did not verify incoming traffic")
        finally:
            if listening.poll() is None:
                listening.kill()
    print(f"{client.name} -> {server.name}, v{version}, {encryption}: passed", flush=True)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cpp_peer", type=lambda path: Path(path).resolve())
    parser.add_argument("go_peer", type=lambda path: Path(path).resolve())
    options = parser.parse_args()
    for version in ("2", "3", "4", "5"):
        for encryption in ("plain", "encrypted"):
            check_pair(options.go_peer, options.cpp_peer, version, encryption)
            check_pair(options.cpp_peer, options.go_peer, version, encryption)


if __name__ == "__main__":
    main()
