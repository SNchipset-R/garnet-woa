#!/bin/sh
# Build minipep.sys (KMDF 1.15, ARM64) using clang-cl + lld-link on Linux.
set -eu
D=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
. "$D/../../tools/kmdf_toolchain/env.sh"

B="$D/build"
mkdir -p "$B"
rm -f "$D/minipep.sys" "$D/minipep-unsigned.sys"

clang-cl --target=aarch64-pc-windows-msvc -m64 /kernel /nologo /c /O2 /Z7 \
  /D_ARM64_ /D_WIN64 /D_M_ARM64=1 \
  /DNT_TARGET_VERSION=0x0A00 /D_WIN32_WINNT=0x0A00 /DWINVER=0x0A00 /D_KERNEL_MODE_ \
  /I"$WDK/Include/10.0.26100.0/km" /I"$WDK/Include/10.0.26100.0/km/crt" \
  /I"$SDK/Include/10.0.26100.0/shared" /I"$WDK/Include/10.0.26100.0/shared" \
  /I"$WDK/Include/10.0.26100.0/um" /I"$WDK/Include/wdf/kmdf/1.15" \
  /Fo"$B/minipep.obj" "$D/minipep.c"

lld-link /nologo /dll /driver /machine:arm64 /subsystem:native /entry:FxDriverEntry \
  /nodefaultlib /debug /pdb:"$B/minipep.pdb" /pdbaltpath:%_PDB% \
  /out:"$B/minipep-unsigned.sys" "$B/minipep.obj" \
  "$WDK/Lib/10.0.26100.0/km/ARM64/ntoskrnl.lib" \
  "$WDK/Lib/10.0.26100.0/km/ARM64/hal.lib" \
  "$WDK/Lib/10.0.26100.0/km/ARM64/bufferoverflowfastfailk.lib" \
  "$WDK/Lib/wdf/kmdf/ARM64/1.15/wdfldr.lib" \
  "$WDK/Lib/wdf/kmdf/ARM64/1.15/wdfdriverentry.lib"

sh "$SIGN_PE" "$B/minipep-unsigned.sys" "$D/minipep.sys" "Garnet MiniPEP Driver"
