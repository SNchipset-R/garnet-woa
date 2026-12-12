#!/usr/bin/env bash
set -euo pipefail

REPO_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
ISO_PATH="${1:-/home/snchipset/Downloads/tiny11a64 r1.iso}"
DRIVERS_DIR="${2:-$REPO_DIR/../garnet-drivers/extracted}"
WORK_DIR="${3:-$REPO_DIR/../tiny11-ramdisk-garnet}"
IMG_OUT="$REPO_DIR/out/garnet-tiny11-winpe.img"

if [[ ! -f "$ISO_PATH" && ! -d "$ISO_PATH" ]]; then
  echo "Error: Tiny11/Windows 11 ARM64 ISO or extracted folder not found: $ISO_PATH" >&2
  exit 1
fi
if [[ ! -d "$DRIVERS_DIR/core" ]]; then
  echo "Error: Extracted drivers not found at $DRIVERS_DIR. Run ./scripts/fetch_drivers.sh first." >&2
  exit 1
fi

mkdir -p "$REPO_DIR/out"
rm -rf "$WORK_DIR"
mkdir -p "$WORK_DIR"

if [[ -d "$ISO_PATH" ]]; then
  echo "[1/5] Copying EFI bootloader, BCD, boot.sdi, and boot.wim from $ISO_PATH..."
  cp -a "$ISO_PATH/efi" "$ISO_PATH/boot" "$ISO_PATH/sources" "$WORK_DIR/"
else
  echo "[1/5] Extracting EFI bootloader, BCD, boot.sdi, and boot.wim from ISO..."
  7z x "$ISO_PATH" -o"$WORK_DIR" efi boot/boot.sdi sources/boot.wim -y >/dev/null
fi

echo "[2/5] Patching BCD for TestSigning + NoIntegrityChecks..."
python3 "$REPO_DIR/scripts/patch_bcd.py" "$WORK_DIR/efi/microsoft/boot/bcd"

echo "[3/5] Preparing WinPE overlay (winpeshl.ini, staged driver loader, 1220x2712 touch config, drivers)..."
OVERLAY="$WORK_DIR/_overlay"
mkdir -p "$OVERLAY/Windows/System32" "$OVERLAY/garnet/drivers"

# Copy curated core + connectivity drivers (avoid qcgpi8280 conflict with qcgpi7280)
cp -a "$DRIVERS_DIR/core" "$OVERLAY/garnet/drivers/"
rm -rf "$OVERLAY/garnet/drivers/core/qcgpi8280"
cp -a "$DRIVERS_DIR/connectivity" "$OVERLAY/garnet/drivers/"
if [[ -d "$REPO_DIR/drivers/touch-gt9916r/goodix9916r" && ! -d "$OVERLAY/garnet/drivers/core/goodix9916r" ]]; then
  cp -a "$REPO_DIR/drivers/touch-gt9916r/goodix9916r" "$OVERLAY/garnet/drivers/core/"
fi

# Flatten nested goodix9916r/goodix9916r if present
if [[ -d "$OVERLAY/garnet/drivers/core/goodix9916r/goodix9916r" ]]; then
  mv "$OVERLAY/garnet/drivers/core/goodix9916r/goodix9916r/"* "$OVERLAY/garnet/drivers/core/goodix9916r/"
  rmdir "$OVERLAY/garnet/drivers/core/goodix9916r/goodix9916r"
fi

# winpeshl.ini launches our staged garnet bring-up shell instead of blind setup.exe
cat > "$OVERLAY/Windows/System32/winpeshl.ini" <<'EOF'
[LaunchApps]
%SYSTEMROOT%\System32\cmd.exe, /k X:\garnet\garnet_init.cmd
EOF

# Registry calibration for Goodix GT9916R on Xiaomi garnet (1220x2712 panel)
cat > "$OVERLAY/garnet/gt9916r_garnet_1220x2712.reg" <<'EOF'
Windows Registry Editor Version 5.00

[HKEY_LOCAL_MACHINE\SYSTEM\CurrentControlSet\Enum\ACPI\GTX09916\0\Device Parameters]
"XRevert"=dword:00000000
"YRevert"=dword:00000000
"XYExchange"=dword:00000000
"XMin"=dword:00000000
"XMax"=dword:000004c4
"YMin"=dword:00000000
"YMax"=dword:00000a98
EOF

# Registry bypasses for Tiny11 / Windows 11 ARM64 installation (TPM/RAM/SecureBoot/OOBE)
cat > "$OVERLAY/garnet/win11_bypass.reg" <<'EOF'
Windows Registry Editor Version 5.00

[HKEY_LOCAL_MACHINE\SYSTEM\Setup\LabConfig]
"BypassTPMCheck"=dword:00000001
"BypassSecureBootCheck"=dword:00000001
"BypassRAMCheck"=dword:00000001
"BypassStorageCheck"=dword:00000001
"BypassCPUCheck"=dword:00000001
EOF

# Staged driver bring-up & diagnostic script inside WinPE RAMdisk
cat > "$OVERLAY/garnet/garnet_init.cmd" <<'EOF'
@echo off
title Xiaomi garnet (SM7435) - Windows 11 ARM64 WinPE Bring-Up
echo ============================================================
echo   Xiaomi garnet (SM7435 / Netrani) - Tiny11 ARM64 WinPE
echo ============================================================
echo [1/4] Initializing WinPE base (wpeinit)...
wpeinit
reg import X:\garnet\win11_bypass.reg >nul 2>&1

echo [2/4] Loading Tier-1 Qualcomm core bus/GPIO/SPI/Touch/USB drivers...
set LOG=X:\garnet\boot.log
echo === garnet WinPE driver bring-up === > %LOG%

for %%D in (
  "X:\garnet\drivers\core\qcabd\qcabd.inf"
  "X:\garnet\drivers\core\qcscm\qcscm.inf"
  "X:\garnet\drivers\core\qcgpio7280\qcgpio7280.inf"
  "X:\garnet\drivers\core\qcgpi7280\qcgpi7280.inf"
  "X:\garnet\drivers\core\qcspi8280\qcspi8280.inf"
  "X:\garnet\drivers\core\goodix9916r\goodix9916r.inf"
  "X:\garnet\drivers\core\qci2c7280\qci2c7280.inf"
  "X:\garnet\drivers\core\qcuart7280\qcuart7280.inf"
  "X:\garnet\drivers\core\qcursext\qcursext.inf"
  "X:\garnet\drivers\core\QcXhciFilter7280\QcXhciFilter7280.inf"
  "X:\garnet\drivers\core\QcUsbFnSsFilter7280\QcUsbFnSsFilter7280.inf"
  "X:\garnet\drivers\core\qcspmi7280\qcspmi7280.inf"
  "X:\garnet\drivers\core\qcpmic7280\qcpmic7280.inf"
  "X:\garnet\drivers\core\QcPmicApps7280\QcPmicApps7280.inf"
  "X:\garnet\drivers\core\qcpmicgpio7280\qcpmicgpio7280.inf"
  "X:\garnet\drivers\core\qcipcc7280\qcipcc7280.inf"
  "X:\garnet\drivers\core\qcrpen\qcrpen.inf"
  "X:\garnet\drivers\core\qcglink7280\qcglink7280.inf"
  "X:\garnet\drivers\core\qcipcrouter7280\qcipcrouter7280.inf"
  "X:\garnet\drivers\core\QcTftpKmdf\QcTftpKmdf.inf"
  "X:\garnet\drivers\core\QcSOCPartition\QcSOCPartition.inf"
  "X:\garnet\drivers\core\QcPmicGlink8280\QcPmicGlink8280.inf"
  "X:\garnet\drivers\core\qckmbam7280\qckmbam7280.inf"
) do (
  if exist %%D (
    echo   Loading %%~nxD ...
    drvload %%D >> %LOG% 2>&1
  )
)

echo [3/4] Applying Goodix GT9916R 1220x2712 calibration...
reg import X:\garnet\gt9916r_garnet_1220x2712.reg >> %LOG% 2>&1

echo [4/4] Quick hardware status:
pnputil /enum-devices /connected | findstr /I "UFS USB XHCI URS QCOM Goodix Touch GPIO SPI I2C Button"
echo.
echo Commands available:
echo   setup.exe                            - Launch Tiny11 ARM64 Setup
echo   X:\garnet\load_connectivity.cmd      - Try loading BT/WiFi drivers
echo   X:\garnet\inject_to_windows.cmd C:\  - Inject all garnet drivers into Windows on C:\
echo   type X:\garnet\boot.log              - View driver load log
echo.
EOF

# Optional connectivity driver loader (BT / WPSS Wi-Fi)
cat > "$OVERLAY/garnet/load_connectivity.cmd" <<'EOF'
@echo off
echo Loading Bluetooth and WPSS Wi-Fi drivers (experimental on SM7435)...
for %%D in (
  "X:\garnet\drivers\connectivity\qcpil\qcpil.inf"
  "X:\garnet\drivers\connectivity\qcpdsr\qcpdsr.inf"
  "X:\garnet\drivers\connectivity\qcsubsys7280\qcsubsys7280.inf"
  "X:\garnet\drivers\connectivity\qcwlan7280\qcwlan7280.inf"
  "X:\garnet\drivers\connectivity\qcbtfmuart_hsp7280\qcbtfmuart_hsp7280.inf"
  "X:\garnet\drivers\connectivity\qcbtaddvscregistry7280\qcbtaddvscregistry7280.inf"
) do (
  if exist %%D (
    echo   Loading %%~nxD ...
    drvload %%D
  )
)
EOF

# Offline driver injector for full Tiny11 installation
cat > "$OVERLAY/garnet/inject_to_windows.cmd" <<'EOF'
@echo off
if "%~1"=="" (
  echo Usage: %~nx0 ^<WindowsRootDrive^>   ^(e.g. %~nx0 C:\^)
  exit /b 1
)
set TARGET=%~1
echo Injecting garnet core + touch drivers into %TARGET% ...
dism /Image:%TARGET% /Add-Driver /Driver:X:\garnet\drivers\core /Recurse /ForceUnsigned
echo Done! Also remember to run bcdedit /store <ESP>\EFI\Microsoft\Boot\BCD /set {default} testsigning on
EOF

# Convert line endings to CRLF for Windows cmd/reg/ini compatibility
python3 - "$OVERLAY" <<'PY'
import pathlib, sys
root = pathlib.Path(sys.argv[1])
for ext in ("*.cmd", "*.ini", "*.reg"):
    for p in root.rglob(ext):
        data = p.read_bytes().replace(b"\r\n", b"\n").replace(b"\n", b"\r\n")
        p.write_bytes(data)
PY

echo "[4/5] Injecting garnet drivers & WinPE scripts into boot.wim with wimlib-imagex..."
wimlib-imagex update "$WORK_DIR/sources/boot.wim" 1 <<EOF
add '$OVERLAY/Windows/System32/winpeshl.ini' '/Windows/System32/winpeshl.ini'
add '$OVERLAY/garnet' '/garnet'
EOF
rm -rf "$OVERLAY"

echo "[5/5] Creating bootable FAT32 EFI RAMdisk image ($IMG_OUT)..."
TOTAL_MB=$(( $(du -sm "$WORK_DIR" | awk '{print $1}') + 96 ))
rm -f "$IMG_OUT"
truncate -s "${TOTAL_MB}M" "$IMG_OUT"
mkfs.fat -F 32 -n "GARNETWINPE" "$IMG_OUT" >/dev/null
mcopy -s -i "$IMG_OUT" "$WORK_DIR/efi" "$WORK_DIR/boot" "$WORK_DIR/sources" ::/

echo ""
echo "============================================================"
echo "  DONE! Ready-to-boot Tiny11 ARM64 WinPE RAMdisk built:"
echo "    Folder: $WORK_DIR"
echo "    Image:  $IMG_OUT ($(du -h "$IMG_OUT" | awk '{print $1}'))"
echo "============================================================"
