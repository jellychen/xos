#!/bin/sh
# Run the X11 drag fixture with a private X server and a real window manager.
set -eu

fixture=$1
scratch=$(mktemp -d)
server=
manager=
client=
cleanup() {
    for process in "$client" "$manager" "$server"; do
        if [ -n "$process" ]; then
            kill "$process" 2>/dev/null || true
        fi
    done
    rm -rf "$scratch"
}
trap cleanup EXIT

Xvfb -screen 0 1024x768x24 -nolisten tcp -ac -displayfd 3 \
    3>"$scratch/display" >"$scratch/xvfb.log" 2>&1 &
server=$!
tries=0
while [ ! -s "$scratch/display" ] && [ "$tries" -lt 50 ]; do
    sleep 0.1
    tries=$((tries + 1))
done
if [ ! -s "$scratch/display" ]; then
    cat "$scratch/xvfb.log"
    exit 1
fi
export DISPLAY=":$(cat "$scratch/display")"

cat >"$scratch/twmrc" <<'EOF'
RandomPlacement
OpaqueMove
NoGrabServer
TitleFont "fixed"
Button1 = : title : f.move
EOF
twm -f "$scratch/twmrc" >"$scratch/twm.log" 2>&1 &
manager=$!
sleep 0.3
if ! kill -0 "$manager" 2>/dev/null; then
    cat "$scratch/twm.log"
    exit 1
fi

"$fixture" >"$scratch/window.log" 2>&1 &
client=$!
tries=0
coords=
while [ "$tries" -lt 50 ]; do
    coords=$(sed -n 's/^X11_WINDOW=//p' "$scratch/window.log")
    [ -z "$coords" ] || break
    sleep 0.1
    tries=$((tries + 1))
done
if [ -z "$coords" ]; then
    cat "$scratch/window.log" "$scratch/twm.log"
    exit 1
fi

x=$((${coords%,*} + 70))
y=$((${coords#*,} - 8))
xdotool mousemove "$x" "$y" mousedown 1
step=1
while [ "$step" -le 10 ]; do
    xdotool mousemove "$((x + 7 * step))" "$((y + 4 * step))"
    sleep 0.05
    step=$((step + 1))
done
xdotool mouseup 1
result=0
wait "$client" || result=$?
client=
cat "$scratch/window.log"
exit "$result"
