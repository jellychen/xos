"""Run direct QUIC echo over a loopback proxy that drops and duplicates UDP packets."""

import socket
import subprocess
import sys
from queue import Queue
from tempfile import TemporaryFile
from threading import Event, Thread


def forward(proxy, server, stop, counts):
    """Drop and duplicate one datagram in each direction while forwarding QUIC."""
    client = None
    proxy.settimeout(0.1)
    while not stop.is_set():
        try:
            payload, sender = proxy.recvfrom(65535)
        except TimeoutError:
            continue
        inbound = sender == server
        if not inbound:
            client = sender
        destination = client if inbound else server
        counts[inbound] += 1
        if destination is None or counts[inbound] == 1:
            continue
        proxy.sendto(payload, destination)
        if counts[inbound] == 2:
            proxy.sendto(payload, destination)


def check(peer):
    """Run an echo round trip and require both directions to exercise packet loss."""
    with TemporaryFile() as server_log, socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as proxy:
        proxy.bind(("127.0.0.1", 0))
        with subprocess.Popen(
            [peer, "server"], stdout=subprocess.PIPE, stderr=server_log, text=True
        ) as process:
            ready = Queue()
            Thread(target=lambda: ready.put(process.stdout.readline().split()), daemon=True).start()
            stop = Event()
            counts = [0, 0]
            forwarding = None
            try:
                identity, peer_port = ready.get(timeout=5)
                forwarding = Thread(
                    target=forward, args=(proxy, ("127.0.0.1", int(peer_port)), stop, counts)
                )
                forwarding.start()
                subprocess.run(
                    [peer, "client", identity, str(proxy.getsockname()[1])], timeout=10, check=True
                )
                if process.wait(timeout=10) or min(counts) < 2:
                    raise RuntimeError("Echo failed to survive dropped and duplicated datagrams")
            except BaseException:
                if process.poll() is None:
                    process.kill()
                process.wait()
                server_log.seek(0)
                print(server_log.read().decode(errors="replace"), file=sys.stderr)
                raise
            finally:
                stop.set()
                if forwarding is not None:
                    forwarding.join()
    print("QUIC echo survived one dropped and one duplicated packet in each direction")


if __name__ == "__main__":
    check(sys.argv[1])
