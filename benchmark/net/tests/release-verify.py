"""Run the core or complete desktop Net fixtures."""

import argparse
import importlib
import os
import shutil
import subprocess
import sys
from pathlib import Path


def check_prerequisites(core, fixture_dir):
    if sys.version_info < (3, 10):
        print("Net verification requires Python 3.10 or newer", file=sys.stderr)
        return 2
    if not shutil.which("openssl"):
        print("Net verification requires the openssl command on PATH", file=sys.stderr)
        return 2
    if not core:
        for name in ("paramiko", "impacket"):
            try:
                importlib.import_module(name)
            except ImportError as error:
                print(f"Unable to load {name} ({error}). Install the test dependencies with\n"
                      f'"{sys.executable}" -m pip install -r "{fixture_dir / "requirements.txt"}"',
                      file=sys.stderr)
                return 2
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--core", action="store_true")
    parser.add_argument("--preflight", action="store_true")
    parser.add_argument("--http-api", type=Path)
    parser.add_argument("--downloads", type=Path)
    parser.add_argument("--ssdp", type=Path)
    parser.add_argument("binaries", nargs="*", type=Path)
    args = parser.parse_args()
    fixture_dir = Path(__file__).resolve().parent
    status = check_prerequisites(args.core, fixture_dir)
    if status or args.preflight:
        return status

    suites = [
        ("HTTP, HTTPS, WebSocket, WSS and DoH", "http-server.py"),
        ("SMTP, IMAP, POP3, ARP and ICMP", "protocol-server.py"),
        ("FTP, FTPS, MQTT, MQTTS, NTP, DHCP and SNMP", "transport-server.py"),
    ]
    if not args.core:
        suites[1] = ("SMTP, IMAP, POP3, ARP, ICMP and offline PCAP", "protocol-server.py")
        secure_transfers = "SSH, SFTP and authenticated SMB2"
        if "NET_SMB3_TEST_PORT" in os.environ:
            secure_transfers += ", plus encrypted SMB3"
        suites.append((secure_transfers, "secure-transfer-server.py"))
    if len(args.binaries) != len(suites):
        print(f"Expected {len(suites)} Net protocol test binaries", file=sys.stderr)
        return 2
    cases = [(name, fixture, binary, []) for (name, fixture), binary in zip(suites, args.binaries)]
    if args.http_api:
        cases.insert(0, ("HTTP request methods and JSON", "http-server.py", args.http_api, ["--requests-only"]))
    if args.downloads:
        cases.insert(0, ("HTTP and HTTPS downloads", "http-server.py", args.downloads, ["--downloads-only"]))
    if args.ssdp:
        cases.append(("SSDP discovery", "ssdp-server.py", args.ssdp, []))
    env = dict(os.environ, NET_REQUIRE_TLS="1", NET_REQUIRE_TLS_TRANSPORT="1")
    if not args.core:
        env["NET_REQUIRE_IPV6"] = "1"
    failed = 0
    for name, fixture, binary, options in cases:
        print(f"Verifying {name}", flush=True)
        if not binary.is_file():
            print(f"Net test executable is missing at {binary}", file=sys.stderr)
            failed += 1
            continue
        try:
            result = subprocess.run(
                [sys.executable, str(fixture_dir / fixture), str(binary.resolve()), *options],
                env=env, timeout=120,
            )
        except subprocess.TimeoutExpired:
            print(f"Net verification timed out while running {name}", file=sys.stderr)
            failed += 1
            continue
        if result.returncode:
            print(f"Net suite failed with status {result.returncode} while verifying {name}",
                  file=sys.stderr)
            failed += 1
    if failed:
        print(f"Net verification passed {len(cases) - failed}/{len(cases)} suites",
              file=sys.stderr)
        return 1
    print("Core Net protocol suites passed" if args.core else "All desktop Net protocol suites passed",
          flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
