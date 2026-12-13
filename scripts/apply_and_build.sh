#!/usr/bin/env bash
# Reproducibly apply G89 USB Host + BT/Wi-Fi/PIL + Dual-Touch + GPU0 ACPI
# patches onto a Project-Silicium Mu-Silicium tree and build bootable RAM
# UEFI images for Xiaomi Redmi Note 13 Pro 5G / POCO X6 5G (garnet, SM7435).
#
# Usage:
#   ./scripts/apply_and_build.sh /path/to/Mu-Silicium [g89-ft3683|g89-gt9916r|safe|all]
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
MU_DIR="${1:-$REPO_ROOT/../Mu-Silicium}"
PROFILE="${2:-all}"
OUT_DIR="$REPO_ROOT/out"
mkdir -p "$OUT_DIR"

if [[ ! -d "$MU_DIR/Platforms/Xiaomi/garnetPkg" ]]; then
  echo "ERROR: Mu-Silicium checkout not found at $MU_DIR" >&2
  exit 1
fi

UEFI_PY="${UEFI_PYTHON:-$MU_DIR/.venv/bin/python}"
if [[ ! -x "$UEFI_PY" ]]; then
  UEFI_PY="$(command -v python3)"
fi

echo "==> Resetting Mu-Silicium tracked files before applying G89 patchset..."
git -C "$MU_DIR" checkout -- .
git -C "$MU_DIR/Mu_Basecore" checkout -- .
git -C "$MU_DIR/Binaries" checkout -- .

echo "==> Applying Mu-Silicium G89 patches (KEP, PIL, BT, BootManager, Platform)..."
for p in 0001-kernel-errata-and-pil.patch 0001z-bt-power-on.patch 0002-boot-manager.patch 0003-garnet-platform.patch 0004-clang23-unused-global.patch; do
  git -C "$MU_DIR" apply "$REPO_ROOT/uefi/patches/Mu-Silicium/$p"
done

echo "==> Applying Mu_Basecore G89 open-source xHCI USB host patches..."
for p in 0005-xhci-mu.patch 0006-usb-ok-line.patch; do
  git -C "$MU_DIR/Mu_Basecore" apply "$REPO_ROOT/uefi/patches/Mu_Basecore/$p"
done

echo "==> Applying Binaries PIL config & USB Host binary edits..."
git -C "$MU_DIR/Binaries" apply "$REPO_ROOT/uefi/patches/Binaries/0001-pil-config.patch"
python3 "$REPO_ROOT/uefi/patch-usb-host.py" "$MU_DIR/Binaries/garnet/QcomPkg/Drivers/UsbConfigDxe/UsbConfigDxe.efi"
python3 "$REPO_ROOT/uefi/patch-usb-host.py" "$MU_DIR/Binaries/garnet/QcomPkg/Drivers/XhciPciEmulationDxe/XhciPciEmulationDxe.efi" "$REPO_ROOT/uefi/xhci-emul.json"

ACPI_DIR="$MU_DIR/Silicium-ACPI/Platforms/Xiaomi/garnet"
mkdir -p "$ACPI_DIR"
cp "$REPO_ROOT/uefi/acpi/GTDT.dsl" "$REPO_ROOT/uefi/acpi/PPTT.dsl" "$ACPI_DIR/"
(cd "$ACPI_DIR" && iasl GTDT.dsl && iasl PPTT.dsl)
python3 "$REPO_ROOT/uefi/acpi/prepare-tables.py" "$MU_DIR/Silicium-ACPI" "$ACPI_DIR"

cat > "$ACPI_DIR/AcpiTables.inf" <<'EOF'
[Defines]
  INF_VERSION                    = 0x00010005
  BASE_NAME                      = AcpiTables
  FILE_GUID                      = 7E374E25-8E01-4FEE-87F2-390C23C606CD
  MODULE_TYPE                    = USER_DEFINED
  VERSION_STRING                 = 1.0

[Binaries]
  ASL|DSDT.aml
  ASL|APIC.aml
  ASL|FACP.aml
  ASL|GTDT.aml
  ASL|PPTT.aml
EOF

build_variant() {
  local name="$1"
  local dsdt_aml="$2"
  echo "==> Building Mu-garnet-${name}.img..."
  cp "$dsdt_aml" "$ACPI_DIR/DSDT.aml"
  (
    cd "$MU_DIR"
    export CLANGPDB_AARCH64_PREFIX=aarch64-linux-gnu-
    "$UEFI_PY" build_uefi.py -d garnet -r DEBUG -m 0
  )
  cp "$MU_DIR/Mu-garnet.img" "$OUT_DIR/Mu-garnet-${name}.img"
  echo "  OK: $OUT_DIR/Mu-garnet-${name}.img"
}

DSDT_DIR="$REPO_ROOT/acpi/Platforms/Xiaomi/garnet"
case "$PROFILE" in
  g89-ft3683) build_variant g89-ft3683 "$DSDT_DIR/DSDT_G89_FT3683.aml" ;;
  g89-gt9916r) build_variant g89-gt9916r "$DSDT_DIR/DSDT_G89_GT9916R.aml" ;;
  safe) build_variant safe "$DSDT_DIR/DSDT_Safe.aml" ;;
  all)
    build_variant g89-ft3683  "$DSDT_DIR/DSDT_G89_FT3683.aml"
    build_variant g89-gt9916r "$DSDT_DIR/DSDT_G89_GT9916R.aml"
    build_variant safe        "$DSDT_DIR/DSDT_Safe.aml"
    ;;
  *) echo "Unknown profile: $PROFILE" >&2; exit 2 ;;
esac

ls -lh "$OUT_DIR"/Mu-garnet-*.img
