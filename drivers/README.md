# garnet (SM7435 / Netrani) Windows 11 ARM64 Driver Matrix

Every hardware address, IRQ, and GPIO in our ACPI tables is verified directly against `Resources/DTBs/garnet.dts` and paired with Microsoft inbox ARM64 drivers, official Microsoft WHQL-signed Qualcomm SC7280/SC8280 Reference Drivers, and the Goodix GT9916R SPI touchscreen driver.

Run `./scripts/fetch_drivers.sh` to download and extract all external CAB/ZIP drivers automatically.

## Driver Compatibility Matrix

| Hardware (`garnet.dts`) | Address / IRQ / Pins | ACPI Device & `_HID` | Driver Package | Signature | Profile |
|---|---|---|---|---|---|
| 8× Kryo CPUs (4× A55 + 4× A78) | MPIDR `0x000..0x700` | `CPU0..CPU7` (`ACPI0007`) + `APIC` + `PPTT` | Windows Inbox | Microsoft | Safe & Full |
| ARMv8 Generic Timer + GT Block | `0x17420000`, IRQs `0x1B..0x1E`, `0x26`/`0x28` | `GTDT` | Windows Inbox | Microsoft | Safe & Full |
| Display Framebuffer (1220×2712) | UEFI SimpleFB GOP `0xB8000000` | UEFI GOP | Microsoft Basic Display | Microsoft | Safe & Full |
| **UFS Storage (`ufshc@1d84000`)** | `0x01D84000`, IRQ `0x129`, `_CCA=1` (`IortDtDxe`) | `UFS0` (`ACPI\QCOM24A5`) | `storufs.sys` (Inbox) | Microsoft | Safe & Full |
| **USB 3.0 Dual-Role (`ssusb@a600000`)** | `0x0A600000`, IRQs `0xA5`,`0xA2`,`0x211`,`0x20F`,`0x20E` | `URS0` (`QCOM0A8B` / `PNP0CA1` / `QCOMFFE1`) | `urssynopsys.sys` + `usbxhci.sys` + `QcXhciFilter7280` + `QcUsbFnSsFilter7280` + `qcursext` | Microsoft WHQL | Safe & Full |
| **TLMM GPIO (`pinctrl@f000000`)** | `0x0F100000`, IRQ `0xF0`, 142 pins (`0x8E`) | `GIO0` (`ACPI\QCOM0A0C`) | `qcgpio7280.cab` | Microsoft WHQL | Full |
| **QUPv3 GPI DMA 0 & 1** | `0x00904000` (`0x114`/`0x115`), `0x00A04000` (`0x137`/`0x138`) | `QGP0`, `QGP1` (`ACPI\QCOM0A88`) | `qcgpi7280.cab` | Microsoft WHQL | Full |
| **QUPv3 SPI3 (`spi@a8c000`)** | `0x00A8C000`, IRQ `0x184` | `SPI3` (`ACPI\QCOM060E`) | `qcspi8280.cab` | Microsoft WHQL | Full |
| **Touchscreen (`goodix,n16-9916r-spi`)** | SPI3 @ 12 MHz, IRQ GPIO 98 (`0x62`), 1220×2712 | `TSC0` (`ACPI\GTX09916`) | `NikkaGames/GT9916R-Windows-driver` + 1220×2712 reg | Test-Signed | Full |
| **QUPv3 I2C Buses (5 active)** | `0x988000`, `0x990000`, `0x994000`, `0xA80000`, `0xA84000` | `I2C2/4/5`, `IC08/09` (`ACPI\QCOM0A10`) | `qci2c7280.cab` | Microsoft WHQL | Full |
| **QUPv3 UARTs (Debug + BT)** | `0x0098C000` (`0x27C`), `0x00A94000` (`0x186`) | `UARD`, `UAR5` (`ACPI\QCOM0A16`) | `qcuart7280.cab` | Microsoft WHQL | Full |
| **SPMI + PMIC + RTC + Buttons** | `0x0C400000` (PMK8350 / PM6450 / PM8350B) | `SPMI`, `PMIC`, `PM01`, `PMAP`, `PRTC` (`ACPI000E`), `BTNS` (`ACPI0011`) | `qcspmi7280`, `qcpmic7280`, `QcPmicApps7280`, `qcpmicgpio7280`, `QcPmicGlink8280`, `hidinterrupt.sys` | Microsoft WHQL | Full |
| **Core IPC / SCM / ABD / BAM** | `0x01DC4000`, `0x03304000`, IPCC `0x105` | `ABD`, `SCM0`, `SOCP`, `IPCC`, `RPEN`, `GLNK`, `IPC0`, `TFTP`, `BAM1`, `BAM5` | `qcabd`, `qcscm`, `QcSOCPartition`, `qcipcc7280`, `qcrpen`, `qcglink7280`, `qcipcrouter7280`, `QcTftpKmdf`, `qckmbam7280` | Microsoft WHQL | Full |
| **Bluetooth HS-UART (Experimental)** | `UAR5` (`0x00A94000`) | `BTH0` (`ACPI\QCOM0A6B`) | `qcbtfmuart_hsp7280.cab` + `qcbtaddvscregistry7280.cab` | Microsoft WHQL | Connectivity (Opt-in) |
| **WPSS Wi-Fi (Experimental)** | `qcom,icnss@22800000` | Requires SM7435 PIL/WPSS firmware | `qcpil`, `qcpdsr`, `qcsubsys7280`, `qcwlan7280` | Microsoft WHQL | Connectivity (Opt-in) |
| **Adreno 710 GPU (3D Accel)** | `0x03D00000` (Gen 7.3.0) | Not enabled (uses SimpleFB GOP) | No public Adreno 710 WDDM driver yet | N/A | Uses Basic Display |
| **Qualcomm PEP (`qcpep.wd7280`)** | SoC clock/power rails | Intentionally excluded from default DSDT | `qcpep.wd7280.cab` (Experimental only) | Microsoft WHQL | Experimental (Opt-in) |

## Notes on Boot Safety
* **Start with `Mu-garnet-safe.img`** first: uses only inbox Windows drivers (`storufs`, `urssynopsys`, `usbxhci`, `BasicDisplay`).
* **Then test `Mu-garnet-full.img`**: adds GPIO, QUPv3 SPI/I2C/UART, Goodix GT9916R touchscreen, SPMI/PMIC/RTC, Side Buttons, and Qualcomm IPC stack.
* **Drivers in WinPE are loaded via `X:\garnet\garnet_init.cmd` (`drvload`)** rather than forced at early kernel boot, so you always reach the screen and see live per-driver load status in `X:\garnet\boot.log`.
