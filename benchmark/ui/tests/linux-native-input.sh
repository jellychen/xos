#!/bin/sh
set -eu

case "$#" in
    0) set -- xmake run ui_tests ;;
    1) set -- "$(realpath -- "$1")" ;;
    *) echo 'Usage: linux-native-input.sh [UI_TESTS]' >&2; exit 2 ;;
esac

cd "$(dirname "$0")/../../.."
exec xvfb-run -a -s '-noreset -screen 0 1600x1000x24' bash -eu -c '
    export LC_ALL=C.UTF-8 XMODIFIERS=@im=none
    export XCOMPOSEFILE=/usr/share/X11/locale/en_US.UTF-8/Compose
    export XKB_DEFAULT_OPTIONS=compose:ralt
    setxkbmap -layout us -option compose:ralt
    "$@" --native-x11-input

    export XCOMPOSEFILE="$PWD/benchmark/ui/tests/wayland-native.xcompose"
    export XDG_RUNTIME_DIR
    XDG_RUNTIME_DIR=$(mktemp -d)
    export WAYLAND_DISPLAY=nxr-input-test
    compositor=
    client=
    cleanup() {
        local result=$?
        if [[ -n $client ]]; then kill "$client" 2>/dev/null || true; fi
        if [[ -n $compositor ]]; then kill "$compositor" 2>/dev/null || true; fi
        wait 2>/dev/null || true
        if [[ -f $XDG_RUNTIME_DIR/client.log ]]; then cat "$XDG_RUNTIME_DIR/client.log"; fi
        if (( result != 0 )) && [[ -f $XDG_RUNTIME_DIR/weston.log ]]; then
            tail -20 "$XDG_RUNTIME_DIR/weston.log"
        fi
        rm -rf "$XDG_RUNTIME_DIR"
    }
    trap cleanup EXIT
    weston_options=(
        --no-config --backend=x11 --renderer=pixman --shell=desktop --idle-time=0
        --width=1400 --height=900 --socket="$WAYLAND_DISPLAY"
        --log="$XDG_RUNTIME_DIR/weston.log"
    )
    weston "${weston_options[@]}" &
    compositor=$!
    for attempt in {1..80}; do
        if [[ -S $XDG_RUNTIME_DIR/$WAYLAND_DISPLAY ]]; then break; fi
        sleep 0.05
    done
    [[ -S $XDG_RUNTIME_DIR/$WAYLAND_DISPLAY ]]
    for attempt in {1..80}; do
        output=$(xdotool search --onlyvisible --class weston | head -1)
        if [[ -n $output ]]; then break; fi
        sleep 0.05
    done
    if [[ -z $output ]]; then
        xwininfo -root -tree >&2
        exit 1
    fi
    timeout 5s xdotool windowfocus --sync "$output"
    "$@" --native-wayland-input > "$XDG_RUNTIME_DIR/client.log" 2>&1 &
    client=$!

    await_stage() {
        local stage=$1
        local attempt
        for attempt in {1..80}; do
            if grep -Fxq "wayland-input: $stage" "$XDG_RUNTIME_DIR/client.log"; then return; fi
            if ! kill -0 "$client" 2>/dev/null; then break; fi
            sleep 0.05
        done
        return 1
    }

    await_stage type
    xdotool key a Tab b
    await_stage undo
    xdotool key ctrl+z
    await_stage compose
    xdotool key Multi_key apostrophe e
    await_stage compose-long
    xdotool key Multi_key o x
    await_stage undo-compose
    xdotool key ctrl+z
    await_stage switch
    xdotool key Multi_key apostrophe Tab e
    await_stage word
    xdotool key ctrl+Right ctrl+BackSpace
    wait "$client"
' linux-native-input "$@"
