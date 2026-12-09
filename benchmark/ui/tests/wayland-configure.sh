#!/bin/sh
# Verify the native configure client against a private Wayland protocol server.
set -eu

if [ "$#" -lt 2 ] || [ "$#" -gt 5 ]; then
    echo 'Usage: wayland-configure.sh UI_TESTS XDG_SHELL_XML [cpu|gpu] [--layered] [--fractional]' >&2
    exit 2
fi

tests=$1
protocol=$2
shift 2
renderer=${1:-cpu}
if [ "$#" -gt 0 ]; then
    shift
fi
sources=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
work=$(mktemp -d)
server=
cleanup() {
    if [ -n "$server" ]; then
        kill "$server" 2>/dev/null || true
        wait "$server" 2>/dev/null || true
    fi
    rm -rf -- "$work"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

mkdir "$work/tmp" "$work/runtime"
chmod 700 "$work/runtime"
export TMPDIR="$work/tmp" XDG_RUNTIME_DIR="$work/runtime" WAYLAND_DISPLAY=nxr-configure

compile_protocol() {
    name=$1
    xml=$2
    wayland-scanner server-header "$xml" "$work/$name-server-protocol.h"
    wayland-scanner private-code "$xml" "$work/$name-protocol.c"
    "${CC:-cc}" $(pkg-config --cflags wayland-server) -c "$work/$name-protocol.c" \
        -o "$work/$name-protocol.o"
}
protocol_dir=$(pkg-config --variable=pkgdatadir wayland-protocols)
compile_protocol xdg-shell "$protocol"
compile_protocol viewporter "$protocol_dir/stable/viewporter/viewporter.xml"
compile_protocol fractional-scale-v1 "$protocol_dir/staging/fractional-scale/fractional-scale-v1.xml"
"${CXX:-c++}" -std=c++20 -I "$work" $(pkg-config --cflags wayland-server) \
    "$sources/wayland-configure-server.cc" "$work/"*-protocol.o \
    $(pkg-config --libs wayland-server) -o "$work/server"

timeout 20s "$work/server" "$@" &
server=$!
for attempt in $(seq 1 50); do
    if [ -S "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY" ]; then
        break
    fi
    kill -0 "$server"
    sleep 0.1
done
test -S "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY"
timeout 15s "$tests" --native-wayland-configure "$renderer" "$@"
wait "$server"
server=
