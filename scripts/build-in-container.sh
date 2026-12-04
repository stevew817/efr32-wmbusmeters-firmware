#!/bin/sh
# Runs inside the image from docker/Dockerfile; see ../build.sh.
#   /src = the repository (read-only), /out = output directory
#   $1 = app (apps/<app>), $2 = board (boards/<board>)
#
# boards/<board>/board.conf sets BOARD, PART, SDID, RADIOCONF_FAMILY, HFXO_FREQ, BOARD_COMPONENTS, GBL_ARGS,
# optionally SERIES, BOOTLOADER and GBL_KEYS, and defines board_configure(). apps/<app>/app.conf sets NAME and SDK_SOURCES and
# may define app_configure(). Both functions run in the generated project and
# can call set_pins and set_config.

set -eu

APP=${1:?usage: build-in-container.sh APP BOARD}
BOARD=${2:?usage: build-in-container.sh APP BOARD}
APPDIR=/src/apps/$APP
BOARDDIR=/src/boards/$BOARD
WORK=/tmp/work
GEN=$WORK/gen
OUT=/out

BOARD_COMPONENTS=
GBL_KEYS=
BOOTLOADER=
SERIES=1
HFXO_FREQ=
RADIOCONF_FAMILY=
SDK_SOURCES=
app_configure() { :; }
. "$BOARDDIR/board.conf"
. "$APPDIR/app.conf"
[ -n "$HFXO_FREQ" ] || { echo "$BOARDDIR/board.conf must set HFXO_FREQ" >&2; exit 1; }
[ -n "$RADIOCONF_FAMILY" ] || { echo "$BOARDDIR/board.conf must set RADIOCONF_FAMILY" >&2; exit 1; }

set_pins()   { python3 /src/scripts/set_pins.py "$@"; }
set_config() { python3 /src/scripts/set_config.py "$@"; }

rm -rf "$WORK"
mkdir -p "$WORK"
cp -r "$APPDIR" "$WORK/proj"
# Code shared by all apps (board.h, CTUNE, line commands); each app's .slcp
# lists the files it compiles.
cp /src/common/* "$WORK/proj/"
# Stock SDK sources the app compiles unchanged (listed in its .slcp).
for f in $SDK_SOURCES; do
    cp "$GSDK/$f" "$WORK/proj/"
done

# Every PHY must be calculated for the board's crystal (39 MHz on Z-Wave
# parts), not the reference boards' 38.4 MHz; otherwise it lands ~1.5 % off.
# - Base/Custom profile PHYs take xtal_frequency_hz as a profile input.
# - The Mbus profile forces 38.4 MHz on Series 1 (Profile_Mbus.py), so run a
#   copy of the SDK's radio configurator with that one line changed.
# App radioconfs written for any die say part_family="BOARD"; every radioconf
# must end up naming the board's die.
SERIES2_ARG=
[ "$SERIES" = 2 ] && SERIES2_ARG=--series2
for rc in "$WORK"/proj/*.radioconf; do
    [ -e "$rc" ] || continue
    sed -i "s/part_family=\"BOARD\"/part_family=\"$RADIOCONF_FAMILY\"/" "$rc"
    grep -q "part_family=\"$RADIOCONF_FAMILY\"" "$rc" \
        || { echo "$rc: part_family is not $RADIOCONF_FAMILY" >&2; grep -o 'part_family="[a-z]*"' "$rc" >&2; exit 1; }
    python3 /src/scripts/radioconf_xtal.py "$rc" "$HFXO_FREQ" ${SERIES2_ARG:+"$SERIES2_ARG"}
done
RADIOCONF=$WORK/efr32_multiphy_configurator
cp -r "$GSDK/platform/radio/efr32_multiphy_configurator" "$RADIOCONF"
MBUS_PROFILE=$RADIOCONF/pyradioconfig/parts/common/profiles/Profile_Mbus.py
[ "$(grep -c 'xtal_frequency_hz.value_forced = 38400000' "$MBUS_PROFILE")" -eq 1 ] \
    || { echo "$MBUS_PROFILE: expected one forced 38.4 MHz crystal" >&2; exit 1; }
sed -i "s/xtal_frequency_hz.value_forced = 38400000/xtal_frequency_hz.value_forced = $HFXO_FREQ/" "$MBUS_PROFILE"

# Series 2: the configurator turns "adjust TX by the receiver's AFC" off, but
# zeroes its scale only for one-shot AFC, so the C1/T1 and C2 PHYs keep one.
# After the receiver has locked onto noise, transmissions then miss the
# channel (brd2705a: TX:OK, but nothing received). Zero it always.
if [ "$SERIES" = 2 ]; then
    AFC_CALC=$RADIOCONF/pyradioconfig/parts/$RADIOCONF_FAMILY/calculators/calc_freq_offset_comp.py
    [ "$(grep -c 'if (afc_tx_adjust_enable == False) and afc_oneshot:' "$AFC_CALC")" -eq 1 ] \
        || { echo "$AFC_CALC: expected one afc_scale_tx special case" >&2; exit 1; }
    sed -i 's/if (afc_tx_adjust_enable == False) and afc_oneshot:/if afc_tx_adjust_enable == False:/' "$AFC_CALC"
fi

WITH=$PART
[ -n "$BOARD_COMPONENTS" ] && WITH="$WITH,$BOARD_COMPONENTS"

slc generate \
    --trust-totality \
    --sdk "$GSDK" \
    --project-file "$WORK/proj/$NAME.slcp" \
    --export-destination "$GEN" \
    --with "$WITH" \
    --new-project --copy-proj-sources \
    --toolchain toolchain_gcc \
    --toolchain-locations "gcc:$GCC_DIR" \
    --tool-path "$SLC_PYTHON_PACK,$RADIOCONF" \
    --output-type makefile

cd "$GEN"
set_config config/sl_device_init_hfxo_config.h SL_DEVICE_INIT_HFXO_FREQ="$HFXO_FREQ"
board_configure
app_configure

# Series 2: rescue_early() starts the watchdog on the 1 kHz ULFRCO before
# sl_system_init(). The SDK's clock set-up would then switch it to a 32 kHz
# clock and cut the 4 s timeout to 125 ms. Leave its clock alone.
if [ "$SERIES" = 2 ]; then
    CLOCKS=autogen/sl_device_init_clocks.c
    [ "$(grep -c 'CMU_CLOCK_SELECT_SET(WDOG0, ' $CLOCKS)" -eq 1 ] \
        || { echo "$CLOCKS: expected one WDOG0 clock selection" >&2; exit 1; }
    sed -i '/CMU_CLOCK_SELECT_SET(WDOG0, /d' $CLOCKS
fi

# ApplicationProperties version, which the board's bootloader may check
# against rollback (board.conf APP_VERSION).
if [ -n "${APP_VERSION:-}" ]; then
    [ -f config/app_properties_config.h ] \
        || { echo "APP_VERSION set, but no config/app_properties_config.h" >&2; exit 1; }
    set_config config/app_properties_config.h SL_APPLICATION_VERSION="$APP_VERSION"
fi
# ApplicationProperties product ID (board.conf APP_PRODUCT_ID, 32 hex digits).
if [ -n "${APP_PRODUCT_ID:-}" ]; then
    echo "$APP_PRODUCT_ID" | grep -qxE '[0-9a-fA-F]{32}' \
        || { echo "APP_PRODUCT_ID must be 32 hex digits" >&2; exit 1; }
    PID_C="{ $(echo "$APP_PRODUCT_ID" | sed -E 's/(..)/0x\1, /g; s/, $//') }"
    set_config config/app_properties_config.h SL_APPLICATION_PRODUCT_ID="$PID_C"
fi

# The board layer's C header, and build_id.h, next to the project's sources.
cp "$BOARDDIR/board_config.h" "$GEN/board_config.h"
printf '#define BUILD_ID "%s"\n#define BUILD_BOARD "%s"\n#define BUILD_PART "%s"\n' \
    "${BUILD_ID:-unknown}" "$BOARD" "$PART" > "$GEN/build_id.h"

# slc leaves pin blocks of a board-less project behind a #warning; every one
# must have been filled in by board_configure().
if grep -rl '#warning .*not configured' "$GEN/config"; then
    echo "unconfigured pins left in the files above" >&2
    exit 1
fi

# Never ship a PHY calculated for another crystal, and never let slc drop a
# radioconf silently.
if ls "$WORK"/proj/*.radioconf >/dev/null 2>&1 && [ -z "$(find "$GEN" -name rail_config.c)" ]; then
    echo "the radio configurator produced no rail_config.c" >&2
    exit 1
fi
for rc in $(find "$GEN" -name rail_config.c); do
    grep -q "xtalFrequencyHz = ${HFXO_FREQ}UL" "$rc" \
        || { echo "$rc: PHY not calculated for $HFXO_FREQ Hz" >&2; grep -n xtalFrequencyHz "$rc" >&2; exit 1; }
done

make -C "$GEN" -f "$NAME.Makefile" -j"$(nproc)" release

ELF=$(find "$GEN/build" -name "$NAME.out" | head -1)
arm-none-eabi-objcopy -O binary "$ELF" "$WORK/$NAME.bin"
arm-none-eabi-objcopy -O ihex "$ELF" "$WORK/$NAME.hex"
# Motorola S-records (S3), the format Simplicity Commander and Studio use.
arm-none-eabi-objcopy -O srec --srec-forceS3 "$ELF" "$WORK/$NAME.s37"

# Hard rule: never write into the Z-Wave NVM3 region. An app that links NVM3
# would get an NVM3 area chosen by the linker, at the top of flash, which is
# where the Z-Wave firmware keeps its NVM3. Refuse until the board layer
# defines a separate area.
sym() { arm-none-eabi-nm "$ELF" | awk -v s="$1" '$3 == s { print "0x" $1 }'; }
# (The linker script always defines the symbols; begin == end means no NVM3.)
NVM_BEGIN=$(sym linker_nvm_begin)
NVM_END=$(sym linker_nvm_end)
if [ -n "$NVM_BEGIN" ] && [ "$((NVM_BEGIN))" -ne "$((NVM_END))" ]; then
    echo "$NAME links NVM3 ($NVM_BEGIN-$NVM_END)," \
         "which would overlap the Z-Wave NVM3 region; not supported yet" >&2
    exit 1
fi

# gbl.py refuses an image that runs past the board's --flash-end, which keeps
# the application below the Z-Wave NVM3 region.
#
# GBL_KEYS names Z-Wave SDK key sets (controller, sample) for a bootloader
# that only takes signed, encrypted GBLs. The first set signs $NAME.gbl; each
# other set gives $NAME-<set>-keys.gbl, to try if the bootloader refuses the
# first. Without GBL_KEYS, $NAME.gbl is unsigned.
ZWAVE_KEYS=$GSDK/protocol/z-wave/platform/SiliconLabs/PAL/BootLoader
GBLS=
first=yes
for set in ${GBL_KEYS:-none}; do
    if [ "$set" = none ]; then
        KEYARGS=
    else
        [ -d "$ZWAVE_KEYS/$set-keys" ] || { echo "GBL_KEYS: no key set $ZWAVE_KEYS/$set-keys" >&2; exit 1; }
        KEYARGS="--encrypt-key $ZWAVE_KEYS/$set-keys/${set}_encrypt.key --sign-key $ZWAVE_KEYS/$set-keys/${set}_sign.key"
    fi
    if [ $first = yes ]; then GBL=$NAME.gbl; first=no; else GBL=$NAME-$set-keys.gbl; fi
    # shellcheck disable=SC2086 # GBL_ARGS and KEYARGS are lists of options
    python3 /src/scripts/gbl.py create $GBL_ARGS $KEYARGS "$WORK/$NAME.bin" "$WORK/$GBL"
    GBLS="$GBLS $WORK/$GBL"
done

# BOOTLOADER names an SDK bootloader sample (Series 2 keeps the bootloader in
# main flash, below the application, so a blank board needs one). Built with
# the board's own components, so its UART is the board's VCOM, and merged
# with the application for the first flash over SWD. The SDK's post-build step
# is skipped: it only adds a CRC that is checked when a
# bootloader is upgraded through a GBL.
if [ -n "$BOOTLOADER" ]; then
    BTL=$WORK/btl
    BTLNAME=$(basename "$BOOTLOADER" .slcp)
    cp -r "$(dirname "$GSDK/$BOOTLOADER")" "$WORK/btlproj"
    slc generate \
        --trust-totality \
        --sdk "$GSDK" \
        --project-file "$WORK/btlproj/$BTLNAME.slcp" \
        --export-destination "$BTL" \
        --with "$WITH" \
        --new-project --copy-proj-sources \
        --toolchain toolchain_gcc \
        --toolchain-locations "gcc:$GCC_DIR" \
        --tool-path "$SLC_PYTHON_PACK" \
        --output-type makefile
    if grep -rl '#warning .*not configured' "$BTL/config"; then
        echo "unconfigured bootloader pins left in the files above" >&2
        exit 1
    fi
    make -C "$BTL" -f "$BTLNAME.Makefile" -j"$(nproc)" POST_BUILD_EXE=true release
    BTLELF=$BTL/build/release/$BTLNAME.out
    arm-none-eabi-objcopy -O binary "$BTLELF" "$WORK/bootloader.bin"
    arm-none-eabi-objcopy -O srec --srec-forceS3 "$BTLELF" "$WORK/bootloader.s37"
    # It must end before the application starts, or the merged image is broken.
    first_addr() { sed -n 's/^S3..\(........\).*/0x\1/p' "$1" | head -1; }
    APPBASE=$(first_addr "$WORK/$NAME.s37")
    BTLBASE=$(first_addr "$WORK/bootloader.s37")
    BTLEND=$((BTLBASE + $(wc -c < "$WORK/bootloader.bin")))
    [ "$((BTLBASE))" -eq "$((0x08000000))" ] && [ "$BTLEND" -le "$((APPBASE))" ] \
        || { printf 'bootloader %s-0x%x does not fit below the application at %s\n' "$BTLBASE" "$BTLEND" "$APPBASE" >&2; exit 1; }
    # S7 ends a file and S0 starts one: keep one of each.
    { grep -v '^S7' "$WORK/bootloader.s37"; grep -v '^S0' "$WORK/$NAME.s37"; } \
        > "$WORK/$NAME-with-bootloader.s37"
    cp "$WORK/bootloader.s37" "$WORK/$NAME-with-bootloader.s37" "$OUT/"
fi

# shellcheck disable=SC2086 # GBLS is a list of files
cp "$ELF" "$WORK/$NAME.bin" "$WORK/$NAME.hex" "$WORK/$NAME.s37" $GBLS "$OUT/"
cp "$(dirname "$ELF")/$NAME.map" "$OUT/" 2>/dev/null || true
# The radio configurator's output, for review (the PHY is calculated at
# generation time from the .radioconf, not shipped by the SDK).
find "$GEN" \( -name 'rail_config.[ch]' -o -name radioconf_generation_log.json \) \
    -exec cp {} "$OUT/" \;
arm-none-eabi-size "$ELF"
