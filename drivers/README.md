# Xiaomi `garnet` (SM7435 / Netrani) ARM64 Windows Driver Suite

All open-source ARM64 kernel drivers in this directory cross-compile directly on Linux using `clang-cl` + `lld-link` + `llvm-rc` against the Microsoft WDK 10.0.26100.1 ARM64 + SDK CPP NuGet packages (no Windows VM required).

## Quick Build (All 8 Open-Source ARM64 `.sys` Drivers)
```sh
# 1. One-time WDK/SDK setup on Linux (~175 MB extracted)
./tools/kmdf_toolchain/setup.sh

# 2. Build all 8 open-source ARM64 drivers
./drivers/build_all.sh
```

## Included Open-Source ARM64 Drivers

| Driver | Directory | ACPI HWID | Framework / Entry | Status & Notes |
|---|---|---|---|---|
| **MiniPEP** | [`minipep/`](minipep/) | `ACPI\GRNT0001` | KMDF 1.15 (`FxDriverEntry`) | Hardware-proven on `garnet` (enables SPI12, BT 3 Mbaud, Wi-Fi, Battery, S0) |
| **FocalTech FT3683G Touch** | [`ft3683touch/`](ft3683touch/) | `ACPI\FTTS3683` | KMDF 1.15 HID (`FxDriverEntry`) | Hardware-proven 10-point SPI touch (`1220x2712`, `SpiSerialBus` V1, IRQ storm guard) |
| **Goodix GT9916R Touch** | [`gt9916rtouch/`](gt9916rtouch/) | `ACPI\GTX09916`, `ACPI\GDIX9916` | KMDF 1.15 HID (`FxDriverEntry`) | Clean-room MIT Berlin-D SPI touch for CSOT-panel `garnet` (`1220x2712`, `SpiSerialBus` V1, safe inert fallback; needs on-device test) |
| **GarnetDisp (GPU Route R2)** | [`garnet-disp/`](garnet-disp/) | `ACPI\QCOM0710`, `ACPI\GRNT0710` | WDDM KMDOD (`DxgkInitializeDisplayOnlyDriver`) | Safe native WDDM display-only driver preserving UEFI GOP `0xB8000000` (`1220x2712`), rotation, dirty-rect blitting, BSOD `SystemDisplayWrite`, read-only GPUCC/cmd-db Escape (compiled & verified; needs on-device test) |
| **Adreno710 (GPU Route R4)** | [`adreno710-kmd/`](adreno710-kmd/) | `ACPI\QCOM0710`, `ACPI\GRNT0710` | Full WDDM KMD (`DxgkInitialize`) | Clean-room MIT SM7435 Adreno 710 (`0x07010000`, `GEN7_3_0`) KMD with SMEM `cmd-db` ARC/BCM decoder, `gmu_gen70000.bin` 4-block loader, GPU-local RSCC/PDC, 3-queue HFI v2.1.0, `a710_sqe.fw` CP ringbuffer. **Defaults to `EnableGmu3DBringup=0` (safe GOP mode)**; strictly zero APPS RPMh TCS access (experimental; needs on-device test) |
| **GPUCC Probe** | [`garnet-gpuccprobe/`](garnet-gpuccprobe/) | Service (`\Device\GarnetGpucc`) | WDM (`DriverEntry`) | Read-only GPUCC `0x03D90000` CX GDSCR / HW_STATUS probe |
| **CMD-DB Probe** | [`garnet-cmddbprobe/`](garnet-cmddbprobe/) | Service (`\Device\GarnetCmddb`) | WDM (`DriverEntry`) | Read-only SMEM `cmd-db` `0x80860000` dump probe |
| **AMSS Stats** | [`garnet-amssstats/`](garnet-amssstats/) | Service (`\Device\AMSSStats`) | WDM (`DriverEntry`) | Read-only SMEM/AMSS diagnostic stats probe |

## Patched Qualcomm Driver Kit (Wi-Fi, BT, Battery, PMIC, SPI, GPIO, UART)
Proprietary Qualcomm drivers are **not** stored in git. Build the complete SHA-256 verified kit locally using `Scarpy19`'s deterministic builder:
```sh
python3 tools/qc-drivers/build.py --out-dir ../garnet-drivers/scarpy-kit
```
To include Wi-Fi (`qcwlan7180`) and Bluetooth (`qcbt7180`), supply `bd_n16g.bin`/`bdwlan.bin` and `crnv32.bin`/`crnv32u.bin` extracted from your own phone's `/vendor/firmware_mnt`:
```sh
python3 tools/qc-drivers/build.py --firmware-dir /path/to/garnet-vendor-fw --out-dir ../garnet-drivers/scarpy-kit
```
