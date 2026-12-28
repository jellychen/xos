#!/bin/sh
# Run after rebuilding both targets. Never replace the checked-in baselines.
set -eu
here=$(CDPATH='' cd "$(dirname "$0")" && pwd)
cd "$here/../../../.."
release=${1:-build/macosx/arm64/release}
tests="$release/sr3d_cad_tests"
kernel="$release/libnerion-cad-kernel.a"
if [ ! -x "$tests" ] || [ ! -f "$kernel" ] || [ "$kernel" -nt "$tests" ]; then
    echo "Rebuild sr3d_cad_tests and the kernel in $release first." >&2
    exit 3
fi
out=$(mktemp -d "${TMPDIR:-/tmp}/sr3d-solid.XXXXXXXX")
echo "Results in $out"
mixed=benchmark/turbo-shape/solid/step-mixed.cc
arc=benchmark/turbo-shape/solid/arc-stationary.cc
{
    uname -smr
    shasum -a 256 "$kernel" "$tests" "$here/solid-repro.cc" "$here/knife-repro.cc" "$mixed" "$arc"
} >"$out/build.txt"
trap 'rm -f "$out/solid-repro" "$out/knife-repro" "$out/step-mixed" "$out/arc-stationary" "$out/mixed.step"' EXIT
build_check() {
    "${CXX:-clang++}" -std=c++20 -Icomponents/turbo-shape -I. -I/opt/homebrew/opt/glm/include \
        -Ibuild/sr3d-sdk/absl/include "$1" "$kernel" -o "$out/$2" || exit 3
}
build_check "$here/solid-repro.cc" solid-repro
build_check "$here/knife-repro.cc" knife-repro
build_check "$mixed" step-mixed
build_check "$arc" arc-stationary
status=0
run_check() {
    name=$1
    shift
    rc=0
    "$@" >"$out/$name" 2>"$out/$name.log" || rc=$?
    cat "$out/$name.log" >&2
    echo "$name exit=$rc" | tee -a "$out/build.txt"
    if [ "$rc" -gt 2 ] || { [ "$name" = repro.txt ] && [ "$rc" = 2 ]; }; then
        status=3
    elif [ "$rc" -gt "$status" ]; then
        status=$rc
    fi
}
run_check repro.txt "$out/solid-repro"
cat "$out/repro.txt"
run_check knife.txt "$out/knife-repro"
cat "$out/knife.txt"
run_check mixed.txt "$out/step-mixed" "$out/mixed.step"
cat "$out/mixed.txt"
run_check arc-stationary.csv "$out/arc-stationary"
cat "$out/arc-stationary.csv"
run_check solid-audit.csv "$tests" --solid-audit
run_check conic-audit.csv "$tests" --conic-audit
run_check roll-audit.csv "$tests" --roll-audit
run_check oblique-audit.csv "$tests" --oblique-audit
run_check repeat-audit.csv "$tests" --repeat-audit
exit "$status"
