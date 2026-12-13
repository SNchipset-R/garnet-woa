#!/usr/bin/env bash
# Build PC-to-RAM USB-Push UEFI images for Xiaomi garnet (SM7435):
#   - out/Mu-garnet-usbpush-ft3683.img   (FocalTech FT3683G panel)
#   - out/Mu-garnet-usbpush-gt9916r.img  (Goodix GT9916R / CSOT panel)
#
# Keeps UsbConfigDxe.efi UNPATCHED (USB Device Mode via UsbfnDwc3Dxe),
# embeds RamDiskDxe + GarnetUsbPushLib, and receives garnet-tiny11-winpe.img
# straight from a PC over a normal USB cable into RAM (NO OTG drive needed!).
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
MU_DIR="${1:-$REPO_ROOT/../Mu-Silicium}"
OUT_DIR="$REPO_ROOT/out"
mkdir -p "$OUT_DIR"

UEFI_PY="${UEFI_PYTHON:-$MU_DIR/.venv/bin/python}"
[[ -x "$UEFI_PY" ]] || UEFI_PY="$(command -v python3)"

echo "==> Resetting Mu-Silicium working tree for clean USB-Push build..."
git -C "$MU_DIR" checkout -- .
rm -f "$MU_DIR/Silicon/Silicium/SiliciumPkg/Include/Library/KernelErrataPatcherLib.h"
git -C "$MU_DIR/Mu_Basecore" checkout -- .
git -C "$MU_DIR/Binaries" checkout -- .

echo "==> Applying base G89 KEP/PIL/BT/Platform patches (keeping USB in Device Mode)..."
for p in 0001-kernel-errata-and-pil.patch 0001z-bt-power-on.patch 0002-boot-manager.patch 0003-garnet-platform.patch; do
  git -C "$MU_DIR" apply "$REPO_ROOT/uefi/patches/Mu-Silicium/$p"
done
sed -i 's/STATIC VOID  \*mKepSpmi = NULL;/STATIC VOID  *mKepSpmi __attribute__((unused)) = NULL;/' \
  "$MU_DIR/Silicon/Silicium/SiliciumPkg/Library/KernelErrataPatcherLib/KernelErrataPatcherLib.c"
git -C "$MU_DIR/Binaries" apply "$REPO_ROOT/uefi/patches/Binaries/0001-pil-config.patch"
# NOTE: Deliberately do NOT run patch-usb-host.py so UsbConfigDxe stays in USB Device Mode!

echo "==> Installing GarnetUsbPushLib and wiring RamDiskDxe + BootManager hook..."
LIB_DST="$MU_DIR/Platforms/Xiaomi/garnetPkg/Library/GarnetUsbPushLib"
rm -rf "$LIB_DST"
mkdir -p "$LIB_DST"
cp -f "$REPO_ROOT/uefi/GarnetUsbPush/GarnetUsbPushLib.h" \
      "$REPO_ROOT/uefi/GarnetUsbPush/GarnetUsbPushLib.c" \
      "$REPO_ROOT/uefi/GarnetUsbPush/GarnetUsbPushLib.inf" \
      "$LIB_DST/"

python3 - "$MU_DIR" <<'PY'
import pathlib, sys

mu = pathlib.Path(sys.argv[1])

# 1. Replace Host-only USB DXEs with RamDiskDxe in DXE.inc and APRIORI.inc (frees FVMAIN space)
for rel in ("Platforms/Xiaomi/garnetPkg/Include/DXE.inc",
            "Platforms/Xiaomi/garnetPkg/Include/APRIORI.inc"):
    p = mu / rel
    lines = p.read_text().splitlines()
    out = []
    for line in lines:
        if any(skip in line for skip in (
            "XhciPciEmulationDxe.inf",
            "XhciDxe/XhciDxe.inf",
            "UsbBusDxe/UsbBusDxe.inf",
            "UsbKbDxe/UsbKbDxe.inf",
            "UsbMassStorageDxe/UsbMassStorageDxe.inf",
        )):
            continue
        out.append(line)
        if "FatPkg/EnhancedFatDxe/Fat.inf" in line and "DXE.inc" in rel:
            out.append("  INF MdeModulePkg/Universal/Disk/RamDiskDxe/RamDiskDxe.inf")
    p.write_text("\n".join(out) + "\n")

# 2. Update garnet.dsc: register GarnetUsbPushLib + RamDiskDxe (drop XhciDxe)
dsc = mu / "Platforms/Xiaomi/garnetPkg/garnet.dsc"
text = dsc.read_text()
text = text.replace("  MdeModulePkg/Bus/Pci/XhciDxe/XhciDxe.inf",
                    "  MdeModulePkg/Universal/Disk/RamDiskDxe/RamDiskDxe.inf")
if "GarnetUsbPushLib|" not in text:
    text += (
        "\n[LibraryClasses.common]\n"
        "  GarnetUsbPushLib|Platforms/Xiaomi/garnetPkg/Library/GarnetUsbPushLib/GarnetUsbPushLib.inf\n"
        "  FileExplorerLib|MdeModulePkg/Library/FileExplorerLib/FileExplorerLib.inf\n"
    )
dsc.write_text(text)

# 3. Wire GarnetUsbPushLib into BootManagerLib.inf & BootManager.c
bm_inf = mu / "Silicon/Silicium/SiliciumPkg/Library/BootManagerLib/BootManagerLib.inf"
inf_txt = bm_inf.read_text()
if "GarnetUsbPushLib" not in inf_txt:
    inf_txt = inf_txt.replace("  KernelErrataPatcherLib\n",
                              "  KernelErrataPatcherLib\n  GarnetUsbPushLib\n")
    bm_inf.write_text(inf_txt)

bm_c = mu / "Silicon/Silicium/SiliciumPkg/Library/BootManagerLib/BootManager.c"
c_txt = bm_c.read_text()
if "GarnetUsbPushRun" not in c_txt:
    c_txt = c_txt.replace(
        '#include "BootManager.h"',
        '#include "BootManager.h"\n\nVOID EFIAPI GarnetUsbPushRun (VOID);'
    )
    c_txt = c_txt.replace(
        "  // Execute Secondary After Console\n  DeviceBootManagerAfterConsole ();",
        "  // Execute Secondary After Console\n  DeviceBootManagerAfterConsole ();\n\n  // PC-to-RAM USB Push Loader\n  GarnetUsbPushRun ();"
    )
    bm_c.write_text(c_txt)

print("Wired GarnetUsbPushLib + RamDiskDxe into garnetPkg successfully.")
PY

echo "==> Preparing verified ACPI tables..."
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

DSDT_DIR="$REPO_ROOT/acpi/Platforms/Xiaomi/garnet"
export CLANGPDB_AARCH64_PREFIX=aarch64-linux-gnu-

for variant in ft3683 gt9916r; do
  if [[ "$variant" == "ft3683" ]]; then
    cp "$DSDT_DIR/DSDT_G89_FT3683.aml" "$ACPI_DIR/DSDT.aml"
  else
    cp "$DSDT_DIR/DSDT_G89_GT9916R.aml" "$ACPI_DIR/DSDT.aml"
  fi
  echo "==> Building Mu-garnet-usbpush-${variant}.img..."
  (cd "$MU_DIR" && "$UEFI_PY" build_uefi.py -d garnet -r DEBUG -m 0)
  cp "$MU_DIR/Mu-garnet.img" "$OUT_DIR/Mu-garnet-usbpush-${variant}.img"
done

ls -lh "$OUT_DIR"/Mu-garnet-usbpush-*.img
sha256sum "$OUT_DIR"/Mu-garnet-usbpush-*.img
