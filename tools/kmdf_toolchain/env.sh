#!/bin/sh
# Shared KMDF/WDK ARM64 cross-toolchain locator for garnet-woa drivers.
# Sourced by driver build.sh scripts (expects $D to be the driver directory).
_REPO_ROOT=$(CDPATH= cd -- "$D/../.." && pwd)
_TC_DIR="$_REPO_ROOT/tools/kmdf_toolchain"

if [ -n "${KMDF_TOOLCHAIN:-}" ] && [ -d "$KMDF_TOOLCHAIN/wdk/c" ]; then
  T="$KMDF_TOOLCHAIN"
elif [ -d "$_TC_DIR/wdk/c" ]; then
  T="$_TC_DIR"
elif [ -d "$_REPO_ROOT/../kmdf-toolchain/wdk/c" ]; then
  T=$(CDPATH= cd -- "$_REPO_ROOT/../kmdf-toolchain" && pwd)
else
  echo "ERROR: WDK/SDK KMDF toolchain not found." >&2
  echo "Run: $_TC_DIR/setup.sh   or set KMDF_TOOLCHAIN=/path/to/kmdf-toolchain" >&2
  exit 1
fi

WDK="$T/wdk/c"
SDK="$T/sdk/c"
SIGN_PE="$_TC_DIR/sign_pe.sh"
