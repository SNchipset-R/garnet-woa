# Xiaomi `garnet` (SM7435 / Netrani) — Non-Destructive Windows 11 / Tiny11 ARM64 (WoA)

Complete, **zero-internal-flash** Windows 11 / Tiny11 ARM64 port for **Xiaomi Redmi Note 13 Pro 5G / POCO X6 5G (`garnet`, Qualcomm Snapdragon 7s Gen 2 / `SM7435`)**.

> **100% Safe for Android & `userdata`:** UEFI is booted strictly in RAM via `fastboot boot` (nothing is flashed to `boot`, `recovery`, or `userdata`), internal UFS is intentionally omitted from the G89 DSDT so Windows cannot accidentally format Android, and Windows runs from a **WinPE RAMdisk** or an external **USB-C OTG Windows-To-Go drive**.

## Highlights
- **G89 Open-Source UEFI USB Host Mode** (integrated from [Scarpy19/garnet-woa](https://github.com/Scarpy19/garnet-woa)): replaces proprietary Qcom `XhciDxe` with patched Project Mu `XhciDxe` + `UsbConfigDxe`/`XhciPciEmulationDxe` host-mode edits, KEP touch AVDD/SPI/BT rail & clock bring-up, ADSP/WPSS PIL, and fixed `MemoryMapLib.c`.
- **Dual Touchscreen Support (Both `garnet` Panel Variants):**
  - **FocalTech FT3683G** (`ACPI\FTTS3683`) — [`drivers/ft3683touch/`](drivers/ft3683touch/) (`Ft3683Touch.sys`, hardware-proven 10-point SPI touch) + `Mu-garnet-g89-ft3683.img`
  - **Goodix GT9916R (Berlin-D)** (`ACPI\GTX09916`) — [`drivers/gt9916rtouch/`](drivers/gt9916rtouch/) (`Gt9916rTouch.sys`, clean-room MIT KMDF 1.15 SPI touch calibrated to `1220x2712`, `SpiSerialBus` V1 compatible with `qcspi8380`) + `Mu-garnet-g89-gt9916r.img`
- **Native ARM64 GPU Drivers for Adreno 710 (`GEN7_3_0` / `SM7435`):**
  - **Route R2 — [`drivers/garnet-disp/`](drivers/garnet-disp/) (`GarnetDisp.sys`)**: Safe clean-room MIT WDDM KMDOD display-only driver preserving UEFI GOP `1220x2712` (`0xB8000000`) with rotation, dirty-rect blitting, BSOD `SystemDisplayWrite`, and read-only GPUCC/cmd-db telemetry Escape.
  - **Route R4 — [`drivers/adreno710-kmd/`](drivers/adreno710-kmd/) (`Adreno710.sys`)**: Clean-room MIT Full WDDM KMD (`0x07010000`) featuring SMEM `cmd-db` (`0x80860000`) ARC/BCM vote decoder, `gmu_gen70000.bin` 4-block ITCM/DTCM loader, GPU-local RSCC (`0x03D50000`) & PDC (`0x0B270000`) init, 3-queue HFI v2.1.0 engine, and `a710_sqe.fw` CP ringbuffer loader. **Defaults to `EnableGmu3DBringup=0` (safe GOP mode)** and strictly excludes APPS RPMh TCS.
- **Full Qualcomm Driver Kit Builder (`tools/qc-drivers/build.py`)**: Deterministically fetches, SHA-256 verifies, and binary-patches `qcpmic7280`, `qcipcc8280`, `qcglink7280`, `qcsubsys7280`, `qcpdsr`, `qcipcrouter7280`, `qcwlan7180`, `qcbt7180`, plus 10 stock WHQL Qualcomm packages (GPIO, SPMI, PMIC GPIO, GPI, SPI12, UART9, RPEN, PMIC GLINK, Battery, BT VSC).
- **Automated Tiny11 ARM64 RAMdisk & USB-To-Go Builder**: Patches `BCD` (`TestSigning=1`, `NoIntegrityChecks=1`), injects all compiled open-source + patched Qualcomm drivers, public test-signing cert, and staged `X:\garnet\garnet_init.cmd` bring-up scripts into `boot.wim` and creates a bootable FAT32 EFI image (`out/garnet-tiny11-winpe.img`).

## Repository Layout
```text
acpi/Platforms/Xiaomi/garnet/
  DSDT_G89_FT3683.{dsl,aml}     # G89 USB Host + Wi-Fi/BT/Battery/MiniPEP + FT3683G + GPU0
  DSDT_G89_GT9916R.{dsl,aml}    # G89 USB Host + Wi-Fi/BT/Battery/MiniPEP + GT9916R + GPU0
  DSDT_Safe.{asl,aml}           # Minimal fallback DSDT
drivers/
  minipep/                      # MiniPEP KMDF driver (ACPI\GRNT0001)
  ft3683touch/                  # FocalTech FT3683G SPI touch KMDF driver (ACPI\FTTS3683)
  gt9916rtouch/                 # Goodix GT9916R Berlin-D SPI touch KMDF driver (ACPI\GTX09916)
  garnet-disp/                  # Route R2 safe WDDM KMDOD display driver (ACPI\QCOM0710)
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

## Build Everything From Scratch on Linux
```sh
# 1. Set up Linux ARM64 WDK/SDK cross-toolchain & compile all 8 open-source drivers
./tools/kmdf_toolchain/setup.sh
./drivers/build_all.sh

# 2. Fetch & patch the Qualcomm garnet driver kit (16 ready packages + Wi-Fi/BT recipes)
python3 tools/qc-drivers/build.py --out-dir ../garnet-drivers/scarpy-kit

# 3. Build G89 UEFI RAM-boot images (requires Project-Silicium/Mu-Silicium checkout)
./scripts/apply_and_build.sh ../Mu-Silicium all

# 4. Build patched Tiny11 ARM64 WinPE RAMdisk image (zero internal flash!)
./scripts/build_tiny11_ramdisk.sh "/path/to/tiny11a64 r1.iso"
```

## Booting on Xiaomi `garnet` (Non-Destructive)
1. Flash `out/garnet-tiny11-winpe.img` to a USB drive (or deploy full Tiny11 Windows-To-Go via `sudo ./scripts/deploy_tiny11_usb.sh /dev/sdX "/path/to/tiny11a64 r1.iso"`).
2. Reboot phone into Fastboot (`Vol-` + Power) and boot UEFI into **RAM only**:
   ```sh
   # If your unit has a FocalTech FT3683G panel (Tianma / Visionox):
   fastboot boot out/Mu-garnet-g89-ft3683.img

   # If your unit has a Goodix GT9916R panel (CSOT):
   fastboot boot out/Mu-garnet-g89-gt9916r.img
   ```
3. Immediately connect your USB-C OTG drive/hub -> UEFI boots `efi/boot/bootaa64.efi` -> Tiny11 ARM64 WinPE loads into RAM and runs `X:\garnet\garnet_init.cmd`.
4. To return to Android at any time, simply reboot the phone — Android and `userdata` are untouched.

## Verification Status
- **Verified on Linux build host:** All 8 open-source ARM64 `.sys` drivers compile cleanly with `clang-cl` + `lld-link` (`IMAGE_FILE_MACHINE_ARM64`, `IMAGE_SUBSYSTEM_NATIVE`, Authenticode SHA-256 verified via `sbverify`); all ACPI tables compile with 0 errors (`iasl 20260930`); both G89 UEFI images pass Project Mu PostBuild validation (`0051 Images Verified`); `boot.wim` passes `wimlib-imagex verify`; `garnet-tiny11-winpe.img` verified via `mdir`.
- **Hardware-proven upstream (`Scarpy19/garnet-woa`):** G89 UEFI USB Host, `minipep.sys`, `Ft3683Touch.sys`, patched Qualcomm PMIC/Battery/BT/Wi-Fi/SPI/GPIO stack.
- **Requires live on-device testing:** `Gt9916rTouch.sys` (CSOT units), `GarnetDisp.sys` (Route R2 KMDOD), and `Adreno710.sys` (Route R4 experimental GMU/SQE bring-up — safely gated behind `EnableGmu3DBringup=0` by default).

See [`NOTICE.md`](NOTICE.md) for full third-party attribution and licensing details.
