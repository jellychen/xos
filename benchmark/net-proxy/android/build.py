"""Build and debug-sign the disposable Android VPN acceptance APK."""

import argparse
import os
from pathlib import Path
import subprocess
import tempfile
import zipfile


def Build() -> None:
    args = argparse.ArgumentParser(description=__doc__)
    args.add_argument("--sdk", type=Path, required=True)
    args.add_argument("--ndk", type=Path, required=True)
    args.add_argument("--java-home", type=Path, required=True)
    args.add_argument("--build-tools", required=True, help="Installed Android build-tools directory name")
    args.add_argument("--output", type=Path, required=True)
    options = args.parse_args()
    source = Path(__file__).resolve().parent
    project = source.parents[2]
    output = options.output.resolve()
    options.sdk = options.sdk.resolve()
    options.ndk = options.ndk.resolve()
    options.java_home = options.java_home.resolve()
    environment = {
        **os.environ,
        "JAVA_HOME": str(options.java_home),
        "PATH": str(options.java_home / "bin") + os.pathsep + os.environ["PATH"],
    }

    def Run(*command) -> None:
        subprocess.run(command, cwd=project, env=environment, check=True)

    tools = options.sdk / "build-tools" / options.build_tools
    platform = options.sdk / "platforms" / "android-35" / "android.jar"
    prebuilt = options.ndk / "toolchains" / "llvm" / "prebuilt"
    compiler = next(iter(prebuilt.glob("*/bin/aarch64-linux-android26-clang++")), None)
    if compiler is None:
        args.error("An installed Android ARM64 NDK compiler is required")

    with tempfile.TemporaryDirectory(prefix="xos-vpn-apk-") as directory:
        work = Path(directory)
        classes, dex = work / "classes", work / "dex"
        classes.mkdir()
        dex.mkdir()
        library = work / "libxos_net_proxy_smoke.so"
        Run(compiler, "-std=c++20", "-O1", "-shared", "-fPIC", "-static-libstdc++", "-I.", "-Icomponents",
            "components/net-proxy/tun/packet-device.cc", "components/net-proxy/tun/virtual-network.cc",
            "components/net-proxy/tun/async-virtual-network.cc", "components/net-proxy/tun/packet-event-queue.cc",
            "components/net-proxy/tun/posix-device.cc",
            "components/net-proxy/tun/network-unsupported.cc", source.parent / "udp-probe.cc",
            source / "smoke-jni.cc", "-o", library)
        Run("javac", "--release", "8", "-Xlint:-options", "-classpath", platform,
            "-d", classes, *sorted(source.glob("*.java")))
        Run("jar", "cf", work / "classes.jar", "-C", classes, ".")
        Run(tools / "d8", "--lib", platform, "--min-api", "26", "--output", dex, work / "classes.jar")
        apk = work / "base.apk"
        Run(tools / "aapt2", "link", "--manifest", source / "AndroidManifest.xml", "-I", platform,
            "-o", apk)
        with zipfile.ZipFile(apk, "a") as payload:
            payload.write(dex / "classes.dex", "classes.dex")
            payload.write(library, "lib/arm64-v8a/" + library.name)
        aligned = work / "aligned.apk"
        Run(tools / "zipalign", "-f", "4", apk, aligned)
        key = work / "test.p12"
        Run("keytool", "-genkeypair", "-keystore", key, "-storetype", "PKCS12",
            "-storepass", "androidtest", "-keypass", "androidtest", "-alias", "smoke",
            "-keyalg", "RSA", "-keysize", "2048", "-validity", "3", "-dname", "CN=XOS Disposable Test")
        output.parent.mkdir(parents=True, exist_ok=True)
        Run(tools / "apksigner", "sign", "--ks", key, "--ks-pass", "pass:androidtest",
            "--out", output, aligned)
        Run(tools / "apksigner", "verify", output)


if __name__ == "__main__":
    Build()
