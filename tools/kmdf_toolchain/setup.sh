#!/bin/sh
# Download and prepare the Microsoft WDK ARM64 + Windows SDK CPP (10.0.26100.1)
# NuGet packages for cross-compiling ARM64 Windows kernel drivers on Linux
# with clang-cl + lld-link + llvm-rc.
set -eu

D=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
OUT="${KMDF_TOOLCHAIN:-$D}"
mkdir -p "$OUT"
cd "$OUT"

WDK_URL="https://api.nuget.org/v3-flatcontainer/microsoft.windows.wdk.arm64/10.0.26100.1/microsoft.windows.wdk.arm64.10.0.26100.1.nupkg"
WDK_SHA="221f5fbd021623f7eb6926aadce07bfeda186c3c6293f6c901d9143e3f662a0c"
SDK_URL="https://api.nuget.org/v3-flatcontainer/microsoft.windows.sdk.cpp/10.0.26100.1/microsoft.windows.sdk.cpp.10.0.26100.1.nupkg"
SDK_SHA="b4730a467a8f29145fc0136b2b3f626767e985f6aa6e32f1352953c38d6ff5d2"

if [ ! -d "$OUT/wdk/c/Include/10.0.26100.0/km" ]; then
  echo "==> Downloading WDK ARM64 10.0.26100.1 ..."
  curl -fL --retry 3 -o wdk.nupkg "$WDK_URL"
  echo "$WDK_SHA  wdk.nupkg" | sha256sum -c -
  mkdir -p wdk
  unzip -q -o wdk.nupkg 'c/Include/*' 'c/Lib/*' -d wdk
  rm -f wdk.nupkg
fi

if [ ! -d "$OUT/sdk/c/Include/10.0.26100.0/shared" ]; then
  echo "==> Downloading Windows SDK CPP 10.0.26100.1 ..."
  curl -fL --retry 3 -o sdk.nupkg "$SDK_URL"
  echo "$SDK_SHA  sdk.nupkg" | sha256sum -c -
  mkdir -p sdk
  unzip -q -o sdk.nupkg 'c/Include/10.0.26100.0/shared/*' 'c/Include/10.0.26100.0/um/*' -d sdk
  rm -f sdk.nupkg
fi

echo "==> Applying Linux case-sensitivity & clang-cl compatibility fixes..."
python3 - "$OUT/wdk/c/Include/10.0.26100.0/km/wdm.h" <<'PY'
import pathlib, sys
p = pathlib.Path(sys.argv[1])
data = p.read_text(encoding="latin-1")
if "&##_variable" in data:
    p.write_text(data.replace("&##_variable", "& _variable"), encoding="latin-1")
    print("Patched wdm.h (&##_variable -> & _variable)")
PY

ln -sf wdfqueryinterface.h "$OUT/wdk/c/Include/wdf/kmdf/1.15/WdfQueryInterface.h"
ln -sf wdfwmi.h            "$OUT/wdk/c/Include/wdf/kmdf/1.15/WdfWMI.h"
ln -sf wdfdmaenabler.h     "$OUT/wdk/c/Include/wdf/kmdf/1.15/wdfDmaEnabler.h"
ln -sf wdfdmatransaction.h "$OUT/wdk/c/Include/wdf/kmdf/1.15/wdfDmaTransaction.h"
ln -sf wdfcommonbuffer.h   "$OUT/wdk/c/Include/wdf/kmdf/1.15/wdfCommonBuffer.h"
ln -sf driverspecs.h       "$OUT/sdk/c/Include/10.0.26100.0/shared/DriverSpecs.h"

echo "==> Toolchain ready at $OUT"
