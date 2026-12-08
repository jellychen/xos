#!/bin/sh
# Builds the input method probe and verifies real switches on a disposable ARM64 emulator.
set -eu

if [ "$#" -ne 2 ]; then
    printf '%s\n' 'Usage: verify-android-input-method.sh SDK_INSTALL_PREFIX EMULATOR_SERIAL' >&2
    exit 2
fi

installed=$(cd "$1" && pwd)
serial=$2
case "$serial" in
    emulator-*) ;;
    *) printf '%s\n' 'This test requires a disposable Android emulator.' >&2; exit 2 ;;
esac

android_sdk=${ANDROID_SDK_ROOT:-${ANDROID_HOME:?Set ANDROID_SDK_ROOT or ANDROID_HOME}}
ndk=${ANDROID_NDK_HOME:?Set ANDROID_NDK_HOME to the ARM64 SDK build toolchain}
fixture=$(cd "$(dirname "$0")/../tests/platform-android-input-method" && pwd)
host="$installed/share/nxr/platform/android-host/src/main/java/com/nxr/platform"
android_jar="$android_sdk/platforms/android-35/android.jar"
tools=${NXR_ANDROID_BUILD_TOOLS:-$(find "$android_sdk/build-tools" -name aapt -type f | sort | tail -1 | xargs dirname)}
compiler=$(find "$ndk/toolchains/llvm/prebuilt" -name aarch64-linux-android21-clang++ | head -1)
adb_path="$android_sdk/platform-tools/adb"
adb() { "$adb_path" -s "$serial" "$@"; }

package=org.nxr.platform.imeprobe
component="$package/.FixtureIme"
stage=$(mktemp -d "${TMPDIR:-/tmp}/nxr-input-method-android.XXXXXX")
installed_probe=0
original=
cleanup() {
    if [ "$installed_probe" -eq 1 ]; then
        adb shell "ime set '$original'" >/dev/null 2>&1 || true
        adb shell "ime disable '$component'" >/dev/null 2>&1 || true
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
"$tools/aapt" package -f -M "$fixture/AndroidManifest.xml" -S "$fixture/res" -I "$android_jar" -F "$stage/unsigned.apk"
cp "$installed/lib/libplatform_backend.so" "$native/"
cp "$(dirname "$compiler")/../sysroot/usr/lib/aarch64-linux-android/libc++_shared.so" "$native/"
"$compiler" -std=c++20 -O2 -fPIC -shared -I"$installed/include" "$fixture/bridge.cc" \
    -L"$native" -lplatform_backend -llog -Wl,--no-undefined -o "$native/libnxr_input_method_probe.so"
(cd "$stage/content" && zip -q -0 -r "$stage/unsigned.apk" classes.dex lib)
"$tools/zipalign" -f -P 16 4 "$stage/unsigned.apk" "$stage/aligned.apk"
keytool -genkeypair -keystore "$stage/test.p12" -storetype PKCS12 -storepass nxr-ime-local \
    -alias probe -dname 'CN=NXR ephemeral input method test' -keyalg RSA -validity 3
"$tools/apksigner" sign --ks "$stage/test.p12" --ks-pass pass:nxr-ime-local \
    --min-sdk-version 21 --out "$stage/probe.apk" "$stage/aligned.apk"

if adb shell pm path "$package" 2>/dev/null | grep -q '^package:'; then
    printf '%s\n' 'The emulator already has a probe with the same application ID.' >&2
    exit 1
fi
original=$(adb shell settings get secure default_input_method | tr -d '\r')
case "$original" in
    *[!A-Za-z0-9_./\$]* | '' | null)
        printf '%s\n' 'The emulator does not have a restorable original keyboard component.' >&2
        exit 1 ;;
esac
case "$original" in
    */*) ;;
    *) printf '%s\n' 'The original keyboard is missing its component name.' >&2; exit 1 ;;
esac

adb install --no-incremental --no-streaming "$stage/probe.apk"
installed_probe=1
adb logcat -c
adb shell am start -n "$package/.InputMethodProbe"

# Wait for each verified callback before instructing the emulator to take the next step.
wait_for_marker() {
    for attempt in $(seq 1 15); do
        adb logcat -d -s NxrInputMethod > "$stage/logcat"
        if grep -q 'NxrInputMethod.*FAIL' "$stage/logcat"; then
            cat "$stage/logcat" >&2
            return 1
        fi
        if grep -q "NxrInputMethod.*$1" "$stage/logcat"; then
            return 0
        fi
        sleep 1
    done
    cat "$stage/logcat" >&2
    printf 'Timed out waiting for %s\n' "$1" >&2
    return 1
}

wait_for_marker READY
focus=$(adb shell dumpsys window | grep 'mCurrentFocus=' || true)
if [ -z "$focus" ] || printf '%s\n' "$focus" | grep -Fq "$package"; then
    printf '%s\n' 'The input method test must run without a focused probe window.' >&2
    exit 1
fi
for attempt in $(seq 1 12); do
    if adb shell ime list -a -s | tr -d '\r' | grep -Fxq "$component"; then
        break
    fi
    sleep 1
done
if ! adb shell ime list -a -s | tr -d '\r' | grep -Fxq "$component"; then
    adb shell ime list -a -s >&2
    printf '%s\n' 'Android did not discover the packaged fixture input method.' >&2
    exit 1
fi
adb shell "ime enable '$component'"
adb shell "ime set '$component'"
wait_for_marker SWITCHED
adb shell "ime set '$original'"
wait_for_marker PASS
cat "$stage/logcat"
