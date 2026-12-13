#!/bin/sh
# Build Ft3683Touch.sys (KMDF 1.15, ARM64) using clang-cl + llvm-rc + lld-link.
# Default = release (/O2, diagnostics compiled out) -> ./Ft3683Touch.sys.
# FT_DIAG=1 ./build.sh = diag (/Od) -> build/diag/Ft3683Touch.sys.
set -eu
D=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
. "$D/../../tools/kmdf_toolchain/env.sh"

FT_DIAG=${FT_DIAG:-0}
if [ "$FT_DIAG" = 1 ]; then
  OPT=/Od; B=$D/build/diag/obj; OUT=$D/build/diag
else
  FT_DIAG=0; OPT=/O2; B=$D/build/release/obj; OUT=$D
fi
mkdir -p "$B" "$OUT"
rm -f "$OUT/Ft3683Touch.sys" "$OUT/Ft3683Touch-unsigned.sys"

VERSION=$(sed -n 's/^#define FT_DRIVER_VERSION_STR "\([^"]*\)"$/\1/p' \
  "$D/include/ftversion.h")
[ -n "$VERSION" ]
if [ "$FT_DIAG" = 1 ]; then
  DIAG_VERSION="1.0.16.1"
  grep -q "FT_DRIVER_VERSION_DIAG_STR" "$D/include/ftversion.h"
  sed "s|\(DriverVer[[:space:]]*=[[:space:]]*[0-9/]*,\)$VERSION|\1$DIAG_VERSION|" \
    "$D/src/Ft3683Touch.inf" > "$OUT/Ft3683Touch.inf"
else
  grep -Eq "^DriverVer[[:space:]]*=[[:space:]]*[0-9/]+,$VERSION$" \
    "$D/src/Ft3683Touch.inf"
fi

INCLUDES="/I$D/include /I$D/include/chip /I$D/include/touch_power \
  /I$WDK/Include/10.0.26100.0/km /I$WDK/Include/10.0.26100.0/km/crt \
  /I$SDK/Include/10.0.26100.0/shared /I$WDK/Include/10.0.26100.0/shared \
  /I$WDK/Include/10.0.26100.0/um /I$WDK/Include/wdf/kmdf/1.15"

SOURCES="src/device.c src/driver.c src/hid.c src/idle.c src/init.c src/power.c \
  src/queue.c src/resolutions.c src/report.c src/spb.c \
  src/breadcrumbs.c src/chip/ftinternal.c src/touch_power/touch_power.c"

OBJS=""
for f in $SOURCES; do
  base=$(basename "$f" .c)
  obj="$B/$base.obj"
  clang-cl --target=aarch64-pc-windows-msvc -m64 /kernel /nologo /c $OPT /Z7 \
    -Wno-error=incompatible-pointer-types -Wno-error=int-conversion \
    /DFT_DIAG=$FT_DIAG /D_ARM64_ /D_WIN64 /D_M_ARM64=1 /DNT_TARGET_VERSION=0x0A00 \
    /DNTDDI_VERSION=0x0A000004 \
    /D_WIN32_WINNT=0x0A00 /DWINVER=0x0A00 /D_KERNEL_MODE_ /DDRIVER \
    $INCLUDES /Fo"$obj" "$D/$f"
  OBJS="$OBJS $obj"
done

llvm-rc /nologo /I"$D/include" /I"$WDK/Include/10.0.26100.0/shared" \
  /fo "$B/Resource.res" "$D/src/Resource.rc"

lld-link /nologo /dll /driver /machine:arm64 /subsystem:native /entry:FxDriverEntry \
  /nodefaultlib /debug /pdb:"$B/Ft3683Touch.pdb" /pdbaltpath:%_PDB% \
  /out:"$B/Ft3683Touch-unsigned.sys" $OBJS \
  "$B/Resource.res" \
  "$WDK/Lib/10.0.26100.0/km/ARM64/ntoskrnl.lib" \
  "$WDK/Lib/10.0.26100.0/km/ARM64/hal.lib" \
  "$WDK/Lib/10.0.26100.0/km/ARM64/bufferoverflowfastfailk.lib" \
  "$WDK/Lib/10.0.26100.0/km/ARM64/hidclass.lib" \
  "$WDK/Lib/wdf/kmdf/ARM64/1.15/wdfldr.lib" \
  "$WDK/Lib/wdf/kmdf/ARM64/1.15/wdfdriverentry.lib"

sh "$SIGN_PE" "$B/Ft3683Touch-unsigned.sys" "$OUT/Ft3683Touch.sys" "Garnet FT3683G SPI Touch Driver"
