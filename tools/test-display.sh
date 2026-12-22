#!/bin/sh
# SPDX-License-Identifier: MS-PL
#
# The virtual screen of the test suite: CTest starts it before the first test that opens a window
# and stops it after the last one, so that no test ever appears on somebody's desktop.
#
#   tools/test-display.sh start|stop <display number> <directory for its state>
set -eu
action=$1 number=$2 state=$3
pid_file="$state/test-display.pid"

running() {
    [ -s "$pid_file" ] && tr '\0' ' ' < "/proc/$(cat "$pid_file")/cmdline" 2>/dev/null | grep -q "Xvfb :$number "
}

case $action in
start)
    if running; then exit 0; fi  # Left over from a run that was interrupted.
    mkdir -p "$state"
    setsid Xvfb ":$number" -screen 0 1920x1200x24 -nolisten tcp < /dev/null > "$state/test-display.log" 2>&1 &
    echo $! > "$pid_file"
    for _ in $(seq 100); do
        if [ -S "/tmp/.X11-unix/X$number" ] && running; then exit 0; fi
        sleep 0.1
    done
    echo "Xvfb did not start:" >&2
    cat "$state/test-display.log" >&2
    exit 1
    ;;
stop)
    if running; then kill "$(cat "$pid_file")"; fi
    rm -f "$pid_file"
    ;;
*)
    echo "usage: $0 start|stop <display number> <state directory>" >&2
    exit 2
    ;;
esac
