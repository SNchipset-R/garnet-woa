#!/bin/sh
# Build GarnetDisp.sys (WDDM 1.2 KMDOD, ARM64) using clang-cl + lld-link.
set -eu
D=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
. "$D/../../tools/kmdf_toolchain/env.sh"

B="$D/build"
mkdir -p "$B"
rm -f "$D/GarnetDisp.sys"

clang-cl --target=aarch64-pc-windows-msvc -m64 /kernel /nologo /c /O2 /Z7 \
  /D_ARM64_ /D_WIN64 /D_M_ARM64=1 \
  /DNT_TARGET_VERSION=0x0A00 /D_WIN32_WINNT=0x0A00 /DWINVER=0x0A00 \
  /DNTDDI_VERSION=0x0A00000C /D_KERNEL_MODE_ \
  -imsvc"$WDK/Include/10.0.26100.0/km" \
  -imsvc"$WDK/Include/10.0.26100.0/km/crt" \
  -imsvc"$SDK/Include/10.0.26100.0/shared" \
  -imsvc"$WDK/Include/10.0.26100.0/shared" \
  -imsvc"$WDK/Include/10.0.26100.0/um" \
  /Fo"$B/garnet_disp.obj" "$D/garnet_disp.c"

lld-link /nologo /dll /driver /machine:arm64 /subsystem:native /entry:DriverEntry \
  /nodefaultlib /debug /pdb:"$B/GarnetDisp.pdb" /pdbaltpath:%_PDB% \
  /out:"$B/GarnetDisp-unsigned.sys" "$B/garnet_disp.obj" \
  "$WDK/Lib/10.0.26100.0/km/ARM64/displib.lib" \
  "$WDK/Lib/10.0.26100.0/km/ARM64/ntoskrnl.lib" \
  "$WDK/Lib/10.0.26100.0/km/ARM64/hal.lib" \
  "$WDK/Lib/10.0.26100.0/km/ARM64/libcntpr.lib" \
  "$WDK/Lib/10.0.26100.0/km/ARM64/bufferoverflowfastfailk.lib"

sh "$SIGN_PE" "$B/GarnetDisp-unsigned.sys" "$D/GarnetDisp.sys" "Garnet WDDM KMDOD Display Driver"
