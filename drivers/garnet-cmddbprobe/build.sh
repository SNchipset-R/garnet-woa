#!/bin/sh
set -eu
D=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
. "$D/../../tools/kmdf_toolchain/env.sh"
O=${1:-$D}
mkdir -p "$O"
clang-cl --target=aarch64-pc-windows-msvc -m64 /kernel /nologo /c /O2 \
  /D_ARM64_ /D_WIN64 /D_M_ARM64=1 /DNT_TARGET_VERSION=0x0A00 /D_WIN32_WINNT=0x0A00 /DWINVER=0x0A00 /D_KERNEL_MODE_ \
  /I"$WDK/Include/10.0.26100.0/km" /I"$WDK/Include/10.0.26100.0/km/crt" \
  /I"$SDK/Include/10.0.26100.0/shared" /I"$WDK/Include/10.0.26100.0/shared" /I"$WDK/Include/10.0.26100.0/um" \
  /Fo"$O/cmddbprobe.obj" "$D/cmddbprobe.c"
lld-link /nologo /dll /driver /machine:arm64 /subsystem:native /entry:DriverEntry /nodefaultlib \
  /out:"$O/cmddbprobe-unsigned.sys" "$O/cmddbprobe.obj" "$WDK/Lib/10.0.26100.0/km/ARM64/ntoskrnl.lib" \
  "$WDK/Lib/10.0.26100.0/km/ARM64/bufferoverflowfastfailk.lib"
sh "$SIGN_PE" "$O/cmddbprobe-unsigned.sys" "$O/cmddbprobe.sys" "Garnet CMD-DB Probe Driver"
rm -f "$O/cmddbprobe-unsigned.sys" "$O/cmddbprobe.obj"
