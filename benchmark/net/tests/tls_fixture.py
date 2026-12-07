"""Generate an ephemeral CA and a localhost TLS server certificate."""

import ipaddress
import ssl
import subprocess


def tls_context(openssl, directory, *, loopback_ip=False, additional_ips=()):
    names = "DNS:localhost,IP:127.0.0.1" if loopback_ip else "DNS:localhost"
    names += "".join(f",IP:{ipaddress.ip_address(address)}" for address in additional_ips)
    (directory / "cert.cnf").write_text(
        "[req]\ndistinguished_name=dn\n[dn]\n"
        "[ca]\nbasicConstraints=critical,CA:TRUE\nkeyUsage=critical,keyCertSign,cRLSign\n"
        "[server]\nbasicConstraints=CA:FALSE\nextendedKeyUsage=serverAuth\n"
        f"subjectAltName={names}\n",
        encoding="utf-8",
    )
    commands = [
        ["req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "1", "-subj",
         "/CN=Net integration test CA", "-config", "cert.cnf", "-extensions", "ca",
         "-keyout", "ca.key", "-out", "ca.pem"],
        ["req", "-newkey", "rsa:2048", "-nodes", "-subj", "/CN=localhost",
         "-config", "cert.cnf", "-keyout", "server.key", "-out", "server.csr"],
        ["x509", "-req", "-days", "1", "-in", "server.csr", "-CA", "ca.pem", "-CAkey",
         "ca.key", "-CAcreateserial", "-extfile", "cert.cnf", "-extensions", "server",
         "-out", "server.pem"],
    ]
    for args in commands:
        result = subprocess.run([openssl, *args], cwd=directory, timeout=10, capture_output=True)
        if result.returncode:
            raise RuntimeError(result.stderr.decode(errors="replace"))
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(directory / "server.pem", directory / "server.key")
    return context


