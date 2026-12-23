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
    # The number may be another program's by now, even that of a grep for "Xvfb".
    [ -s "$pid_file" ] || return 1
    case "$(tr '\0' ' ' 2>/dev/null < "/proc/$(cat "$pid_file")/cmdline")" in "Xvfb :$number "*) return 0 ;; esac
    return 1
}

case $action in
start)
    if running; then exit 0; fi  # Left over from a run that was interrupted.
    mkdir -p "$state"
    # It says its number when it can be used. A socket can be there from one that was killed.
    ready="$state/test-display.ready"
    : > "$ready"
    setsid Xvfb ":$number" -displayfd 3 -screen 0 1920x1200x24 -nolisten tcp < /dev/null > "$state/test-display.log" 2>&1 3> "$ready" &
    echo $! > "$pid_file"
    for _ in $(seq 100); do
        if [ -s "$ready" ] && running; then exit 0; fi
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
