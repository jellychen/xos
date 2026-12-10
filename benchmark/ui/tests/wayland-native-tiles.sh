#!/bin/sh
# Verify 2x rendering, frame coalescing and recovery under a native compositor.
set -eu

if [ "$#" -ne 1 ]; then
    echo 'Usage: wayland-native-tiles.sh UI_TESTS' >&2
    exit 2
fi
tests=$(realpath -- "$1")
test -x "$tests"

exec xvfb-run -a -s '-noreset -screen 0 2300x1500x24 -nolisten tcp' sh -eu -c '
    XDG_RUNTIME_DIR=$(mktemp -d)
    export XDG_RUNTIME_DIR WAYLAND_DISPLAY=nxr-direct-scale
    weston --no-config --backend=x11 --renderer=pixman --shell=desktop --idle-time=0 \
        --width=1000 --height=700 --scale=2 --socket="$WAYLAND_DISPLAY" \
        --log="$XDG_RUNTIME_DIR/weston.log" &
    compositor=$!
    cleanup() {
        kill "$compositor" 2>/dev/null || true
        wait "$compositor" 2>/dev/null || true
        rm -rf -- "$XDG_RUNTIME_DIR"
    }
    trap cleanup EXIT
    trap "exit 143" TERM
    for attempt in $(seq 1 100); do
        if test -S "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY"; then break; fi
        kill -0 "$compositor"
        sleep 0.05
    done
    test -S "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY"
    protocol="$XDG_RUNTIME_DIR/protocol.log"
    if ! WAYLAND_DEBUG=client timeout 20s "$1" --native-wayland > "$protocol" 2>&1; then
        tail -40 "$protocol" >&2
        exit 1
    fi
    if ! grep -q "set_buffer_scale(2)" "$protocol" &&
       ! { grep -Eq "wp_fractional_scale_v1.*[.]preferred_scale\(240\)" "$protocol" &&
           grep -Eq "wp_viewport.*[.]set_destination\(" "$protocol" &&
           grep -q "set_buffer_scale(1)" "$protocol"; }; then
        tail -40 "$protocol" >&2
        exit 1
    fi
    timeout 10s "$1" --native-frame-coalescing wayland
    timeout 10s "$1" --native-window-messages wayland
    timeout 20s "$1" --native-file-picker wayland
    timeout 10s "$1" --native-wayland-layered
    timeout 10s "$1" --native-gpu
    for renderer in cpu gpu; do
        timeout 30s "$1" --native-charts "$renderer" wayland
    done
    for phase in swap-initial swap-mapped bind-mapped; do
        timeout 10s "$1" --native-egl-recovery wayland "$phase"
    done
' wayland-native-tiles "$tests"
