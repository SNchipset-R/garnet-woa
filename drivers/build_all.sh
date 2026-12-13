#!/bin/sh
# Build all open-source ARM64 Windows kernel drivers in garnet-woa.
set -eu
D=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)

echo "==> Building all garnet-woa ARM64 kernel drivers..."
for drv in minipep ft3683touch gt9916rtouch garnet-disp adreno710-kmd garnet-gpuccprobe garnet-cmddbprobe garnet-amssstats; do
  echo "  [BUILD] $drv"
  sh "$D/$drv/build.sh"
done
echo "==> All 8 ARM64 drivers built cleanly."
