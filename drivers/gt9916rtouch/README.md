# Gt9916rTouch (Goodix GT9916R SPI Touch Driver for Xiaomi `garnet`)

Clean-room MIT KMDF 1.15 ARM64 HID minidriver for Xiaomi Redmi Note 13 Pro 5G / POCO X6 5G (`garnet`, `SM7435`) units equipped with the CSOT / **Goodix GT9916R (Berlin-D)** SPI touchscreen panel.

## Hardware Target
- **ACPI Hardware ID:** `ACPI\GTX09916` (also matches `ACPI\GDIX9916`)
- **SPI Controller:** `\_SB.SP12` (`QUP_1_SE_3` at `0x00A8C000`, `qcspi8380.sys`, **`SpiSerialBus` V1**)
- **Interrupt:** TLMM GPIO 98 (`0x62`)
- **Reset:** TLMM GPIO 96 (`0x60`)
- **Resolution:** `1220 x 2712` (`10`-finger multi-touch Windows Precision HID descriptor)

## Features & Safety Guards
- Bounded `100 ms` `IOCTL_SPB_FULL_DUPLEX` transfers (compatible with `qcspi8380.sys`).
- Goodix Berlin-D `0xF1` read (3 dummy bytes by default, configurable via `SpiDummyBytes`) and `0xF0` write framing.
- Dynamic `touch_data_addr` probe from `0x10070` with `0x10308` fallback and registry override (`TouchDataAddr`).
- Safe inert mode if chip probe fails (prevents boot hangs or IRQ storms on FocalTech FT3683G units).
- `1000 IRQ/s` storm guard with deferred work-item masking.

## Build
```sh
./build.sh
```
Produces `Gt9916rTouch.sys` (ARM64 Native, KMDF 1.15).
