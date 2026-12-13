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
SCARPY_KIT="${3:-$REPO_DIR/../garnet-drivers/scarpy-kit}"
NEEDS_FW_KIT="${4:-$REPO_DIR/../garnet-drivers/scarpy-kit-needs-fw}"
TEST_CER="${SIGN_CER_DER:-$REPO_DIR/../kmdf-toolchain/test-cert/garnet-test.cer}"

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
read -r -p "Type YES to wipe $DEV and deploy Tiny11 ARM64 (G89 Suite) for garnet: " CONFIRM
[[ "$CONFIRM" == "YES" ]] || { echo "Aborted."; exit 1; }

umount "${DEV}"* 2>/dev/null || true

echo "[1/6] Creating GPT layout (1 GiB FAT32 ESP + NTFS Windows-To-Go)..."
parted -s "$DEV" mklabel gpt
parted -s "$DEV" mkpart ESP fat32 1MiB 1025MiB
parted -s "$DEV" set 1 esp on
parted -s "$DEV" mkpart "Tiny11Garnet" ntfs 1025MiB 100%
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
  umount "$TMP_ISO" 2>/dev/null || true
  rm -rf "$MNT_ESP" "$MNT_WIN" "$TMP_ISO"
}
trap cleanup EXIT

mount "$P1" "$MNT_ESP"
mount -t ntfs-3g "$P2" "$MNT_WIN"

echo "[2/6] Loop-mounting Tiny11 ISO directly (instant, zero /tmp copy)..."
mount -o loop,ro "$ISO_PATH" "$TMP_ISO"

echo "[3/6] Applying Tiny11 ARM64 OS image (install.esd) to NTFS partition..."
wimlib-imagex apply "$TMP_ISO/sources/install.esd" 1 "$MNT_WIN"

echo "[4/6] Staging full garnet ARM64 driver suite (Touch x2, GPU R2+R4, MiniPEP, Qualcomm Kit)..."
mkdir -p \
  "$MNT_WIN/garnet/drivers/core/minipep" \
  "$MNT_WIN/garnet/drivers/touch/ft3683touch" \
  "$MNT_WIN/garnet/drivers/touch/gt9916rtouch" \
  "$MNT_WIN/garnet/drivers/gpu-r2/garnet-disp" \
  "$MNT_WIN/garnet/drivers/opt-gpu-r4/adreno710" \
  "$MNT_WIN/garnet/drivers/needs-android-fw" \
  "$MNT_WIN/garnet/probes" \
  "$MNT_WIN/garnet/certs"

if [[ -d "$SCARPY_KIT" ]]; then
  for pkg in "$SCARPY_KIT"/*; do
    [[ -d "$pkg" && "$(basename "$pkg")" != "amssstats" ]] && cp -a "$pkg" "$MNT_WIN/garnet/drivers/core/"
  done
fi
[[ -d "$NEEDS_FW_KIT" ]] && cp -a "$NEEDS_FW_KIT/." "$MNT_WIN/garnet/drivers/needs-android-fw/"
[[ -f "$TEST_CER" ]] && cp -f "$TEST_CER" "$MNT_WIN/garnet/certs/garnet-test.cer"

cp -f "$REPO_DIR/drivers/minipep/minipep.sys" "$REPO_DIR/drivers/minipep/minipep.inf" "$MNT_WIN/garnet/drivers/core/minipep/"
cp -f "$REPO_DIR/drivers/ft3683touch/Ft3683Touch.sys" "$REPO_DIR/drivers/ft3683touch/src/Ft3683Touch.inf" "$MNT_WIN/garnet/drivers/touch/ft3683touch/"
cp -f "$REPO_DIR/drivers/gt9916rtouch/Gt9916rTouch.sys" "$REPO_DIR/drivers/gt9916rtouch/Gt9916rTouch.inf" "$MNT_WIN/garnet/drivers/touch/gt9916rtouch/"
cp -f "$REPO_DIR/drivers/garnet-disp/GarnetDisp.sys" "$REPO_DIR/drivers/garnet-disp/GarnetDisp.inf" "$MNT_WIN/garnet/drivers/gpu-r2/garnet-disp/"
cp -f "$REPO_DIR/drivers/adreno710-kmd/Adreno710.sys" "$REPO_DIR/drivers/adreno710-kmd/Adreno710.inf" "$MNT_WIN/garnet/drivers/opt-gpu-r4/adreno710/"
cp -f "$REPO_DIR/drivers/garnet-gpuccprobe/gpuccprobe.sys" "$REPO_DIR/drivers/garnet-cmddbprobe/cmddbprobe.sys" "$REPO_DIR/drivers/garnet-amssstats/amssstats.sys" "$MNT_WIN/garnet/probes/"

cat > "$MNT_WIN/garnet/install_all_drivers.cmd" <<'EOF'
@echo off
echo [1/4] Importing garnet-woa test-signing certificate...
if exist C:\garnet\certs\garnet-test.cer (
  certutil -addstore -f Root C:\garnet\certs\garnet-test.cer
  certutil -addstore -f TrustedPublisher C:\garnet\certs\garnet-test.cer
)
echo [2/4] Installing MiniPEP + Qualcomm core/SPI/GPIO/PMIC/Battery/IPC drivers...
pnputil /add-driver C:\garnet\drivers\core\*.inf /subdirs /install
echo [3/4] Installing Dual Touch drivers (FT3683G + GT9916R)...
pnputil /add-driver C:\garnet\drivers\touch\*.inf /subdirs /install
echo [4/4] Installing Safe Native WDDM Display Driver (GarnetDisp R2 KMDOD)...
pnputil /add-driver C:\garnet\drivers\gpu-r2\*.inf /subdirs /install
echo Done! Reboot to activate all drivers.
echo (Optional: to test Adreno710 R4 WDDM KMD, run pnputil /add-driver C:\garnet\drivers\opt-gpu-r4\adreno710\Adreno710.inf /install)
pause
EOF

echo "[5/6] Copying patched WinPE RAMdisk + EFI bootloader onto ESP ($P1)..."
if [[ -d "$REPO_DIR/../tiny11-ramdisk-garnet/efi" ]]; then
  cp -a "$REPO_DIR/../tiny11-ramdisk-garnet/efi" "$REPO_DIR/../tiny11-ramdisk-garnet/boot" "$REPO_DIR/../tiny11-ramdisk-garnet/sources" "$MNT_ESP/"
else
  cp -a "$TMP_ISO/efi" "$TMP_ISO/boot" "$TMP_ISO/sources" "$MNT_ESP/"
  rm -f "$MNT_ESP/sources/install.esd"
  python3 "$REPO_DIR/scripts/patch_bcd.py" "$MNT_ESP/efi/microsoft/boot/bcd"
fi

echo "[6/6] Syncing filesystem..."
sync
echo ""
echo "================================================================="
echo "  USB drive $DEV is ready!"
echo "  1. Plug into garnet via USB-C OTG (powered hub recommended)."
echo "  2. Boot UEFI in RAM (pick your touchscreen panel):"
echo "       fastboot boot out/Mu-garnet-g89-ft3683.img   (FocalTech FT3683G)"
echo "       fastboot boot out/Mu-garnet-g89-gt9916r.img  (Goodix GT9916R)"
echo "  3. In WinPE, run: X:\\garnet\\inject_to_windows.cmd D:\\"
echo "     and: bcdboot D:\\Windows /s S: /f UEFI"
echo "================================================================="
