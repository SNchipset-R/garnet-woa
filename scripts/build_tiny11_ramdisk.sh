#!/usr/bin/env bash
# Build bootable Tiny11 ARM64 WinPE RAMdisk for Xiaomi garnet (SM7435 / Netrani)
# Bundles:
#   - Open-source ARM64 drivers compiled in this repo:
#       minipep, Ft3683Touch, Gt9916rTouch, GarnetDisp (R2 KMDOD),
#       Adreno710 (R4 experimental WDDM KMD), and diagnostic probes
#   - Hardware-proven Scarpy19/garnet-woa patched Qualcomm driver kit
#     (GPIO, SPMI, PMIC, PMIC GPIO, GPI, SPI12, UART9, RPEN, IPCC, GLINK,
#      SUBSYS, PDSR, IPC Router, PMIC GLINK, Battery)
#   - Pre-patched qcwlan7180 & qcbt7180 staging folders (drop Android FW to activate)
#   - Public test-signing cert (garnet-test.cer) for TestSigning=ON
set -euo pipefail

REPO_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
ISO_PATH="${1:-$REPO_DIR/../tiny11-ramdisk}"
SCARPY_KIT="${2:-$REPO_DIR/../garnet-drivers/scarpy-kit}"
NEEDS_FW_KIT="${3:-$REPO_DIR/../garnet-drivers/scarpy-kit-needs-fw}"
FALLBACK_DRIVERS="${4:-$REPO_DIR/../garnet-drivers/extracted}"
WORK_DIR="${5:-$REPO_DIR/../tiny11-ramdisk-garnet}"
TEST_CER="${SIGN_CER_DER:-$REPO_DIR/../kmdf-toolchain/test-cert/garnet-test.cer}"
IMG_OUT="$REPO_DIR/out/garnet-tiny11-winpe.img"

if [[ ! -f "$ISO_PATH" && ! -d "$ISO_PATH" ]]; then
  echo "Error: Tiny11/Windows 11 ARM64 ISO or extracted folder not found: $ISO_PATH" >&2
  exit 1
fi
if [[ ! -d "$SCARPY_KIT" ]]; then
  echo "Error: Patched Qualcomm kit not found at $SCARPY_KIT." >&2
  echo "Run: python3 tools/qc-drivers/build.py --out-dir \"$SCARPY_KIT\"" >&2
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

echo "[3/5] Staging full garnet ARM64 driver suite (Touch x2, GPU R2+R4, MiniPEP, Qualcomm Kit)..."
OVERLAY="$WORK_DIR/_overlay"
mkdir -p \
  "$OVERLAY/Windows/System32" \
  "$OVERLAY/garnet/drivers/core" \
  "$OVERLAY/garnet/drivers/touch" \
  "$OVERLAY/garnet/drivers/gpu-r2" \
  "$OVERLAY/garnet/drivers/opt-gpu-r4" \
  "$OVERLAY/garnet/drivers/opt-fallback" \
  "$OVERLAY/garnet/drivers/needs-android-fw" \
  "$OVERLAY/garnet/probes" \
  "$OVERLAY/garnet/certs"

# Public test-signing certificate (NEVER private keys)
if [[ -f "$TEST_CER" ]]; then
  cp -f "$TEST_CER" "$OVERLAY/garnet/certs/garnet-test.cer"
fi

# 1) Patched & stock Qualcomm garnet driver kit (16 complete packages)
for pkg in "$SCARPY_KIT"/*; do
  [[ -d "$pkg" ]] || continue
  base="$(basename "$pkg")"
  [[ "$base" == "amssstats" ]] && continue
  cp -a "$pkg" "$OVERLAY/garnet/drivers/core/"
done

# 2) Our compiled open-source ARM64 kernel drivers
mkdir -p "$OVERLAY/garnet/drivers/core/minipep"
cp -f "$REPO_DIR/drivers/minipep/minipep.sys" "$REPO_DIR/drivers/minipep/minipep.inf" \
      "$OVERLAY/garnet/drivers/core/minipep/"

mkdir -p "$OVERLAY/garnet/drivers/touch/ft3683touch"
cp -f "$REPO_DIR/drivers/ft3683touch/Ft3683Touch.sys" \
      "$REPO_DIR/drivers/ft3683touch/src/Ft3683Touch.inf" \
      "$OVERLAY/garnet/drivers/touch/ft3683touch/"

mkdir -p "$OVERLAY/garnet/drivers/touch/gt9916rtouch"
cp -f "$REPO_DIR/drivers/gt9916rtouch/Gt9916rTouch.sys" \
      "$REPO_DIR/drivers/gt9916rtouch/Gt9916rTouch.inf" \
      "$OVERLAY/garnet/drivers/touch/gt9916rtouch/"

mkdir -p "$OVERLAY/garnet/drivers/gpu-r2/garnet-disp"
cp -f "$REPO_DIR/drivers/garnet-disp/GarnetDisp.sys" \
      "$REPO_DIR/drivers/garnet-disp/GarnetDisp.inf" \
      "$OVERLAY/garnet/drivers/gpu-r2/garnet-disp/"

mkdir -p "$OVERLAY/garnet/drivers/opt-gpu-r4/adreno710"
cp -f "$REPO_DIR/drivers/adreno710-kmd/Adreno710.sys" \
      "$REPO_DIR/drivers/adreno710-kmd/Adreno710.inf" \
      "$OVERLAY/garnet/drivers/opt-gpu-r4/adreno710/"

cp -f "$REPO_DIR/drivers/garnet-gpuccprobe/gpuccprobe.sys" \
      "$REPO_DIR/drivers/garnet-cmddbprobe/cmddbprobe.sys" \
      "$REPO_DIR/drivers/garnet-amssstats/amssstats.sys" \
      "$OVERLAY/garnet/probes/"

# 3) Pre-patched Wi-Fi & BT packages waiting only on device-extracted Android firmware
if [[ -d "$NEEDS_FW_KIT" ]]; then
  cp -a "$NEEDS_FW_KIT/." "$OVERLAY/garnet/drivers/needs-android-fw/"
fi

# 4) Fallback NikkaGames Goodix GT9916R binary (optional alternative)
if [[ -d "$FALLBACK_DRIVERS/core/goodix9916r" ]]; then
  cp -a "$FALLBACK_DRIVERS/core/goodix9916r" "$OVERLAY/garnet/drivers/opt-fallback/"
  if [[ -d "$OVERLAY/garnet/drivers/opt-fallback/goodix9916r/goodix9916r" ]]; then
    mv "$OVERLAY/garnet/drivers/opt-fallback/goodix9916r/goodix9916r/"* "$OVERLAY/garnet/drivers/opt-fallback/goodix9916r/"
    rmdir "$OVERLAY/garnet/drivers/opt-fallback/goodix9916r/goodix9916r"
  fi
fi

# winpeshl.ini launches our staged garnet bring-up shell
cat > "$OVERLAY/Windows/System32/winpeshl.ini" <<'EOF'
[LaunchApps]
%SYSTEMROOT%\System32\cmd.exe, /k X:\garnet\garnet_init.cmd
EOF

# Registry bypasses for Tiny11 / Windows 11 ARM64 installation
cat > "$OVERLAY/garnet/win11_bypass.reg" <<'EOF'
Windows Registry Editor Version 5.00

[HKEY_LOCAL_MACHINE\SYSTEM\Setup\LabConfig]
"BypassTPMCheck"=dword:00000001
"BypassSecureBootCheck"=dword:00000001
"BypassRAMCheck"=dword:00000001
"BypassStorageCheck"=dword:00000001
"BypassCPUCheck"=dword:00000001
EOF

# Main WinPE bring-up script
cat > "$OVERLAY/garnet/garnet_init.cmd" <<'EOF'
@echo off
title Xiaomi garnet (SM7435) - Windows 11 ARM64 Full Driver WinPE
echo ====================================================================
echo   Xiaomi garnet (SM7435 / Netrani) - Tiny11 ARM64 WinPE (G89 Suite)
echo   Includes: MiniPEP, Dual Touch (FT3683G + GT9916R),
echo             GarnetDisp (WDDM KMDOD) + Adreno710 (WDDM KMD R4),
echo             Patched Qualcomm GPIO/SPI/PMIC/Battery/IPCC/GLINK/UART
echo ====================================================================
echo [1/5] Initializing WinPE base (wpeinit) and test-signing cert...
wpeinit
reg import X:\garnet\win11_bypass.reg >nul 2>&1
if exist X:\garnet\certs\garnet-test.cer (
  certutil -addstore -f Root X:\garnet\certs\garnet-test.cer >nul 2>&1
  certutil -addstore -f TrustedPublisher X:\garnet\certs\garnet-test.cer >nul 2>&1
)

set LOG=X:\garnet\boot.log
echo === garnet G89 WinPE bring-up === > %LOG%

echo [2/5] Loading MiniPEP + Core Qualcomm Bus/GPIO/SPI/PMIC/Battery/IPC...
for %%D in (
  "X:\garnet\drivers\core\minipep\minipep.inf"
  "X:\garnet\drivers\core\qcgpio7280\qcgpio7280.inf"
  "X:\garnet\drivers\core\qcspmi8380\qcspmi8380.inf"
  "X:\garnet\drivers\core\qcpmic\qcpmic7280.inf"
  "X:\garnet\drivers\core\qcpmicgpio7280\qcpmicgpio7280.inf"
  "X:\garnet\drivers\core\qcgpi7280\qcgpi7280.inf"
  "X:\garnet\drivers\core\qcspi8380\qcspi8380.inf"
  "X:\garnet\drivers\core\qcuart7180\qcuart7180.inf"
  "X:\garnet\drivers\core\qcrpen\qcrpen.inf"
  "X:\garnet\drivers\core\qcipcc\qcipcc8280.inf"
  "X:\garnet\drivers\core\qcglink7280\qcglink7280.inf"
  "X:\garnet\drivers\core\qcipcrouter7280\qcipcrouter7280-garnet.inf"
  "X:\garnet\drivers\core\qcpdsr\qcpdsr-garnet.inf"
  "X:\garnet\drivers\core\qcsubsys7280\qcsubsys7280-garnet.inf"
  "X:\garnet\drivers\core\qcpmicglink8280\QcPmicGlink8280.inf"
  "X:\garnet\drivers\core\qcbattminiclass8280\qcbattminiclass8280.inf"
  "X:\garnet\drivers\core\qcbtaddvscregistry7180\qcbtaddvscregistry7180.inf"
) do (
  if exist %%D (
    echo   Loading %%~nxD ...
    drvload %%D >> %LOG% 2>&1
  )
)

echo [3/5] Loading Dual Touch Drivers (FocalTech FT3683G + Goodix GT9916R)...
drvload "X:\garnet\drivers\touch\ft3683touch\Ft3683Touch.inf" >> %LOG% 2>&1
drvload "X:\garnet\drivers\touch\gt9916rtouch\Gt9916rTouch.inf" >> %LOG% 2>&1

echo [4/5] Loading Safe Native WDDM Display Driver (GarnetDisp R2 KMDOD)...
drvload "X:\garnet\drivers\gpu-r2\garnet-disp\GarnetDisp.inf" >> %LOG% 2>&1

echo [5/5] Checking for any problem devices:
pnputil /enum-devices /problem
echo.
echo Available commands:
echo   notepad                                 - Quick GUI test (touch + display)
echo   X:\setup.exe                            - Launch Tiny11 ARM64 Setup (if present)
echo   X:\garnet\load_adreno710_r4.cmd         - Switch GPU0 to experimental Adreno710.sys (R4)
echo   X:\garnet\inject_to_windows.cmd D:\     - Inject all garnet drivers + cert into offline Windows
echo   type X:\garnet\boot.log                 - Inspect full driver bring-up log
echo.
EOF

# Opt-in R4 Adreno 710 WDDM KMD switcher
cat > "$OVERLAY/garnet/load_adreno710_r4.cmd" <<'EOF'
@echo off
echo Loading experimental Adreno710.sys (Route R4 Full WDDM KMD, safe GOP mode default)...
drvload "X:\garnet\drivers\opt-gpu-r4\adreno710\Adreno710.inf"
echo Done. To opt into live GMU/SQE bring-up on installed Windows:
echo   1. Copy gmu_gen70000.bin and a710_sqe.fw to C:\Windows\System32\drivers\adreno710\
echo   2. Set HKLM\SYSTEM\CurrentControlSet\Services\Adreno710\Parameters\EnableGmu3DBringup = 1
EOF

# Offline Windows driver + cert injector
cat > "$OVERLAY/garnet/inject_to_windows.cmd" <<'EOF'
@echo off
if "%~1"=="" (
  echo Usage: %~nx0 ^<WindowsRootDrive^>   ^(e.g. %~nx0 D:\^)
  exit /b 1
)
set TARGET=%~1
echo [1/3] Injecting core Qualcomm + MiniPEP drivers into %TARGET% ...
dism /Image:%TARGET% /Add-Driver /Driver:X:\garnet\drivers\core /Recurse /ForceUnsigned
echo [2/3] Injecting FocalTech FT3683G + Goodix GT9916R touch & GarnetDisp R2 GPU drivers...
dism /Image:%TARGET% /Add-Driver /Driver:X:\garnet\drivers\touch /Recurse /ForceUnsigned
dism /Image:%TARGET% /Add-Driver /Driver:X:\garnet\drivers\gpu-r2 /Recurse /ForceUnsigned
echo [3/3] Staging garnet tools, R4 Adreno710 KMD, probes, and test cert to %TARGET%garnet ...
xcopy /E /I /Y X:\garnet %TARGET%garnet >nul
echo Done! Next run:
echo   bcdboot %TARGET%Windows /s S: /f UEFI
echo   bcdedit /store S:\EFI\Microsoft\Boot\BCD /set {default} testsigning on
echo   bcdedit /store S:\EFI\Microsoft\Boot\BCD /set {default} nointegritychecks on
EOF

# Convert Windows scripts/reg/ini to CRLF
python3 - "$OVERLAY" <<'PY'
import pathlib, sys
root = pathlib.Path(sys.argv[1])
for ext in ("*.cmd", "*.ini", "*.reg"):
    for p in root.rglob(ext):
        data = p.read_bytes().replace(b"\r\n", b"\n").replace(b"\n", b"\r\n")
        p.write_bytes(data)
PY

echo "[4/5] Injecting full garnet driver suite into boot.wim with wimlib-imagex..."
wimlib-imagex update "$WORK_DIR/sources/boot.wim" 1 <<EOF
add '$OVERLAY/Windows/System32/winpeshl.ini' '/Windows/System32/winpeshl.ini'
add '$OVERLAY/garnet' '/garnet'
EOF
rm -rf "$OVERLAY"

echo "[5/5] Building bootable FAT32 EFI RAMdisk image ($IMG_OUT)..."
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
