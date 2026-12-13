# Xiaomi `garnet` (SM7435 / Netrani) — Windows 11 / Tiny11 ARM64 (WoA)

Non-destructive **Windows 11 / Tiny11 ARM64** port, UEFI RAM-boot images, dual touchscreen drivers, and native Adreno 710 WDDM GPU drivers for **Xiaomi Redmi Note 13 Pro 5G / POCO X6 5G (`garnet`, Qualcomm Snapdragon 7s Gen 2 / `SM7435`)**.

> [!WARNING]
> **EXPERIMENTAL TEST RELEASE & DISCLAIMER OF NON-RESPONSIBILITY — READ BEFORE USE**
> - This repository and its release packages are **early TEST builds**, not a daily-driver OS.
> - **ALWAYS use `fastboot boot` (RAM-only). NEVER run `fastboot flash`** with any UEFI `.img` file!
> - **Internal Android storage (`userdata`) protection:** Internal UFS (`UFS0`) is deliberately omitted from the G89 DSDT tables so Windows cannot accidentally wipe or corrupt Android. Windows runs strictly from a **WinPE RAMdisk** or an external **USB-C OTG Windows-To-Go drive**.
> - Test-signing (`TestSigning=ON`, `NoIntegrityChecks=ON`) is required for custom and patched ARM64 kernel drivers.
> - **NON-RESPONSIBILITY / NO WARRANTY:** This software, firmware, and documentation are provided **"AS IS"**, without warranty of any kind, express or implied. **The authors, maintainers, and contributors take ZERO responsibility and shall NOT be held liable for any damage** — including but not limited to bricked devices, bootloops, lost data, corrupted partitions, dead USB drives, voided warranties, overheating, or any direct/indirect damages resulting from using or misusing these files. **Back up all important data first — you proceed solely at your own risk.**

---

## Prebuilt Test Packages (Releases)

Download ready-to-test images and compiled ARM64 driver packages from [**GitHub Releases**](https://github.com/SNchipset-R/garnet-woa/releases):

| Release Asset | Description |
|---|---|
| **`Mu-garnet-usbpush-ft3683.img`** | **PC-to-RAM USB Push UEFI** (NO OTG drive needed! Streams Tiny11 from PC cable into RAM + **FocalTech FT3683G** + **`GPU0`**) |
| **`Mu-garnet-usbpush-gt9916r.img`** | **PC-to-RAM USB Push UEFI** (NO OTG drive needed! Streams Tiny11 from PC cable into RAM + **Goodix GT9916R** + **`GPU0`**) |
| **`usb_push_ramdisk.py`** | Zero-dependency PC uploader script for `Mu-garnet-usbpush-*.img` |
| **`Mu-garnet-g89-ft3683.img`** | USB-Host RAM-boot UEFI image (G89 USB Host + KEP/PIL/BT + **FocalTech FT3683G** touch + **`GPU0`**) |
| **`Mu-garnet-g89-gt9916r.img`** | USB-Host RAM-boot UEFI image (G89 USB Host + KEP/PIL/BT + **Goodix GT9916R** touch + **`GPU0`**) |
| **`Mu-garnet-safe.img`** | Minimal fallback RAM-boot UEFI image |
| **`garnet-tiny11-winpe.img`** | Bootable FAT32 **Tiny11 ARM64 WinPE RAMdisk** test image (BCD patched, all 8 open-source drivers + 16 Qualcomm packages + `garnet-test.cer` + `X:\garnet\garnet_init.cmd` pre-injected) |
| **`garnet-open-drivers-arm64.zip`** | Standalone bundle of all 8 compiled & Authenticode test-signed MIT open-source ARM64 `.sys` drivers + `.inf` + `garnet-test.cer` |

👉 **Full step-by-step instructions:** see **[FLASHING_GUIDE.md](FLASHING_GUIDE.md)**.

---

## Test Status — What Works vs. What Is Untested

This build combines **hardware-proven** components from [`Scarpy19/garnet-woa`](https://github.com/Scarpy19/garnet-woa) with **newly authored drivers** that have been compiled and statically verified on Linux (`clang-cl`, `lld-link`, `sbverify`, `iasl`, Project Mu PostBuild, `wimlib-imagex verify`) and now need live on-device testing.

| Feature / Subsystem | Status | Details |
|---|---|---|
| **UEFI RAM Boot (`fastboot boot`)** | ✅ Proven upstream | Non-destructive RAM boot; rebooting returns straight to Android |
| **UEFI Display GOP (`1220×2712`)** | ✅ Proven upstream | Native SimpleFB/GOP scanout at `0xB8000000` |
| **USB Host Mode (UEFI + Windows)** | ✅ Proven upstream | G89 open-source Mu `XhciDxe` + `UsbConfigDxe`/`XhciPciEmulationDxe` host patches; USB 2.0 hub, keyboard, mouse, USB storage |
| **MiniPEP (`ACPI\GRNT0001`)** | ✅ Proven upstream | `minipep.sys` enables SPI12, BT 3 Mbaud, Wi-Fi, Battery, S0 |
| **FocalTech FT3683G Touch** | ✅ Proven upstream | `Ft3683Touch.sys` 10-point SPI touch (`1220×2712`, Tianma/Visionox panels) |
| **Hardware Buttons (`BTN0..2`)** | ✅ Proven upstream | Power, Vol+, Vol- via PMIC GPIO (`qcpmicgpio7280`) |
| **Battery & PMIC (`BAT0`)** | ✅ Proven upstream | `Win32_Battery` (`N16_5100mah`) via SPMI/PMIC/ADSP GLINK |
| **Wi-Fi (2.4 / 5 GHz) & Bluetooth** | ✅ Proven upstream* | Patched Qualcomm stack ready; *requires copying `bdwlan.bin` & `crnv32*.bin` from your phone's `/vendor/firmware_mnt`* |
| **Goodix GT9916R Touch (`Gt9916rTouch.sys`)** | 🧪 **TEST (Untested on device)** | Clean-room MIT Berlin-D SPI KMDF driver for CSOT panels (`SpiSerialBus` V1, `1220×2712`, safe inert fallback); compiled & verified on Linux |
| **GarnetDisp GPU Driver (`GarnetDisp.sys`, R2)** | 🧪 **TEST (Untested on device)** | Clean-room MIT WDDM KMDOD display-only driver on `GPU0` (`ACPI\QCOM0710`) with GOP preservation, rotation, dirty-rect blitting, BSOD write, read-only GPUCC/cmd-db Escape |
| **Adreno710 GPU Driver (`Adreno710.sys`, R4)** | 🧪 **EXPERIMENTAL (Untested)** | Clean-room MIT Full WDDM KMD with SMEM `cmd-db` ARC/BCM decoder, `gmu_gen70000.bin` 4-block loader, GPU-local RSCC/PDC, HFI v2.1.0, `a710_sqe.fw` CP ringbuffer. **Defaults to safe GOP mode (`EnableGmu3DBringup=0`)**; strictly zero APPS RPMh access |
| **Tiny11 ARM64 WinPE RAMdisk Bundle** | 🧪 **TEST (Untested on device)** | Built from Tiny11 ARM64 (`boot.wim` verified via `wimlib-imagex verify`) with patched BCD and staged `X:\garnet\garnet_init.cmd` |
| **Hardware 3D Acceleration (DX11/DX12/Vulkan)** | ❌ Not working yet | No Windows ARM64 Adreno 710 User-Mode Driver (UMD) yet; desktop/apps use WARP CPU rendering |
| **Audio / Speakers / Mic** | ❌ Not working yet | Not wired in ACPI / no ADSP audio driver stack yet |
| **Cellular / Modem / Camera / Fingerprint** | ❌ Not working yet | Not implemented |
| **Internal UFS Storage** | 🔒 Intentionally disabled | Omitted from G89 DSDTs to prevent accidental Android/userdata wipes |

---

## Quick Start (RAM-Only Test Boot)

### Method A — Push Tiny11 Straight From Your PC (NO USB-C OTG Drive Needed!)
Keep your phone plugged into your PC over the normal USB cable:
```bash
# 1. Boot phone into Fastboot (Vol- + Power) and RAM-boot the USB-Push UEFI:
fastboot boot Mu-garnet-usbpush-ft3683.img     # FocalTech FT3683G panel
# OR
fastboot boot Mu-garnet-usbpush-gt9916r.img    # Goodix GT9916R (CSOT) panel

# 2. Keep the PC cable plugged in! Wait ~3s for the USB Push screen, then push Tiny11 into RAM:
sudo python3 scripts/usb_push_ramdisk.py garnet-tiny11-winpe.img
```

### Method B — Boot From a USB-C OTG Flash Drive
```bash
# 1. Flash garnet-tiny11-winpe.img to a USB drive (Linux example — check lsblk first!)
sudo dd if=garnet-tiny11-winpe.img of=/dev/sdX bs=4M status=progress conv=fsync

# 2. Boot phone into Fastboot (Vol- + Power) and RAM-boot UEFI (NEVER use fastboot flash!)
fastboot boot Mu-garnet-g89-ft3683.img     # FocalTech FT3683G panel
# OR
fastboot boot Mu-garnet-g89-gt9916r.img    # Goodix GT9916R (CSOT) panel

# 3. Unplug PC cable immediately and plug in your USB-C OTG flash drive / hub.
```

See **[FLASHING_GUIDE.md](FLASHING_GUIDE.md)** for full instructions, Windows Rufus/Etcher steps, full USB Windows-To-Go deployment, and troubleshooting.

---

## Build Everything From Source on Linux

```bash
# 1. One-time WDK/SDK ARM64 toolchain setup + compile all 8 open-source .sys drivers
./tools/kmdf_toolchain/setup.sh
./drivers/build_all.sh

# 2. Fetch & patch the Qualcomm garnet driver kit (16 ready packages + Wi-Fi/BT recipes)
python3 tools/qc-drivers/build.py --out-dir ../garnet-drivers/scarpy-kit

# 3. Build G89 UEFI RAM-boot images (requires Project-Silicium/Mu-Silicium checkout)
./scripts/apply_and_build.sh ../Mu-Silicium all

# 4. Build patched Tiny11 ARM64 WinPE RAMdisk image
./scripts/build_tiny11_ramdisk.sh "/path/to/tiny11a64 r1.iso"
```

---

## Repository Layout
```text
FLASHING_GUIDE.md               # Step-by-step safe RAM-boot & USB-To-Go flashing guide
NOTICE.md                       # Detailed license & third-party attribution notices
acpi/Platforms/Xiaomi/garnet/
  DSDT_G89_FT3683.{dsl,aml}     # G89 USB Host + Wi-Fi/BT/Battery/MiniPEP + FT3683G + GPU0
  DSDT_G89_GT9916R.{dsl,aml}    # G89 USB Host + Wi-Fi/BT/Battery/MiniPEP + GT9916R + GPU0
  DSDT_Safe.{asl,aml}           # Minimal fallback DSDT
drivers/
  minipep/                      # MiniPEP KMDF driver (ACPI\GRNT0001)
  ft3683touch/                  # FocalTech FT3683G SPI touch KMDF driver (ACPI\FTTS3683)
  gt9916rtouch/                 # Clean-room Goodix GT9916R SPI touch KMDF driver (ACPI\GTX09916)
  garnet-disp/                  # Route R2 safe native WDDM KMDOD display driver (ACPI\QCOM0710)
  adreno710-kmd/                # Route R4 experimental Adreno 710 Full WDDM KMD (ACPI\QCOM0710)
  garnet-{gpuccprobe,cmddbprobe,amssstats}/  # Read-only hardware diagnostic probes
  build_all.sh                  # Cross-compile all 8 ARM64 .sys drivers on Linux
uefi/                           # G89 Mu-Silicium / Mu_Basecore / Binaries patches & USB host patcher
tools/
  kmdf_toolchain/               # Linux WDK/SDK ARM64 setup & Authenticode test-signing helper
  qc-drivers/                   # Deterministic Qualcomm garnet driver kit builder & recipes
  pc/                           # ARM64 PE binary patchers (qcpmic, qcipcc, qcglink, qcwlan)
scripts/
  apply_and_build.sh            # Build Mu-garnet-g89-{ft3683,gt9916r}.img & Mu-garnet-safe.img
  build_tiny11_ramdisk.sh       # Patch Tiny11 ARM64 boot.wim & create garnet-tiny11-winpe.img
  deploy_tiny11_usb.sh          # Deploy full Tiny11 ARM64 Windows-To-Go onto an external USB drive
  patch_bcd.py                  # Offline BCD hive patcher (TestSigning + NoIntegrityChecks)
```

---

## Credits & Acknowledgements

Huge thanks to the open-source WoA, UEFI, and Linux communities whose work made this port possible:

- **[Scarpy19/garnet-woa](https://github.com/Scarpy19/garnet-woa)** (MIT) — Core `garnet` WoA foundation: G89 open-source UEFI USB Host mode, KEP/PIL/BT UEFI bring-up, `minipep.sys`, `Ft3683Touch.sys`, hardware-verified ACPI (`DSDT.usb5.dsl`, `APIC`/`FACP`/`GTDT`/`PPTT`), deterministic Qualcomm driver kit & binary patchers, and SM7435 Adreno 710 hardware/firmware documentation (`GPU.md`, `GPU_FIRMWARE.md`).
- **[Project-Silicium / Mu-Silicium](https://github.com/Project-Silicium/Mu-Silicium)** & **Microsoft Project Mu** — ARM64 UEFI platform framework and `garnetPkg` bring-up base.
- **[WOA-Project / Qualcomm-Reference-Drivers](https://github.com/WOA-Project/Qualcomm-Reference-Drivers)** & **[Project-Aloha / windows_silicon_qcom_yupik](https://github.com/Project-Aloha/windows_silicon_qcom_yupik)** — Upstream Qualcomm ARM64 Windows driver references.
- **FocalTech / Windows HID Touch Driver Lineage (MIT):** `qaz6750/FT3658-Touch`, `theR4K/SynapticsTouch`, `gus33000/FocalTechTouch`, LumiaWoA authors, Bingxing Wang, Roman Masanin, and Microsoft Corporation (Dealpoint ID `#843729`).
- **[NikkaGames / GT9916R-Windows-driver](https://github.com/NikkaGames/GT9916R-Windows-driver)** — Optional fallback Goodix GT9916R driver.
- **Linux Kernel & Mesa Freedreno / `garnet-linux` contributors** (including Alexander Koskovich & mainline `goodix_berlin` / KGSL / Freedreno authors) — Public hardware register & protocol documentation.
- **NTDEV** — Tiny11 ARM64 lightweight Windows 11 base image.

See **[NOTICE.md](NOTICE.md)** for full licensing terms and third-party notices.
