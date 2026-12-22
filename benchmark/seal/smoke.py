"""Run CLI round trips inside benchmark/run-clean.py's disposable workspace."""

import ctypes
import os
from pathlib import Path
import subprocess
import sys


def run(*args, status=0):
    """Check the exact exit status, including expected refusal paths."""
    result = subprocess.run([tool, *args], capture_output=True, text=True)
    if result.returncode != status:
        raise RuntimeError((args, result.returncode, result.stdout, result.stderr))


subprocess.run(["xmake", "build", "seal-tool"], check=True)
os.chdir(os.environ["NXR_TEST_RUN_DIR"])
tool = next(Path("build").glob("*/*/*/seal.exe" if os.name == "nt" else "*/*/*/seal")).resolve()
run("keygen", "private.pem", "public.pem")
run("keygen", "private.pem", "public.pem", status=2)
if os.name == "nt":
    run("keygen", "partial.pem", "missing/public.pem", status=2)
    assert not Path("partial.pem").exists()
    run("keygen", "密钥.pem", "./密钥.pem", status=2)
    assert not Path("密钥.pem").exists()
# Only valid authenticated text may reach stdout during verification.
message = "插件授权.测试\r\n".encode() + b"\x00end"
token = subprocess.check_output([tool, "sign-string", "private.pem"], input=message)
assert token.startswith(b"seal1.") and token.count(b".") == 2
assert subprocess.check_output([tool, "verify-string", "public.pem"], input=token) == message
assert subprocess.check_output([tool, "extract-unverified"], input=token) == message
modified = token[:6] + (b"B" if token[6:7] == b"A" else b"A") + token[7:]
for invalid in [modified, token[:-1], token + b"\n", b"seal2." + token[6:], b""]:
    result = subprocess.run([tool, "verify-string", "public.pem"], input=invalid,
                            capture_output=True)
    assert result.returncode == 1 and result.stdout == b""
if os.name == "posix":
    assert Path("private.pem").stat().st_mode & 0o077 == 0
for size in [0, 65536, 131073]:
    binary = Path(f"普通文件 {size}.bin")
    binary.write_bytes(os.urandom(size))
    original = binary.read_bytes()
    signature = Path(str(binary) + ".sig")
    run("verify", "public.pem", binary, signature, status=1)
    run("sign", "private.pem", binary)
    assert binary.read_bytes() == original
    raw = signature.read_bytes()
    assert len(raw) == 384
    run("sign", "private.pem", binary, binary, status=2)
    run("sign", "private.pem", binary, status=2)
    run("verify", "public.pem", binary, status=2)
    run("verify", "public.pem", binary, signature)
    alternate = Path("alternate.sig")
    for invalid in [raw[:-1], raw + b"\x00", raw.hex().encode(), bytes(384)]:
        alternate.write_bytes(invalid)
        run("verify", "public.pem", binary, alternate, status=1)
    alternate.write_bytes(raw)
    run("verify", "public.pem", binary, alternate)
    run("verify", "private.pem", binary, signature, status=1)
    binary.write_bytes(binary.read_bytes() + b"!")
    run("verify", "public.pem", binary, signature, status=1)

run("sign", "private.pem", tool, "release.sig")
run("verify", "public.pem", tool, signature, status=1)
run("verify", "public.pem", tool, "release.sig")

if sys.platform == "darwin":
    subprocess.run(["cc", "-dynamiclib", "-x", "c", "-", "-o", "demo.dylib"],
                   input=b"int Sample(void) { return 42; }", check=True)
    plugin = Path("demo.dylib")
    original = plugin.read_bytes()
    subprocess.run(["codesign", "--verify", "--strict", plugin], check=True)
    run("sign", "private.pem", plugin)
    assert plugin.read_bytes() == original
    subprocess.run(["codesign", "--verify", "--strict", plugin], check=True)
    run("verify", "public.pem", "demo.dylib", "demo.dylib.sig")
    assert ctypes.CDLL(str(Path("demo.dylib").resolve())).Sample() == 42
    subprocess.run(["codesign", "--verify", "--strict", tool], check=True)
    run("sign", "private.pem", tool, "tool.sig")
    run("verify", "public.pem", tool, "tool.sig")
    subprocess.run(["codesign", "--verify", "--strict", tool], check=True)
    subprocess.run(["openssl", "dgst", "-sha256", "-verify", "public.pem",
                    "-signature", "tool.sig", "-sigopt", "rsa_padding_mode:pss",
                    "-sigopt", "rsa_pss_saltlen:32", tool], check=True)
print("Seal CLI checks passed")
