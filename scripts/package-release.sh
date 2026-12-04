#!/bin/sh
# Collect the release files of wmbus_efr32 from out/ into a folder, named
# wmbus_efr32-VERSION-BOARD[...], with SHA256SUMS.
#
#   scripts/package-release.sh VERSION DIST [BOARD...]
#
# Run ./build.sh wmbus_efr32 BOARD for each board first. Without BOARD, every
# board in boards/ that sets RELEASE_FORMAT in its board.conf is packaged:
#   gbl  every NAME*.gbl (Z-Wave products, flashed through their bootloader)
#   s37  NAME.s37 (development kits, flashed with Simplicity Commander)
#   kit  NAME-with-bootloader.s37 for the first flash, and NAME.gbl for
#        updates over the UART (Series 2 development kits)
set -eu

HERE=$(cd "$(dirname "$0")/.." && pwd)
APP=wmbus_efr32
VERSION=${1:?usage: package-release.sh VERSION DIST [BOARD...]}
DIST=${2:?usage: package-release.sh VERSION DIST [BOARD...]}
shift 2

release_format() {
    # board.conf is shell; only RELEASE_FORMAT is wanted here.
    # shellcheck disable=SC1090
    (RELEASE_FORMAT=; . "$HERE/boards/$1/board.conf"; echo "$RELEASE_FORMAT")
}

if [ $# -eq 0 ]; then
    for d in "$HERE"/boards/*/; do
        b=$(basename "$d")
        [ -n "$(release_format "$b")" ] && set -- "$@" "$b"
    done
fi
[ $# -gt 0 ] || { echo "no board sets RELEASE_FORMAT" >&2; exit 1; }

mkdir -p "$DIST"
for BOARD in "$@"; do
    OUT=$HERE/out/$BOARD/$APP
    FORMAT=$(release_format "$BOARD")
    case $FORMAT in
        gbl) FILES=$(ls "$OUT"/$APP*.gbl 2>/dev/null || true) ;;
        s37) FILES=$(ls "$OUT/$APP.s37" 2>/dev/null || true) ;;
        kit) FILES=$(ls "$OUT/$APP-with-bootloader.s37" "$OUT/$APP.gbl") ;;
        *)   echo "boards/$BOARD/board.conf: RELEASE_FORMAT '$FORMAT' is not gbl, s37 or kit" >&2; exit 1 ;;
    esac
    [ -n "$FILES" ] || { echo "$OUT: no $FORMAT files; run ./build.sh $APP $BOARD" >&2; exit 1; }
    for f in $FILES; do
        # wmbus_efr32.gbl -> wmbus_efr32-VERSION-BOARD.gbl,
        # wmbus_efr32-sample-keys.gbl -> wmbus_efr32-VERSION-BOARD-sample-keys.gbl
        base=$(basename "$f")
        rest=${base#"$APP"}
        cp "$f" "$DIST/$APP-$VERSION-$BOARD$rest"
    done
done

chmod 644 "$DIST"/*
(cd "$DIST" && rm -f SHA256SUMS && sha256sum -- * > SHA256SUMS)
ls -l "$DIST"
