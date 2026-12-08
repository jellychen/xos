#!/bin/sh
# Builds and verifies the desktop shortcut probe on a disposable ARM64 Android emulator.
set -eu

if [ "$#" -ne 2 ]; then
    printf '%s\n' 'Usage: verify-android-desktop-shortcut.sh SDK_INSTALL_PREFIX EMULATOR_SERIAL' >&2
    exit 2
fi
installed=$(cd "$1" && pwd)
case "$2" in
    emulator-*) serial=$2 ;;
    *) printf '%s\n' 'Use a disposable Android emulator.' >&2; exit 2 ;;
esac
android_sdk=${ANDROID_SDK_ROOT:-${ANDROID_HOME:?Set ANDROID_SDK_ROOT or ANDROID_HOME}}
ndk=${ANDROID_NDK_HOME:?Set ANDROID_NDK_HOME to the ARM64 toolchain}
fixture=$(cd "$(dirname "$0")/../tests/platform-android-desktop-shortcut" && pwd)
host="$installed/share/nxr/platform/android-host/src/main/java/com/nxr/platform"
android_jar="$android_sdk/platforms/android-35/android.jar"
tools=${NXR_ANDROID_BUILD_TOOLS:-$(find "$android_sdk/build-tools" -name aapt -type f | sort | tail -1 | xargs dirname)}
compiler=$(find "$ndk/toolchains/llvm/prebuilt" -name aarch64-linux-android21-clang++ | head -1)
adb() { "$android_sdk/platform-tools/adb" -s "$serial" "$@"; }

package=org.nxr.platform.shortcutprobe
stage=$(mktemp -d "${TMPDIR:-/tmp}/nxr-shortcut-android.XXXXXX")
remote_dialog="/data/local/tmp/nxr-shortcut-dialog-$$.xml"
installed_probe=0
cleanup() {
    if [ "$installed_probe" -eq 1 ]; then
        adb shell rm -f "$remote_dialog" >/dev/null 2>&1 || true
        adb uninstall "$package" >/dev/null 2>&1 || true
    fi
    rm -rf "$stage"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

native="$stage/content/lib/arm64-v8a"
mkdir -p "$stage/classes" "$native"
javac --release 8 -cp "$android_jar" -d "$stage/classes" "$fixture"/*.java "$host"/*.java
jar cf "$stage/classes.jar" -C "$stage/classes" .
"$tools/d8" --min-api 21 --lib "$android_jar" --output "$stage/content" "$stage/classes.jar"
"$tools/aapt" package -f -M "$fixture/AndroidManifest.xml" -I "$android_jar" -F "$stage/unsigned.apk"
cp "$installed/lib/libplatform_backend.so" "$native/"
cp "$(dirname "$compiler")/../sysroot/usr/lib/aarch64-linux-android/libc++_shared.so" "$native/"
"$compiler" -std=c++20 -O2 -fPIC -shared -I"$installed/include" "$fixture/bridge.cc" \
    -L"$native" -lplatform_backend -Wl,--no-undefined -o "$native/libnxr_shortcut_probe.so"
(cd "$stage/content" && zip -q -0 -r "$stage/unsigned.apk" classes.dex lib)
"$tools/zipalign" -f -P 16 4 "$stage/unsigned.apk" "$stage/aligned.apk"
keytool -genkeypair -keystore "$stage/test.p12" -storetype PKCS12 -storepass nxr-local-probe \
    -alias probe -dname 'CN=NXR ephemeral desktop shortcut test' -keyalg RSA -validity 3
"$tools/apksigner" sign --ks "$stage/test.p12" --ks-pass pass:nxr-local-probe \
    --min-sdk-version 21 --out "$stage/probe.apk" "$stage/aligned.apk"

if adb shell pm path "$package" 2>/dev/null | grep -q '^package:'; then
    printf '%s\n' 'The emulator already has a probe with the same application ID.' >&2
    exit 1
fi
adb install --no-incremental --no-streaming "$stage/probe.apk"
installed_probe=1
adb logcat -c
adb shell am start -n "$package/.ShortcutProbe"
confirmed=0
for attempt in $(seq 1 20); do
    adb logcat -d -s NxrDesktopShortcut > "$stage/result"
    if grep -q 'NxrDesktopShortcut.*FAIL' "$stage/result"; then
        cat "$stage/result" >&2
        if [ -s "$stage/dialog" ]; then
            cat "$stage/dialog" >&2
        fi
        exit 1
    fi
    if grep -q 'NxrDesktopShortcut.*PASS' "$stage/result"; then
        cat "$stage/result"
        exit 0
    fi
    if [ "$confirmed" -eq 0 ] && grep -q 'NxrDesktopShortcut.*REQUESTED' "$stage/result"; then
        if adb shell uiautomator dump "$remote_dialog" > "$stage/dump-log" 2>&1; then
            adb exec-out cat "$remote_dialog" > "$stage/dialog"
        fi
        if point=$(python3 - "$stage/dialog" <<'PY'
import re
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

document = re.search(r"<hierarchy.*?</hierarchy>", Path(sys.argv[1]).read_text(), re.S)
if not document:
    sys.exit(1)
for node in ET.fromstring(document[0]).iter("node"):
    label = (node.get("text") or node.get("content-desc", "")).lower()
    resource = node.get("resource-id", "").rsplit("/", 1)[-1]
    if node.get("clickable") == "true" and (
        label in {"add automatically", "add to home screen", "add"} or
        resource in {"add_automatically", "btn_add"}
    ):
        left, top, right, bottom = map(int, re.findall(r"\d+", node.get("bounds")))
        print((left + right) // 2, (top + bottom) // 2)
        sys.exit(0)
sys.exit(1)
PY
        ); then
            adb shell input tap $point
            confirmed=1
        fi
    fi
    sleep 1
done
cat "$stage/result" >&2
exit 1
