#!/bin/sh
# Build one application for one board, in Docker.
#
#   ./build.sh APP BOARD          e.g. ./build.sh wmbus_collector slusb001
#   ./build.sh --list             list apps and boards
#   ./build.sh --all              build every app for every board
#
# Output: out/BOARD/APP/NAME.{gbl,hex,s37,bin,out,map}
#
# Only Docker is needed on the host. The image (docker/Dockerfile) pins Gecko
# SDK 4.4.6, slc-cli 6.0.22, GCC 12.2.rel1 and Simplicity Commander 1.25.0. With SKIP_IMAGE_BUILD=1 the
# image must already exist under its tag (CI builds it with a layer cache).
set -eu

HERE=$(cd "$(dirname "$0")" && pwd)
IMAGE=wmbus-efr32-builder:gsdk-4.4.6
GSDK_IN_IMAGE=/opt/gecko_sdk_4.4.6

if [ "${1:-}" = "--list" ]; then
    echo "apps:";   for d in "$HERE"/apps/*/;   do echo "  $(basename "$d")"; done
    echo "boards:"; for d in "$HERE"/boards/*/; do echo "  $(basename "$d")"; done
    exit 0
fi

if [ "${1:-}" = "--all" ]; then
    for b in "$HERE"/boards/*/; do
        for a in "$HERE"/apps/*/; do
            "$0" "$(basename "$a")" "$(basename "$b")"
        done
    done
    exit 0
fi

APP=${1:?usage: build.sh APP BOARD (or --list)}
BOARD=${2:?usage: build.sh APP BOARD (or --list)}
APP=${APP%/}; APP=${APP#apps/}
BOARD=${BOARD%/}; BOARD=${BOARD#boards/}

[ -f "$HERE/apps/$APP/app.conf" ] || { echo "no apps/$APP/app.conf" >&2; exit 1; }
[ -f "$HERE/boards/$BOARD/board.conf" ] || { echo "no boards/$BOARD/board.conf" >&2; exit 1; }

# The WSL setup on this project's dev machine runs dockerd on a shared socket.
if [ -z "${DOCKER_HOST:-}" ] && [ -S /mnt/wsl/shared-docker/docker.sock ] \
    && ! docker info >/dev/null 2>&1; then
    export DOCKER_HOST=unix:///mnt/wsl/shared-docker/docker.sock
fi

# Identifies the build in the firmware: the nearest tag and the repo's commit,
# marked dirty if there are uncommitted changes.
BUILD_ID=$(git -C "$HERE" describe --tags --always --dirty --abbrev=10 2>/dev/null || echo unknown)

[ "${SKIP_IMAGE_BUILD:-}" = 1 ] || docker build -q -t "$IMAGE" "$HERE/docker" >/dev/null
OUT="$HERE/out/$BOARD/$APP"
rm -rf "$OUT"    # a failed build must not leave the previous files behind
mkdir -p "$OUT"
docker run --rm \
    -u "$(id -u):$(id -g)" \
    -v "$HERE:/src:ro" \
    -v "$HERE/slc/wmbus_efr32:$GSDK_IN_IMAGE/extension/wmbus_efr32:ro" \
    -v "$OUT:/out" \
    -e BUILD_ID="$BUILD_ID" \
    "$IMAGE" sh /src/scripts/build-in-container.sh "$APP" "$BOARD"
