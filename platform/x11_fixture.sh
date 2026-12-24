#!/bin/sh
# Never attach to the caller's display/clipboard. CTest registers this only with
# -DVOXKEY_X11_INTEGRATION=ON; the binary also verifies Xvfb process ancestry.
set -eu
binary=$1
work=$(mktemp -d "$PWD/vox-x11-test.XXXXXX")
cleanup() {
    # mktemp allocates this new test-owned directory below the current build dir.
    test -n "$work" && test "${work%/*}" = "$PWD" || exit 1
    case "${work##*/}" in vox-x11-test.??????) rm -rf -- "$work";; esac
}
trap cleanup EXIT
mkdir -m 700 "$work/home" "$work/runtime" "$work/temp" "$work/config" "$work/cache" "$work/data"
unset DISPLAY XAUTHORITY WAYLAND_DISPLAY DBUS_SESSION_BUS_ADDRESS SESSION_MANAGER
export HOME="$work/home" XDG_RUNTIME_DIR="$work/runtime" TMPDIR="$work/temp"
export XDG_CONFIG_HOME="$work/config" XDG_CACHE_HOME="$work/cache" XDG_DATA_HOME="$work/data"
export XDG_SESSION_TYPE=x11 QT_QPA_PLATFORM=xcb
# Subshell's exec preserves the PID; Xvfb must be this xvfb-run's own child.
sh -c 'export VOXKEY_X11_TEST_OWNER=$$; exec xvfb-run -a -n 198 -s "-screen 0 1024x768x24 -nolisten tcp" "$1"' sh "$binary"
