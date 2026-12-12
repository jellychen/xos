"""Provide disposable loopback SSH, SFTP and SMB2 integration fixtures."""

import os
import socketserver
import subprocess
import sys
import tempfile
import threading
import time
from contextlib import contextmanager
from pathlib import Path

import paramiko
from impacket import smb3structs, smbserver
from impacket.ntlm import compute_lmhash, compute_nthash
from impacket.nt_errors import STATUS_LOGON_FAILURE, STATUS_NO_SUCH_FILE, STATUS_SUCCESS


class Commands(paramiko.ServerInterface):
    def __init__(self, trusted_key):
        self.trusted_key = trusted_key

    def get_allowed_auths(self, username):
        return "publickey"

    def check_auth_publickey(self, username, key):
        return (paramiko.AUTH_SUCCESSFUL if username == "fixture" and key == self.trusted_key
                else paramiko.AUTH_FAILED)

    def check_channel_request(self, kind, chanid):
        return paramiko.OPEN_SUCCEEDED if kind == "session" else paramiko.OPEN_FAILED_ADMINISTRATIVELY_PROHIBITED

    def check_channel_exec_request(self, channel, command):
        if command == b"stall":
            return True
        if command != b"fixture":
            return False

        def reply():
            time.sleep(0.02)
            channel.sendall(b"ssh output\n")
            channel.sendall_stderr(b"ssh notice\n")
            channel.send_exit_status(7)
            channel.shutdown_write()
            try:
                channel.close()
            except EOFError:
                # The client can finish teardown after receiving the status and EOF.
                pass

        threading.Thread(target=reply, daemon=True).start()
        return True


class Files(paramiko.SFTPServerInterface):
    def __init__(self, server, root):
        super().__init__(server)
        self.root = root.resolve()

    def local(self, path):
        chosen = (self.root / path.lstrip("/")).resolve()
        if not chosen.is_relative_to(self.root):
            raise OSError(13, "outside fixture")
        return chosen

    def stat(self, path):
        try:
            return paramiko.SFTPAttributes.from_stat(self.local(path).stat())
        except OSError as error:
            return paramiko.SFTPServer.convert_errno(error.errno)

    lstat = stat

    def list_folder(self, path):
        try:
            results = []
            for item in self.local(path).iterdir():
                result = paramiko.SFTPAttributes.from_stat(item.stat())
                result.filename = item.name
                results.append(result)
            return results
        except OSError as error:
            return paramiko.SFTPServer.convert_errno(error.errno)

    def open(self, path, flags, attr):
        try:
            if path == "/stall" and flags & os.O_ACCMODE == os.O_RDONLY:
                time.sleep(1.5)
            descriptor = os.open(self.local(path), flags | getattr(os, "O_BINARY", 0), 0o600)
            mode = "w+b" if flags & os.O_RDWR else "wb" if flags & os.O_WRONLY else "rb"
            stream = os.fdopen(descriptor, mode)
            handle = paramiko.SFTPHandle(flags)
            handle.readfile = stream
            handle.writefile = stream
            return handle
        except OSError as error:
            return paramiko.SFTPServer.convert_errno(error.errno)


class SshHandler(socketserver.BaseRequestHandler):
    def handle(self):
        transport = paramiko.Transport(self.request)
        channels = []
        try:
            transport.add_server_key(self.server.host_key)
            transport.set_subsystem_handler("sftp", paramiko.SFTPServer, Files, self.server.files)
            transport.start_server(server=Commands(self.server.user_key))
            end = time.monotonic() + 8
            while transport.is_active() and time.monotonic() < end:
                channel = transport.accept(0.2)
                if channel:
                    channels.append(channel)
        finally:
            transport.close()


class SilentPeer(socketserver.BaseRequestHandler):
    def handle(self):
        self.request.settimeout(6)
        try:
            while self.request.recv(4096):
                pass
        except (ConnectionError, TimeoutError):
            pass


@contextmanager
def silent_peer():
    with socketserver.ThreadingTCPServer(("127.0.0.1", 0), SilentPeer) as service:
        service.daemon_threads = True
        thread = threading.Thread(target=service.serve_forever, daemon=True)
        thread.start()
        try:
            yield service.server_address[1]
        finally:
            service.shutdown()
            thread.join()


def run_ssh(binary, directory):
    host = paramiko.RSAKey.generate(2048)
    user = paramiko.RSAKey.generate(2048)
    private_key = directory / "fixture.key"
    user.write_private_key_file(str(private_key))
    files = directory / "sftp"
    files.mkdir()
    (files / "stall").write_bytes(b"available after a delay")
    with (socketserver.ThreadingTCPServer(("127.0.0.1", 0), SshHandler) as service,
          silent_peer() as quiet_port):
        service.daemon_threads = True
        service.host_key = host
        service.user_key = user
        service.files = files
        port = service.server_address[1]
        known_hosts = directory / "known_hosts"
        known_hosts.write_text(f"[127.0.0.1]:{port} ssh-rsa {host.get_base64()}\n")
        wrong_host = directory / "wrong_host"
        wrong_host.write_text(f"[127.0.0.1]:{port} ssh-rsa {user.get_base64()}\n")
        thread = threading.Thread(target=service.serve_forever, daemon=True)
        thread.start()
        try:
            return subprocess.run(
                [binary, "ssh", str(port), str(quiet_port),
                 str(known_hosts), str(private_key), str(wrong_host)],
                timeout=30,
            ).returncode
        finally:
            service.shutdown()
            thread.join()


def run_smb(binary, directory):
    files = directory / "smb"
    files.mkdir()
    directory_queries = dict.fromkeys(("paged", "capped", "paused"), 0)
    large_reads, large_writes = [], []
    paused_reads = 0
    for name in ("paged", "capped"):
        entries = files / name
        entries.mkdir()
        for index in range(720):
            (entries / f"file-{index}-directory-pagination").touch()
        (entries / "多页-📁").touch()
    (files / "paused").mkdir()
    (files / "paused" / "entry").touch()
    (files / "empty").mkdir()
    (files / "paused-read").write_bytes(b"p" * 131072)
    server = smbserver.SimpleSMBServer(listenAddress="127.0.0.1", listenPort=0)
    server.setSMB2Support(True)
    server.addShare("FIXTURE", str(files), "")
    server.addCredential("fixture", 0, compute_lmhash("fixture-password"),
                         compute_nthash("fixture-password"))

    def session_setup(connection, service, packet):
        commands, packets, status = smbserver.SMB2Commands.smb2SessionSetup(
            connection, service, packet,
        )
        if status == STATUS_LOGON_FAILURE:
            # A rejected setup has established no signing key. Emit an SMB2 ERROR PDU.
            state = service.getConnectionData(connection, checkStatus=False)
            state["SignatureEnabled"] = False
            state["Authenticated"] = False
            service.setConnectionData(connection, state)
            return [smb3structs.SMB2Error()], None, status
        return commands, packets, status

    def query_directory(connection, service, packet):
        query = smb3structs.SMB2QueryDirectory(packet["Data"])
        opened = service.getConnectionData(connection)["OpenedFiles"]
        directory_handle = opened.get(query["FileID"].getData())
        if directory_handle:
            name = Path(directory_handle["FileName"]).name
            if name in directory_queries:
                directory_queries[name] += 1
            if name == "paused" and directory_queries[name] == 2:
                return [], None, STATUS_SUCCESS
            if name == "empty":
                return [smb3structs.SMB2Error()], None, STATUS_NO_SUCH_FILE
        return smbserver.SMB2Commands.smb2QueryDirectory(connection, service, packet)

    def read_file(connection, service, packet):
        nonlocal paused_reads
        request = smb3structs.SMB2Read(packet["Data"])
        opened = service.getConnectionData(connection)["OpenedFiles"].get(request["FileID"].getData())
        name = Path(opened["FileName"]).name if opened else ""
        if name == "paused-read":
            paused_reads += 1
            return [], None, STATUS_SUCCESS
        commands, packets, status = smbserver.SMB2Commands.smb2Read(connection, service, packet)
        if name == "large" and status == STATUS_SUCCESS:
            reply = commands[0]
            payload = reply["Buffer"][:32768]
            reply["Buffer"] = payload
            reply["DataLength"] = len(payload)
            large_reads.append((request["Offset"], len(payload)))
        return commands, packets, status

    def write_file(connection, service, packet):
        request = smb3structs.SMB2Write(packet["Data"])
        opened = service.getConnectionData(connection)["OpenedFiles"].get(request["FileID"].getData())
        if opened and Path(opened["FileName"]).name == "large":
            payload = request["Buffer"][:32768]
            request["Buffer"] = payload
            request["Length"] = len(payload)
            packet["Data"] = request.getData()
            large_writes.append((request["Offset"], len(payload)))
        return smbserver.SMB2Commands.smb2Write(connection, service, packet)

    server.getServer().hookSmb2Command(smb3structs.SMB2_SESSION_SETUP, session_setup)
    server.getServer().hookSmb2Command(smb3structs.SMB2_QUERY_DIRECTORY, query_directory)
    server.getServer().hookSmb2Command(smb3structs.SMB2_READ, read_file)
    server.getServer().hookSmb2Command(smb3structs.SMB2_WRITE, write_file)
    port = server.getServer().server_address[1]
    thread = threading.Thread(target=server.start, daemon=True)
    thread.start()
    try:
        with silent_peer() as quiet_port:
            result = subprocess.run([binary, "smb", str(port), str(quiet_port)], timeout=30)
        if result.returncode == 0:
            if (directory_queries["paged"] < 3 or directory_queries["capped"] != 1
                    or directory_queries["paused"] != 2):
                raise RuntimeError(f"Unexpected SMB directory request counts: {directory_queries}")
            size = (files / "large").stat().st_size
            expected = [(offset, min(32768, size - offset)) for offset in range(0, size, 32768)]
            if not expected or large_reads != expected or large_writes != expected or paused_reads != 1:
                raise RuntimeError(
                    f"Unexpected SMB file I/O: reads={large_reads}, writes={large_writes}, paused={paused_reads}"
                )
            print(f"SMB directory request counts: {directory_queries}", flush=True)
        return result.returncode
    finally:
        server.getServer().shutdown()
        server.stop()
        thread.join()


def main():
    binary = sys.argv[1]
    smb3_port = os.environ.get("NET_SMB3_TEST_PORT")
    if smb3_port is not None:
        if not smb3_port.isascii() or not smb3_port.isdecimal() or not 1 <= int(smb3_port) <= 65535:
            raise ValueError("NET_SMB3_TEST_PORT must be a valid loopback TCP port")
    with tempfile.TemporaryDirectory() as temporary:
        directory = Path(temporary)
        result = run_ssh(binary, directory) or run_smb(binary, directory)
        if result == 0 and smb3_port is not None:
            result = subprocess.run([binary, "smb3", smb3_port], timeout=30).returncode
        return result


if __name__ == "__main__":
    sys.exit(main())
