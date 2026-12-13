#!/bin/sh
# Build Gt9916rTouch.sys (KMDF 1.15, ARM64) using clang-cl + lld-link on Linux.
set -eu
D=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
. "$D/../../tools/kmdf_toolchain/env.sh"

B="$D/build"
mkdir -p "$B"
rm -f "$D/Gt9916rTouch.sys"

CFLAGS="--target=aarch64-pc-windows-msvc -m64 /kernel /nologo /c /O2 /Z7 \
  /D_ARM64_ /D_WIN64 /D_M_ARM64=1 /DNT_TARGET_VERSION=0x0A00 \
  /DNTDDI_VERSION=0x0A000004 /D_WIN32_WINNT=0x0A00 /DWINVER=0x0A00 \
  /D_KERNEL_MODE_ /DDRIVER \
  -imsvc$WDK/Include/10.0.26100.0/km \
  -imsvc$WDK/Include/10.0.26100.0/km/crt \
  -imsvc$SDK/Include/10.0.26100.0/shared \
  -imsvc$WDK/Include/10.0.26100.0/shared \
  -imsvc$WDK/Include/10.0.26100.0/um \
  -imsvc$WDK/Include/wdf/kmdf/1.15"

clang-cl $CFLAGS /Fo"$B/gt9916r_spb.obj"    "$D/gt9916r_spb.c"
clang-cl $CFLAGS /Fo"$B/gt9916r_driver.obj" "$D/gt9916r_driver.c"

lld-link /nologo /dll /driver /machine:arm64 /subsystem:native /entry:FxDriverEntry \
  /nodefaultlib /debug /pdb:"$B/Gt9916rTouch.pdb" /pdbaltpath:%_PDB% \
  /out:"$B/Gt9916rTouch-unsigned.sys" \
  "$B/gt9916r_spb.obj" "$B/gt9916r_driver.obj" \
  "$WDK/Lib/10.0.26100.0/km/ARM64/ntoskrnl.lib" \
  "$WDK/Lib/10.0.26100.0/km/ARM64/hal.lib" \
  "$WDK/Lib/10.0.26100.0/km/ARM64/bufferoverflowfastfailk.lib" \
  "$WDK/Lib/10.0.26100.0/km/ARM64/hidclass.lib" \
  "$WDK/Lib/wdf/kmdf/ARM64/1.15/wdfldr.lib" \
  "$WDK/Lib/wdf/kmdf/ARM64/1.15/wdfdriverentry.lib"

sh "$SIGN_PE" "$B/Gt9916rTouch-unsigned.sys" "$D/Gt9916rTouch.sys" "Garnet Goodix GT9916R SPI Touch Driver"
