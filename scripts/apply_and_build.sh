#!/usr/bin/env bash
set -euo pipefail

REPO_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
MU_DIR="${1:-$REPO_DIR/../Mu-Silicium}"

if [[ ! -d "$MU_DIR" ]]; then
  echo "Error: Mu-Silicium directory not found at: $MU_DIR" >&2
  echo "Usage: $0 [/path/to/Mu-Silicium]" >&2
  exit 1
fi

echo "[1/4] Compiling Netrani & garnet ACPI tables with iasl..."
(
  cd "$REPO_DIR/acpi/Silicon/Qualcomm/Netrani"
  iasl APIC.dsl
  iasl GTDT.dsl
  iasl -f FACP.dsl
)
(
  cd "$REPO_DIR/acpi/Platforms/Xiaomi/garnet"
  iasl DSDT.asl
)

echo "[2/4] Syncing ACPI tables into $MU_DIR/Silicium-ACPI..."
mkdir -p "$MU_DIR/Silicium-ACPI/Silicon/Qualcomm/Netrani" \
         "$MU_DIR/Silicium-ACPI/Platforms/Xiaomi/garnet"
cp -f "$REPO_DIR/acpi/Silicon/Qualcomm/Netrani/"*.{dsl,aml} \
      "$MU_DIR/Silicium-ACPI/Silicon/Qualcomm/Netrani/"
cp -f "$REPO_DIR/acpi/Platforms/Xiaomi/garnet/"* \
      "$MU_DIR/Silicium-ACPI/Platforms/Xiaomi/garnet/"

echo "[3/4] Ensuring garnetPkg ACPI patch is applied..."
if git -C "$MU_DIR" apply --check "$REPO_DIR/patches/garnetPkg-enable-acpi.patch" 2>/dev/null; then
  git -C "$MU_DIR" apply "$REPO_DIR/patches/garnetPkg-enable-acpi.patch"
else
  echo "Patch already applied (or garnetPkg already modified), continuing..."
fi

echo "[4/4] Building Mu-garnet.img..."
cd "$MU_DIR"
mkdir -p Build
if [[ -x "$MU_DIR/.venv/bin/python3" ]]; then
  "$MU_DIR/.venv/bin/python3" build_uefi.py -d garnet
else
  python3 build_uefi.py -d garnet
fi

echo "Done! Output image: $MU_DIR/Mu-garnet.img"
