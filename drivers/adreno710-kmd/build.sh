#!/bin/sh
# Build Adreno710.sys (Full WDDM KMD, ARM64) using clang-cl + lld-link.
set -eu
D=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
. "$D/../../tools/kmdf_toolchain/env.sh"

B="$D/build"
mkdir -p "$B"
rm -f "$D/Adreno710.sys"

CFLAGS="--target=aarch64-pc-windows-msvc -m64 /kernel /nologo /c /O2 /Z7 \
  /D_ARM64_ /D_WIN64 /D_M_ARM64=1 \
  /DNT_TARGET_VERSION=0x0A00 /D_WIN32_WINNT=0x0A00 /DWINVER=0x0A00 \
  /DNTDDI_VERSION=0x0A00000C /D_KERNEL_MODE_ \
  -imsvc$WDK/Include/10.0.26100.0/km \
  -imsvc$WDK/Include/10.0.26100.0/km/crt \
  -imsvc$SDK/Include/10.0.26100.0/shared \
  -imsvc$WDK/Include/10.0.26100.0/shared \
  -imsvc$WDK/Include/10.0.26100.0/um"

clang-cl $CFLAGS /Fo"$B/a710_cmddb.obj" "$D/a710_cmddb.c"
clang-cl $CFLAGS /Fo"$B/a710_gmu.obj"   "$D/a710_gmu.c"
clang-cl $CFLAGS /Fo"$B/a710_disp.obj"  "$D/a710_disp.c"
clang-cl $CFLAGS /Fo"$B/a710_ddi.obj"   "$D/a710_ddi.c"

lld-link /nologo /dll /driver /machine:arm64 /subsystem:native /entry:DriverEntry \
  /nodefaultlib /debug /pdb:"$B/Adreno710.pdb" /pdbaltpath:%_PDB% \
  /out:"$B/Adreno710-unsigned.sys" \
  "$B/a710_cmddb.obj" "$B/a710_gmu.obj" "$B/a710_disp.obj" "$B/a710_ddi.obj" \
  "$WDK/Lib/10.0.26100.0/km/ARM64/displib.lib" \
  "$WDK/Lib/10.0.26100.0/km/ARM64/ntoskrnl.lib" \
  "$WDK/Lib/10.0.26100.0/km/ARM64/hal.lib" \
  "$WDK/Lib/10.0.26100.0/km/ARM64/libcntpr.lib" \
  "$WDK/Lib/10.0.26100.0/km/ARM64/bufferoverflowfastfailk.lib"

sh "$SIGN_PE" "$B/Adreno710-unsigned.sys" "$D/Adreno710.sys" "Qualcomm Adreno 710 Open WDDM KMD"
