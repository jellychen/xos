"""An independent IPv6 Ethernet peer over a local QEMU datagram backend."""
import socket
import struct
import time
from pathlib import Path

HOST = socket.inet_pton(socket.AF_INET6, 'fd00::3')
TARGET = socket.inet_pton(socket.AF_INET6, 'fd00::2')
MAC = bytes.fromhex('525400123456')
PEER = bytes.fromhex('025400123457')


def checksum(src, dst, protocol, data):
    blob = src + dst + struct.pack('!II', len(data), protocol) + data
    if len(blob) & 1:
        blob += b'\0'
    total = sum(i for i, in struct.iter_unpack('!H', blob))
    while total > 65535:
        total = (total >> 16) + (total & 65535)
    return total ^ 65535


def check_ipv6(settings, timeout, build, boot, expect_boot, prompt):
    image = Path(build) / 'arm64' / 'expanded.img'
    for cores in (1, 4):
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as wire:
            wire.bind(('127.0.0.1', 0))
            with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as reserve:
                reserve.bind(('127.0.0.1', 0))
                dest = reserve.getsockname()

            def send(proto, data):
                ip = struct.pack('!IHBB', 6 << 28, len(data), proto, 255) + HOST + TARGET
                wire.sendto(MAC + PEER + b'\x86\xdd' + ip + data, dest)

            def receive(proto):
                deadline = time.monotonic() + timeout
                while time.monotonic() < deadline:
                    wire.settimeout(max(.01, deadline - time.monotonic()))
                    frame = wire.recv(2048)
                    if frame[12:14] != b'\x86\xdd' or frame[20] != proto:
                        continue
                    assert frame[:12] == PEER + MAC and frame[22:54] == TARGET + HOST
                    size, = struct.unpack_from('!H', frame, 18)
                    data = frame[54:54+size]
                    assert len(data) == size and not checksum(TARGET, HOST, proto, data)
                    return data
                raise AssertionError('Missing Ethernet reply')

            def tcp(seq, ack, flags, payload=b''):
                data = struct.pack('!HHIIBBHHH', 8000, 7070, seq, ack, 80, flags, 4096, 0, 0) + payload
                send(6, data[:16] + struct.pack('!H', checksum(HOST, TARGET, 6, data)) + data[18:])

            def check(console):
                expect_boot(console, False)
                console.send(b'sh\r')
                console.expect(b'sh\r\nsh$ ')
                console.send(b'exec ipv6-test\r')
                console.expect(b'exec ipv6-test\r\nready6\r\n')
                ns = b'\x87' + bytes(7) + TARGET + b'\x01\x01' + PEER
                send(58, ns[:2] + struct.pack('!H', checksum(HOST, TARGET, 58, ns)) + ns[4:])
                na = receive(58)
                assert na[0] == 136 and na[8:24] == TARGET and na[26:] == MAC
                samples = []
                for i in range(5):
                    payload = bytes((j+i) % 256 for j in range(513))
                    packet = struct.pack('!HHHH', 8000, 7070, 521, 0) + payload
                    crc = checksum(HOST, TARGET, 17, packet) or 65535
                    packet = packet[:6] + struct.pack('!H', crc) + payload
                    if not i:
                        send(17, packet[:-1] + b'\xff')
                        # An overlapping pair must invalidate the entire assembly.
                        send(44, struct.pack('!BBHI', 17, 0, 1, 99) + packet[:264])
                        send(44, struct.pack('!BBHI', 17, 0, 256, 99) + packet[256:])
                    start = time.monotonic_ns()
                    send(44, struct.pack('!BBHI', 17, 0, 256, i) + packet[256:])
                    send(44, struct.pack('!BBHI', 17, 0, 1, i) + packet[:256])
                    reply = receive(17)
                    assert reply[:6] == struct.pack('!HHH', 7070, 8000, 521) and reply[8:] == payload
                    samples.append(time.monotonic_ns()-start)
                print(f'arm64 SMP={cores} udp6 ns {samples}', flush=True)
                start = time.monotonic_ns()
                tcp(100, 0, 2)
                syn = receive(6)
                seq, ack = struct.unpack_from('!II', syn, 4)
                assert syn[13] & 18 == 18 and ack == 101
                ack = (seq+1) % (1 << 32)
                tcp(101, ack, 16)
                tcp(101, ack, 24, b'hello')
                for _ in range(4):
                    packet = receive(6)
                    if packet[(packet[12] >> 4)*4:] == b'hello':
                        break
                else:
                    raise AssertionError('Missing stream echo')
                tcp(106, (ack+5) % (1 << 32), 17)
                console.expect(b'posix: status 0, timer preemptions ')
                console.line()
                console.expect(prompt)
                print(f'arm64 SMP={cores} tcp6 ns {time.monotonic_ns()-start}', flush=True)

            options = ['-netdev', f'socket,id=n6,udp=127.0.0.1:{wire.getsockname()[1]},localaddr=127.0.0.1:{dest[1]}',
                       '-device', 'virtio-net-device,netdev=n6,mac=52:54:00:12:34:56']
            boot((*settings, f'SYSTEM_IMAGE={image}', 'MEMORY=8M', f'SMP={cores}', 'GIC=3'),
                 'run-command', timeout, check, options)
