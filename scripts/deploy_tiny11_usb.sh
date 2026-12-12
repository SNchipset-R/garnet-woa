#!/usr/bin/env bash
set -euo pipefail

# Full Tiny11 ARM64 Windows-To-Go USB Drive Deployer for Xiaomi garnet (SM7435)
# Leaves your phone's internal UFS / userdata 100% UNTOUCHED!
#
# Usage (requires root to partition/mount the target USB drive):
#   sudo ./scripts/deploy_tiny11_usb.sh /dev/sdX ["/home/snchipset/Downloads/tiny11a64 r1.iso"]

if [[ $# -lt 1 ]]; then
  echo "Usage: sudo $0 /dev/sdX [/path/to/tiny11a64.iso]" >&2
  echo "WARNING: All data on /dev/sdX will be erased! Double-check with lsblk first." >&2
  exit 1
fi

DEV="$1"
REPO_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
ISO_PATH="${2:-/home/snchipset/Downloads/tiny11a64 r1.iso}"
DRIVERS_DIR="${3:-$REPO_DIR/../garnet-drivers/extracted}"

if [[ $EUID -ne 0 ]]; then
  echo "Please run as root (sudo)." >&2
  exit 1
fi
if [[ ! -b "$DEV" ]]; then
  echo "Error: $DEV is not a block device." >&2
  exit 1
fi
if [[ ! -f "$ISO_PATH" ]]; then
  echo "Error: ISO not found at $ISO_PATH" >&2
  exit 1
fi

echo "Target USB device: $DEV"
lsblk "$DEV"
read -r -p "Type YES to wipe $DEV and deploy Tiny11 ARM64 for garnet: " CONFIRM
[[ "$CONFIRM" == "YES" ]] || { echo "Aborted."; exit 1; }

umount "${DEV}"* 2>/dev/null || true

echo "[1/6] Creating GPT layout (512MB FAT32 ESP + NTFS Windows-To-Go)..."
parted -s "$DEV" mklabel gpt
parted -s "$DEV" mkpart ESP fat32 1MiB 513MiB
parted -s "$DEV" set 1 esp on
parted -s "$DEV" mkpart "Tiny11Garnet" ntfs 513MiB 100%
partprobe "$DEV"
sleep 2

P1="${DEV}1"
P2="${DEV}2"
[[ -b "${DEV}p1" ]] && P1="${DEV}p1" && P2="${DEV}p2"

mkfs.fat -F 32 -n "GARNETESP" "$P1"
mkfs.ntfs -Q -L "Tiny11Garnet" "$P2"

MNT_ESP="$(mktemp -d)"
MNT_WIN="$(mktemp -d)"
TMP_ISO="$(mktemp -d)"
cleanup() {
  umount "$MNT_ESP" 2>/dev/null || true
  umount "$MNT_WIN" 2>/dev/null || true
  rm -rf "$MNT_ESP" "$MNT_WIN" "$TMP_ISO"
}
trap cleanup EXIT

mount "$P1" "$MNT_ESP"
mount -t ntfs-3g "$P2" "$MNT_WIN"

echo "[2/6] Extracting install.esd and EFI files from ISO..."
7z x "$ISO_PATH" -o"$TMP_ISO" efi boot/boot.sdi sources/boot.wim sources/install.esd -y

echo "[3/6] Applying Tiny11 ARM64 OS image (install.esd) to NTFS partition..."
wimlib-imagex apply "$TMP_ISO/sources/install.esd" 1 "$MNT_WIN"

echo "[4/6] Staging garnet Qualcomm ARM64 + Goodix GT9916R drivers into C:\\garnet\\drivers..."
mkdir -p "$MNT_WIN/garnet/drivers"
cp -a "$DRIVERS_DIR/core" "$MNT_WIN/garnet/drivers/"
rm -rf "$MNT_WIN/garnet/drivers/core/qcgpi8280"
cp -a "$DRIVERS_DIR/connectivity" "$MNT_WIN/garnet/drivers/"
if [[ -d "$MNT_WIN/garnet/drivers/core/goodix9916r/goodix9916r" ]]; then
  mv "$MNT_WIN/garnet/drivers/core/goodix9916r/goodix9916r/"* "$MNT_WIN/garnet/drivers/core/goodix9916r/"
  rmdir "$MNT_WIN/garnet/drivers/core/goodix9916r/goodix9916r"
fi

cat > "$MNT_WIN/garnet/install_all_drivers.cmd" <<'EOF'
@echo off
echo Installing all garnet SM7435 core + Goodix GT9916R touch drivers...
pnputil /add-driver C:\garnet\drivers\core\*.inf /subdirs /install
reg add "HKLM\SYSTEM\CurrentControlSet\Enum\ACPI\GTX09916\0\Device Parameters" /v XMax /t REG_DWORD /d 1220 /f >nul 2>&1
reg add "HKLM\SYSTEM\CurrentControlSet\Enum\ACPI\GTX09916\0\Device Parameters" /v YMax /t REG_DWORD /d 2712 /f >nul 2>&1
echo Done! Reboot to activate all drivers.
pause
EOF

echo "[5/6] Copying patched WinPE RAMdisk + EFI bootloader onto ESP ($P1)..."
cp -a "$TMP_ISO/efi" "$TMP_ISO/boot" "$TMP_ISO/sources" "$MNT_ESP/"
rm -f "$MNT_ESP/sources/install.esd"
python3 "$REPO_DIR/scripts/patch_bcd.py" "$MNT_ESP/efi/microsoft/boot/bcd"

echo "[6/6] Syncing filesystem..."
sync
echo ""
echo "================================================================="
echo "  USB drive $DEV is ready!"
echo "  1. Plug into garnet via USB-C OTG (powered hub recommended)."
echo "  2. Run: fastboot boot out/Mu-garnet-safe.img (or Mu-garnet-full.img)"
echo "  3. Boot WinPE -> run: bcdboot D:\\Windows /s S: /f UEFI"
echo "     and D:\\garnet\\install_all_drivers.cmd (or dism /Add-Driver)"
echo "================================================================="
