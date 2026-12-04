#!/bin/sh
# Simplicity Commander from the build image (docker/Dockerfile), with the
# J-Links on this machine's USB passed in.
#
#   scripts/commander.sh ARGS...    e.g. scripts/commander.sh device info
#
# The current directory is mounted, so file arguments must lie below it. On
# WSL, attach the J-Link with usbipd first. Without a J-Link, commands that
# need none (convert, gbl3, --ip ...) still work.
#
# Never use --masserase: it wipes the Z-Wave NVM3. See docs/flashing.md.
set -eu

HERE=$(cd "$(dirname "$0")/.." && pwd)
IMAGE=wmbus-efr32-builder:gsdk-4.4.6

if [ -z "${DOCKER_HOST:-}" ] && [ -S /mnt/wsl/shared-docker/docker.sock ] \
    && ! docker info >/dev/null 2>&1; then
    export DOCKER_HOST=unix:///mnt/wsl/shared-docker/docker.sock
fi
[ "${SKIP_IMAGE_BUILD:-}" = 1 ] || docker build -q -t "$IMAGE" "$HERE/docker" >/dev/null

# SEGGER's USB vendor ID is 1366.
DEVICES=
for d in /sys/bus/usb/devices/*/; do
    [ "$(cat "$d/idVendor" 2>/dev/null)" = 1366 ] || continue
    DEVICES="$DEVICES --device $(printf '/dev/bus/usb/%03d/%03d' "$(cat "$d/busnum")" "$(cat "$d/devnum")")"
done
[ -n "$DEVICES" ] || echo "commander.sh: no J-Link on USB" >&2

# USB nodes are root-only without a udev rule. Open up the container's own
# copies (the host's are untouched), then run Commander as the caller, so
# that the files it writes belong to them.
# shellcheck disable=SC2086 # DEVICES is a list of options
# shellcheck disable=SC2016 # expanded in the container
exec docker run --rm $DEVICES -v "$PWD:$PWD" -w "$PWD" \
    -e RUN_UID="$(id -u)" -e RUN_GID="$(id -g)" "$IMAGE" sh -c '
        [ ! -d /dev/bus/usb ] || chmod -R a+rwX /dev/bus/usb
        exec setpriv --reuid "$RUN_UID" --regid "$RUN_GID" --clear-groups commander "$@"' \
    commander "$@"
