# garnet-woa

Windows 11 / Tiny11 on ARM64 (WoA) UEFI, full SM7435 ACPI suite, driver pack, and WinPE RAMdisk toolkit for **Xiaomi Redmi Note 13 Pro 5G / POCO X6 5G (`garnet`)** — Qualcomm **Snapdragon 7s Gen 2 (`SM7435` / `Netrani` / `parrot`)**, built on [Project-Silicium/Mu-Silicium](https://github.com/Project-Silicium/Mu-Silicium).

## What's Built

### 1. SM7435 (`Netrani`) & `garnet` ACPI Table Suite (`acpi/`)
Every MMIO register, interrupt GSIV, and GPIO pin is derived directly from `Resources/DTBs/garnet.dts`:

* **`acpi/Silicon/Qualcomm/Netrani/`**
  * `APIC.dsl` / `APIC.aml` — MADT v5: GICv3 Distributor (`0x17200000`) + 8× GICv3 Redistributors (`0x17260000..0x17340000`, stride `0x20000`), 4× Cortex-A55 + 4× Cortex-A78
  * `GTDT.dsl` / `GTDT.aml` — ARMv8 Generic Timer + memory-mapped GT Block (`0x17420000`)
  * `FACP.dsl` / `FACP.aml` — Hardware-Reduced ACPI v6, Low Power S0 Idle, PSCI 1.0 (SMC)
  * `PPTT.dsl` / `PPTT.aml` — 8-core Processor Properties Topology Table (L1/L2/L3 hierarchy)
  * `DBG2.dsl` / `DBG2.aml` — QUPv3_0 SE3 GENI Console UART (`0x0098C000`) + USB3 DWC3 (`0x0A600000`)
* **`acpi/Platforms/Xiaomi/garnet/`**
  * `DSDT_Safe.asl` / `DSDT_Safe.aml` — **Safe Boot Profile**: `CPU0..CPU7` + `UFS0` (`QCOM24A5`, `_CCA=1` with `IortDtDxe`) + `URS0`/`USB0`/`UFN0` (`PNP0CA1` / `QCOM0A8B` inbox Synopsys USB3 Dual-Role)
  * `DSDT_Full.asl` / `DSDT_Full.aml` — **Full Hardware Bring-up Profile**: Safe profile **plus** TLMM GPIO (`GIO0`), QUPv3 GPI DMA (`QGP0`/`QGP1`), QUPv3 SPI3 (`SPI3` @ `0x00A8C000`), **Goodix GT9916R SPI Touchscreen (`TSC0` / `ACPI\GTX09916`, IRQ GPIO 98, 1220×2712)**, 5× active QUPv3 I2C buses, Console & BT UARTs (`UARD`/`UAR5` + `BTH0`), SPMI/PMIC/PMIC-GPIO/RTC (`PRTC`), Side Buttons (`BTNS` / `ACPI0011`), and Qualcomm IPC/SCM/ABD/GLink/TFTP/BAM core bus
  * `AcpiTables.inf` — Project Mu / EDK2 ACPI table package

### 2. Driver Compatibility Pack (`drivers/README.md` & `scripts/fetch_drivers.sh`)
Automatically fetches and extracts **32 official Microsoft WHQL-signed Qualcomm ARM64 driver CABs** (`SC7280` + `SC8280` Reference Drivers) plus the **Goodix GT9916R SPI Touchscreen ARM64 driver** (`ACPI\GTX09916`, calibrated for `1220×2712`). See [drivers/README.md](drivers/README.md) for the complete hardware-to-driver matrix.

### 3. Automated Build, BCD Patching & Tiny11 RAMdisk Scripts (`scripts/`)
* `scripts/apply_and_build.sh [safe|full|both]` — Compiles all ACPI tables with `iasl`, enables ACPI in `Mu-Silicium`, and builds **both** `out/Mu-garnet-safe.img` and `out/Mu-garnet-full.img`
* `scripts/fetch_drivers.sh` — Downloads & extracts all WHQL Qualcomm + Goodix GT9916R ARM64 drivers
* `scripts/patch_bcd.py` — Checksum-verified in-place Windows BCD Registry Hive patcher (`TestSigning=1`, `NoIntegrityChecks=1`)
* `scripts/build_tiny11_ramdisk.sh` — Patches BCD, injects all `garnet` drivers + staged `winpeshl.ini` / `garnet_init.cmd` / `1220x2712` touch reg / Win11 bypasses into `boot.wim`, and builds a ready-to-boot FAT32 EFI image (`out/garnet-tiny11-winpe.img`)
* `scripts/deploy_tiny11_usb.sh` — Deploys full **Tiny11 ARM64 Windows-To-Go** onto a USB-C drive (0 writes to phone `userdata`)

---

## Quick Start (100% Non-Destructive — Never Touches `userdata`)

### 1. Build Both UEFI Images
```bash
./scripts/apply_and_build.sh both
```
Produces:
* `out/Mu-garnet-safe.img` — Start here first (inbox UFS + USB3 + SimpleFB 1220×2712)
* `out/Mu-garnet-full.img` — Full ACPI (adds TLMM GPIO, SPI3, Goodix GT9916R Touch, I2C, UART, SPMI/PMIC, Side Buttons, IPC)

### 2. Fetch Drivers & Build Tiny11 WinPE RAMdisk Image
```bash
./scripts/fetch_drivers.sh
./scripts/build_tiny11_ramdisk.sh "/path/to/tiny11a64 r1.iso"
```
Produces `out/garnet-tiny11-winpe.img` (ready to write to any FAT32 USB-C OTG drive: `sudo dd if=out/garnet-tiny11-winpe.img of=/dev/sdX1 bs=4M status=progress`, or copy the extracted `efi/`, `boot/`, `sources/` folders to a FAT32 drive).

### 3. Safe `fastboot boot` Test
```bash
# Step 1: Verify UEFI + Safe ACPI boots cleanly (RAM-only, zero flash writes)
fastboot boot out/Mu-garnet-safe.img

# Step 2: Test Full ACPI (Touchscreen, GPIO, SPI, I2C, PMIC, Buttons)
fastboot boot out/Mu-garnet-full.img
```
> Hold **Power** for ~10 seconds at any time to reboot straight back into Android.

### 4. Full Tiny11 ARM64 on USB-C (Zero Internal Repartitioning)
```bash
sudo ./scripts/deploy_tiny11_usb.sh /dev/sdX "/path/to/tiny11a64 r1.iso"
```

---

## Status

- [x] Baseline `Mu-Silicium` UEFI build for `garnet` (`SM7435` / `Netrani`)
- [x] Full 7-table SM7435 ACPI suite (`APIC`, `GTDT`, `FACP`, `PPTT`, `DBG2`, `SSDT`, `DSDT_Safe` + `DSDT_Full`)
- [x] Dual UEFI boot images (`Mu-garnet-safe.img` + `Mu-garnet-full.img`, post-build validated)
- [x] 32 Microsoft WHQL-signed Qualcomm ARM64 CABs + Goodix GT9916R SPI touch driver (`1220×2712`)
- [x] Patched BCD (`TestSigning=1`, `NoIntegrityChecks=1`) + injected WinPE RAMdisk (`garnet-tiny11-winpe.img`, SHA-1 verified)
- [x] Full Tiny11 ARM64 USB-To-Go deploy script (`deploy_tiny11_usb.sh`)
- [ ] On-device hardware boot verification & live `X:\garnet\boot.log` driver tuning
- [ ] Adreno 710 (Gen 7.3.0) WDDM GPU acceleration (currently uses Microsoft Basic Display over UEFI SimpleFB GOP)
