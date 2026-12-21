#!/bin/sh
# Run native Linux regressions and the 50,000-row benchmark on private desktop sessions.
set -eu

usage() {
    echo 'Usage: linux-native-suite.sh UI_TESTS UI_CHAT_DEMO [--verify-performance] [--x11-display=DISPLAY] [--x11-high-resolution-wheel]' >&2
    exit 2
}

if [ "$#" -lt 2 ]; then
    usage
fi

tests=$(realpath -- "$1")
chat=$(realpath -- "$2")
shift 2
verify=
x11_display=
x11_high_resolution_wheel=
for option do
    case "$option" in
        --verify-performance) verify=$option ;;
        --x11-display=?*) x11_display=${option#--x11-display=} ;;
        --x11-high-resolution-wheel) x11_high_resolution_wheel=yes ;;
        *) usage ;;
    esac
done
set --
if [ -n "$verify" ]; then
    set -- "$verify"
fi
test -x "$tests" && test -x "$chat" || {
    echo 'Build ui_tests and ui_chat_demo before running the Linux native suite.' >&2
    exit 2
}
sources=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
protocols=$(pkg-config --variable=pkgdatadir wayland-protocols)
xdg_shell="$protocols/stable/xdg-shell/xdg-shell.xml"
text_input="$protocols/unstable/text-input/text-input-unstable-v3.xml"
display_options='-noreset -screen 0 1900x1200x24 -nolisten tcp'
result=0

run() {
    name=$1
    shift
    printf '\n%s\n' "$name"
    if "$@"; then
        printf 'PASS %s\n' "$name"
    else
        status=$?
        printf 'FAIL %s (exit %s)\n' "$name" "$status" >&2
        result=1
    fi
}

run "X11 native windows" xvfb-run -a -s "$display_options" timeout 30s sh -eu -c '
    openbox --sm-disable >/dev/null 2>&1 &
    manager=$!
    stop_manager() {
        kill "$manager" 2>/dev/null || true
        wait "$manager" 2>/dev/null || true
    }
    trap stop_manager EXIT
    trap "exit 143" TERM
    for attempt in $(seq 1 100); do
        kill -0 "$manager"
        if xprop -root _NET_SUPPORTING_WM_CHECK | grep -q "window id"; then
            "$1" --native-x11
            "$1" --native-x11-window
            "$1" --native-frame-coalescing x11
            "$1" --native-window-messages x11
            "$1" --native-file-picker x11
            for phase in swap-initial swap-mapped bind-mapped; do
                "$1" --native-egl-recovery x11 "$phase"
            done
            exit
        fi
        sleep 0.05
    done
    echo "Openbox did not become ready" >&2
    exit 1
' linux-native-suite "$tests"

run "X11 resize bursts" xvfb-run -a -s "$display_options" timeout 20s \
    "$tests" --native-x11-resize-burst
run "X11 live DPI changes" xvfb-run -a -s "$display_options" timeout 20s \
    "$tests" --native-x11-dpi
run "X11 Present rejection and remap recovery" xvfb-run -a -s "$display_options" timeout 20s \
    "$tests" --native-x11-present-rejection
run "X11 transparent CPU and GPU" xvfb-run -a -s "$display_options" timeout 20s \
    "$tests" --native-x11-layered
run "X11 wheel input" xvfb-run -a -s "$display_options" timeout 20s \
    "$tests" --native-x11-scroll
for renderer in cpu gpu; do
    run "X11 charts ($renderer)" xvfb-run -a -s "$display_options" timeout 35s \
        "$tests" --native-charts "$renderer" x11
done
if [ -n "$x11_high_resolution_wheel" ]; then
    run "X11 high-resolution wheel and native Present pacing" \
        python3 "$sources/x11-scroll-uinput.py" "$tests"
    run "X11 touchpad release and native Present pacing" \
        python3 "$sources/x11-scroll-uinput.py" "$tests" --touchpad
fi
run "X11 and Wayland native keyboard input" sh "$sources/linux-native-input.sh" "$tests"
check_wayland_background() (
    work=$(mktemp -d) || return 1
    trap 'rm -f "$work/blur-test"; rmdir "$work"' EXIT
    ui="$sources/../../../components/ui"
    "${CXX:-c++}" -std=c++20 -I "$ui" $(pkg-config --cflags wayland-client) \
        "$sources/wayland-background.cc" "$ui/backend/platform/linux/wayland/background-effect.cc" \
        -o "$work/blur-test" && "$work/blur-test"
)
run "Wayland blur negotiation and fallback" check_wayland_background
run "Wayland text-input-v3" sh "$sources/wayland-ime.sh" "$tests" "$xdg_shell" "$text_input"
run "Wayland configure CPU" sh "$sources/wayland-configure.sh" "$tests" "$xdg_shell" cpu
run "Wayland transparent CPU" sh "$sources/wayland-configure.sh" "$tests" "$xdg_shell" cpu --layered
run "Wayland GPU request with CPU fallback" sh "$sources/wayland-configure.sh" "$tests" "$xdg_shell" gpu
run "Wayland native fractional scaling" \
    sh "$sources/wayland-configure.sh" "$tests" "$xdg_shell" cpu --fractional
run "Wayland transparent fractional scaling with GPU fallback" \
    sh "$sources/wayland-configure.sh" "$tests" "$xdg_shell" gpu --fractional --layered
run "Wayland 2x native EGL and GPU tiles" sh "$sources/wayland-native-tiles.sh" "$tests"
if [ -n "$x11_display" ]; then
    run "X11 chat performance" env DISPLAY="$x11_display" python3 "$sources/chat-native-keys.py" \
        --private-display "$chat" x11 "$@"
else
    run "X11 chat performance (Xvfb)" python3 "$sources/chat-native-keys.py" "$chat" x11
    if [ -n "$verify" ]; then
        echo 'Strict X11 performance needs --x11-display pointing to a private X server with a refresh rate.' >&2
        result=1
    fi
fi
run "Wayland chat performance" python3 "$sources/chat-native-keys.py" "$chat" wayland "$@"
exit "$result"
