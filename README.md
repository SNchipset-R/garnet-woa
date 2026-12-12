# garnet-woa

Windows on ARM (WoA) UEFI + minimal ACPI bring-up for **Xiaomi Redmi Note 13 Pro 5G / POCO X6 5G (`garnet`)** powered by Qualcomm **Snapdragon 7s Gen 2 (`SM7435` / `Netrani` / `parrot`)**, built on top of [Project-Silicium/Mu-Silicium](https://github.com/Project-Silicium/Mu-Silicium).

## What's Included

- `acpi/Silicon/Qualcomm/Netrani/` — Minimal SM7435 ACPI tables derived from `garnet.dts`:
  - `APIC.dsl` / `APIC.aml` — MADT with GICv3 Distributor (`0x17200000`) and 8× GICv3 Redistributors (`0x17260000..0x17340000`, stride `0x20000`), 4× Cortex-A55 + 4× Cortex-A78
  - `GTDT.dsl` / `GTDT.aml` — ARMv8 Generic Timer + memory-mapped GT Block (`0x17420000`)
  - `FACP.dsl` / `FACP.aml` — Hardware-Reduced ACPI, Low Power S0 Idle, PSCI 1.0 (SMC)
- `acpi/Platforms/Xiaomi/garnet/` — Device-specific ACPI package:
  - `DSDT.asl` / `DSDT.aml` — Minimal 8-CPU (`CPU0`..`CPU7`, `ACPI0007`) DSDT
  - `AcpiTables.inf` — EDK2/Project Mu ACPI table module
- `patches/garnetPkg-enable-acpi.patch` — Enables `AcpiTableDxe`, `AcpiPlatformDxe`, and `garnet/AcpiTables.inf` in `Mu-Silicium`
- `scripts/apply_and_build.sh` — Recompiles `.dsl`/`.asl` with `iasl`, syncs into `../Mu-Silicium`, and builds `Mu-garnet.img`

## Build & Safe Test (`fastboot boot`)

```bash
./scripts/apply_and_build.sh
```

Then boot into Fastboot on your `garnet` device and test **non-destructively** (RAM-only, no internal flash writes):

```bash
fastboot boot ../Mu-Silicium/Mu-garnet.img
```

> Hold Power for ~10s at any time to reboot back into Android.

## Roadmap

- [x] Baseline `Mu-Silicium` UEFI build for `garnet`
- [x] Minimal SM7435 (`Netrani`) ACPI tables (`APIC`, `GTDT`, `FACP`, `DSDT`)
- [x] `Mu-garnet.img` built with ACPI enabled
- [ ] Verify UEFI + ACPI boot on hardware via `fastboot boot`
- [ ] Enable UEFI USB Host / test WinPE (`boot.wim`) RAMdisk boot
- [ ] Expand DSDT (UFS, USB, I2C touch, display, PMIC) for Windows 11 / Tiny11 ARM64
