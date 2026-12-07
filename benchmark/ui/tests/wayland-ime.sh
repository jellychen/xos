#!/bin/sh
# Run the native client against a private text-input-v3 compositor using a temporary build.
set -eu

if [ "$#" -ne 3 ]; then
    echo 'Usage: wayland-ime.sh UI_TESTS XDG_SHELL_XML TEXT_INPUT_V3_XML' >&2
    exit 2
fi

tests=$1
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
export TMPDIR="$work/tmp" XDG_RUNTIME_DIR="$work/runtime" WAYLAND_DISPLAY=nxr-ime

generate() {
    wayland-scanner server-header "$1" "$work/$2-server-protocol.h"
    wayland-scanner private-code "$1" "$work/$2-protocol.c"
    "${CC:-cc}" $(pkg-config --cflags wayland-server) -c "$work/$2-protocol.c" \
        -o "$work/$2-protocol.o"
}
generate "$2" xdg-shell
generate "$3" text-input-v3
"${CXX:-c++}" -std=c++20 -I "$work" $(pkg-config --cflags wayland-server xkbcommon) \
    "$sources/wayland-ime-server.cc" "$work/xdg-shell-protocol.o" "$work/text-input-v3-protocol.o" \
    $(pkg-config --libs wayland-server xkbcommon) -o "$work/server"

timeout 20s "$work/server" &
server=$!
for attempt in $(seq 1 50); do
    if [ -S "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY" ]; then
        break
    fi
    kill -0 "$server"
    sleep 0.1
done
test -S "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY"
timeout 15s "$tests" --native-wayland-ime
wait "$server"
server=
