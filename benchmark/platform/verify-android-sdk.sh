#!/bin/sh
# Package the installed SDK and its Android host, optionally running the app on an emulator.
set -eu

if [ "$#" -eq 3 ] && [ "$2" = --build-only ]; then
    serial=
    abi=$3
elif [ "$#" -eq 2 ]; then
    case "$2" in
        emulator-*) serial=$2 ;;
        *) printf '%s\n' 'Use a disposable Android emulator.' >&2; exit 2 ;;
    esac
else
    printf '%s\n' 'Usage: verify-android-sdk.sh SDK_INSTALL_PREFIX (EMULATOR_SERIAL | --build-only ABI)' >&2
    exit 2
fi
installed=$(cd "$1" && pwd)
sdk=${ANDROID_SDK_ROOT:-${ANDROID_HOME:?Set ANDROID_SDK_ROOT or ANDROID_HOME}}
ndk=${ANDROID_NDK_HOME:?Set ANDROID_NDK_HOME}
tools=${NXR_ANDROID_BUILD_TOOLS:-"$sdk/build-tools/35.0.0"}
android_jar="$sdk/platforms/android-35/android.jar"
fixture=$(cd "$(dirname "$0")/../tests/platform-sdk-consumer" && pwd)
host="$installed/share/nxr/platform/android-host/src/main"
package=org.nxr.platform.sdkprobe
adb() { "$sdk/platform-tools/adb" -s "$serial" "$@"; }

if [ -n "$serial" ]; then
    abi=$(adb shell getprop ro.product.cpu.abi | tr -d '\r')
fi
case "$abi" in
    arm64-v8a) triple=aarch64-linux-android ;;
    armeabi-v7a) triple=armv7a-linux-androideabi ;;
    x86) triple=i686-linux-android ;;
    x86_64) triple=x86_64-linux-android ;;
    *) printf 'Unsupported Android ABI: %s\n' "$abi" >&2; exit 2 ;;
esac
compiler=$(find "$ndk/toolchains/llvm/prebuilt" -name "${triple}21-clang++" | head -1)
if [ ! -x "$compiler" ]; then
    printf 'Missing NDK compiler for %s\n' "$abi" >&2
    exit 1
fi
runtime_triple=$triple
if [ "$abi" = armeabi-v7a ]; then
    runtime_triple=arm-linux-androideabi
fi
runtime="$(dirname "$compiler")/../sysroot/usr/lib/$runtime_triple"
stage=$(mktemp -d "${TMPDIR:-/tmp}/nxr-android-sdk.XXXXXX")
installed_probe=0
cleanup() {
    if [ "$installed_probe" -eq 1 ]; then
        adb uninstall "$package" >/dev/null 2>&1 || true
    fi
    rm -rf "$stage"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

# Keep the provider registration and permissions from the actual installed manifest.
python3 - "$host/AndroidManifest.xml" "$stage/AndroidManifest.xml" "$package" <<'PY'
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

source, output, package = sys.argv[1:]
android = "http://schemas.android.com/apk/res/android"
ET.register_namespace("android", android)
prefix = "{" + android + "}"
root = ET.fromstring(Path(source).read_text().replace("${applicationId}", package))
root.set("package", package)
root.insert(0, ET.Element("uses-sdk", {prefix + "minSdkVersion": "21", prefix + "targetSdkVersion": "35"}))
application = root.find("application")
application.set(prefix + "extractNativeLibs", "true")
ET.SubElement(application, "activity", {prefix + "name": ".SdkProbe", prefix + "exported": "true"})
ET.ElementTree(root).write(output, encoding="utf-8")
PY

native="$stage/content/lib/$abi"
mkdir -p "$stage/classes" "$native"
javac --release 8 -cp "$android_jar" -d "$stage/classes" "$fixture/SdkProbe.java" "$host"/java/com/nxr/platform/*.java
jar cf "$stage/classes.jar" -C "$stage/classes" .
"$tools/d8" --min-api 21 --lib "$android_jar" --output "$stage/content" "$stage/classes.jar"
"$tools/aapt" package -f -M "$stage/AndroidManifest.xml" -I "$android_jar" -F "$stage/unsigned.apk"
cp "$installed/lib/libplatform_backend.so" "$runtime/libc++_shared.so" "$native/"
"$compiler" -std=c++20 -O2 -fPIC -shared -DNXR_PLATFORM_SDK_ANDROID_TEST \
    -I"$installed/include" "$fixture/main.cc" -L"$native" -lplatform_backend \
    -Wl,--no-undefined -Wl,-z,max-page-size=16384 -o "$native/libsdk_probe.so"
(cd "$stage/content" && zip -q -0 -r "$stage/unsigned.apk" classes.dex lib)
"$tools/zipalign" -f -P 16 4 "$stage/unsigned.apk" "$stage/aligned.apk"
"$tools/zipalign" -c -P 16 4 "$stage/aligned.apk"
if [ -z "$serial" ]; then
    printf 'Android SDK consumer packaged for %s\n' "$abi"
    exit 0
fi
keytool -genkeypair -keystore "$stage/test.p12" -storetype PKCS12 -storepass nxr-local-probe \
    -alias probe -dname 'CN=NXR ephemeral SDK test' -keyalg RSA -validity 3
"$tools/apksigner" sign --ks "$stage/test.p12" --ks-pass pass:nxr-local-probe \
    --min-sdk-version 21 --out "$stage/probe.apk" "$stage/aligned.apk"

# Do not overwrite another installation or accept a result from a prior run.
if adb shell pm path "$package" 2>/dev/null | grep -q '^package:'; then
    printf '%s\n' 'The emulator already has the SDK probe installed.' >&2
    exit 1
fi
adb install --no-incremental --no-streaming "$stage/probe.apk"
installed_probe=1
run=$(basename "$stage")
adb shell am start -n "$package/.SdkProbe" --es run "$run"
for attempt in $(seq 1 60); do
    result=$(adb logcat -d -s NxrSdkProbe:I | grep -F "$run watch=" || true)
    if [ -n "$result" ]; then
        printf '%s\n' "$result"
        case "$result" in
            *" result=0") exit 0 ;;
            *) exit 1 ;;
        esac
    fi
    sleep 1
done
printf '%s\n' 'Timed out waiting for the SDK result.' >&2
exit 1
