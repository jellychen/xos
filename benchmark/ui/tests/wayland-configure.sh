#!/bin/sh
# Verify the native configure client against a private Wayland protocol server.
set -eu

if [ "$#" -lt 2 ] || [ "$#" -gt 4 ] || { [ "$#" -eq 4 ] && [ "$4" != '--layered' ]; }; then
    echo 'Usage: wayland-configure.sh UI_TESTS XDG_SHELL_XML [cpu|gpu] [--layered]' >&2
    exit 2
fi

tests=$1
protocol=$2
renderer=${3:-cpu}
layered=${4:-}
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

wayland-scanner server-header "$protocol" "$work/xdg-shell-server-protocol.h"
wayland-scanner private-code "$protocol" "$work/xdg-shell-protocol.c"
"${CC:-cc}" $(pkg-config --cflags wayland-server) -c "$work/xdg-shell-protocol.c" \
    -o "$work/xdg-shell-protocol.o"
"${CXX:-c++}" -std=c++20 -I "$work" $(pkg-config --cflags wayland-server) \
    "$sources/wayland-configure-server.cc" "$work/xdg-shell-protocol.o" \
    $(pkg-config --libs wayland-server) -o "$work/server"

timeout 20s "$work/server" ${layered:+"$layered"} &
server=$!
for attempt in $(seq 1 50); do
    if [ -S "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY" ]; then
        break
    fi
    kill -0 "$server"
    sleep 0.1
done
test -S "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY"
timeout 15s "$tests" --native-wayland-configure "$renderer" ${layered:+"$layered"}
wait "$server"
server=
