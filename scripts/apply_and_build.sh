#!/usr/bin/env bash
set -euo pipefail

REPO_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PROFILE="${1:-both}"
MU_DIR="${2:-$REPO_DIR/../Mu-Silicium}"
OUT_DIR="$REPO_DIR/out"

if [[ ! -d "$MU_DIR" ]]; then
  echo "Error: Mu-Silicium directory not found at: $MU_DIR" >&2
  echo "Usage: $0 [safe|full|both] [/path/to/Mu-Silicium]" >&2
  exit 1
fi

mkdir -p "$OUT_DIR"

echo "[1/4] Compiling Netrani (SM7435) & garnet ACPI tables with iasl..."
(
  cd "$REPO_DIR/acpi/Silicon/Qualcomm/Netrani"
  iasl APIC.dsl
  iasl GTDT.dsl
  iasl -f FACP.dsl
  iasl PPTT.dsl
  iasl DBG2.dsl
)
(
  cd "$REPO_DIR/acpi/Platforms/Xiaomi/garnet"
  iasl -p DSDT_Safe DSDT_Safe.asl
  iasl -p DSDT_Full DSDT_Full.asl
)

echo "[2/4] Ensuring garnetPkg ACPI patch is applied..."
if git -C "$MU_DIR" apply --check "$REPO_DIR/patches/garnetPkg-enable-acpi.patch" 2>/dev/null; then
  git -C "$MU_DIR" apply "$REPO_DIR/patches/garnetPkg-enable-acpi.patch"
else
  echo "Patch already applied (or garnetPkg already modified), continuing..."
fi

build_profile() {
  local prof="$1"
  local src_aml=""
  if [[ "$prof" == "safe" ]]; then
    src_aml="$REPO_DIR/acpi/Platforms/Xiaomi/garnet/DSDT_Safe.aml"
    cp -f "$REPO_DIR/acpi/Platforms/Xiaomi/garnet/DSDT_Safe.asl" "$REPO_DIR/acpi/Platforms/Xiaomi/garnet/DSDT.asl"
  else
    src_aml="$REPO_DIR/acpi/Platforms/Xiaomi/garnet/DSDT_Full.aml"
    cp -f "$REPO_DIR/acpi/Platforms/Xiaomi/garnet/DSDT_Full.asl" "$REPO_DIR/acpi/Platforms/Xiaomi/garnet/DSDT.asl"
  fi
  cp -f "$src_aml" "$REPO_DIR/acpi/Platforms/Xiaomi/garnet/DSDT.aml"

  echo "[3/4] Syncing ($prof) ACPI tables into $MU_DIR/Silicium-ACPI..."
  mkdir -p "$MU_DIR/Silicium-ACPI/Silicon/Qualcomm/Netrani" \
           "$MU_DIR/Silicium-ACPI/Platforms/Xiaomi/garnet"
  cp -f "$REPO_DIR/acpi/Silicon/Qualcomm/Netrani/"*.{dsl,aml} \
        "$MU_DIR/Silicium-ACPI/Silicon/Qualcomm/Netrani/"
  cp -f "$REPO_DIR/acpi/Platforms/Xiaomi/garnet/AcpiTables.inf" \
        "$REPO_DIR/acpi/Platforms/Xiaomi/garnet/DSDT.asl" \
        "$REPO_DIR/acpi/Platforms/Xiaomi/garnet/DSDT.aml" \
        "$MU_DIR/Silicium-ACPI/Platforms/Xiaomi/garnet/"

  echo "[4/4] Building Mu-garnet-$prof.img..."
  (
    cd "$MU_DIR"
    mkdir -p Build
    if [[ -x "$MU_DIR/.venv/bin/python3" ]]; then
      "$MU_DIR/.venv/bin/python3" build_uefi.py -d garnet
    else
      python3 build_uefi.py -d garnet
    fi
  )
  cp -f "$MU_DIR/Mu-garnet.img" "$OUT_DIR/Mu-garnet-$prof.img"
  echo "  -> Built: $OUT_DIR/Mu-garnet-$prof.img"
}

case "$PROFILE" in
  safe) build_profile safe ;;
  full) build_profile full ;;
  both)
    build_profile safe
    build_profile full
    ;;
  *)
    echo "Unknown profile: $PROFILE (expected: safe, full, or both)" >&2
    exit 1
    ;;
esac

ls -lh "$OUT_DIR"/Mu-garnet-*.img
