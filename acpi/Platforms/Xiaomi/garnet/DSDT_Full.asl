/*
 * Full Hardware Bring-up DSDT for Xiaomi garnet (Redmi Note 13 Pro 5G / POCO X6 5G)
 * SoC: Qualcomm Snapdragon 7s Gen 2 (SM7435 / Netrani / parrot)
 *
 * Every MMIO base, size, IRQ, and GPIO pin is derived directly from Resources/DTBs/garnet.dts
 * and mapped to official Microsoft WHQL-signed Qualcomm SC7280/SC8280 + Windows inbox drivers
 * plus Goodix GT9916R SPI Touchscreen driver (ACPI\GTX09916).
 *
 * Devices exposed:
 *   CPU0..CPU7   - ACPI0007 (4x Cortex-A55 + 4x Cortex-A78)
 *   UFS0         - QCOM24A5 (ufshc@1d84000, IRQ 0x129, _CCA=1 -> inbox storufs.sys)
 *   URS0/USB0/UFN0 - QCOM0A8B / PNP0CA1 / QCOMFFE1 (ssusb@a600000 -> inbox urssynopsys/usbxhci + QcXhciFilter7280)
 *   GIO0         - QCOM0A0C (TLMM pinctrl@f100000, IRQ 0xF0 -> qcgpio7280.cab)
 *   QGP0, QGP1   - QCOM0A88 (QUPv3 GPI DMA 0x904000 & 0xA04000 -> qcgpi7280.cab)
 *   SPI3         - QCOM060E (QUP_1_SE_3 spi@a8c000, IRQ 0x184 -> qcspi8280.cab)
 *   TSC0         - GTX09916 (Goodix GT9916R SPI Touch on SPI3 @ 12MHz, IRQ GPIO 98 -> goodix9916r.sys)
 *   I2C2/4/5/8/9 - QCOM0A10 (Active QUPv3 GENI I2C buses -> qci2c7280.cab)
 *   UARD, UAR5   - QCOM0A16 (Console UART 0x98C000 & BT HS-UART 0xA94000 -> qcuart7280.cab)
 *   BTH0         - QCOM0A6B (Bluetooth UART Transport on UAR5 -> qcbtfmuart_hsp7280.cab)
 *   ABD          - QCOM0427 (ACPI Bridge Device -> qcabd.cab)
 *   SCM0         - QCOM04DD (Secure Channel Manager -> qcscm.cab)
 *   SPMI         - QCOM0A0B / PNP0CA2 (spmi@c400000 -> qcspmi7280.cab)
 *   PMIC/PM01/PMAP/PRTC/PMGK - PMIC, PMIC GPIO, RTC (ACPI000E), PMIC GLink
 *   BTNS         - ACPI0011 (Power / VolUp / VolDown side buttons -> inbox hidinterrupt.sys)
 *   IPCC/RPEN/GLNK/IPC0/TFTP/SOCP - Qualcomm IPC / GLink / Subsys core bus
 *   BAM1, BAM5   - QCOM0A0A (Crypto BAM 0x1DC4000 & Slimbus BAM 0x3304000 -> qckmbam7280.cab)
 */
DefinitionBlock ("DSDT.aml", "DSDT", 2, "QCOMM ", "SM7435  ", 3)
{
    Scope (\_SB)
    {
        Name (PSUB, "MTP07280")
        Name (SOID, 0xFFFFFFFF)
        Name (STOR, 0x00000001)
        Name (EMUL, 0xFFFFFFFF)
        Name (SKUV, Zero)

        // =====================================================================
        // 8x Kryo CPUs (4x Cortex-A55 + 4x Cortex-A78)
        // =====================================================================
        Device (CPU0) { Name (_HID, "ACPI0007") Name (_UID, 0) Method (_STA, 0, NotSerialized) { Return (0x0F) } }
        Device (CPU1) { Name (_HID, "ACPI0007") Name (_UID, 1) Method (_STA, 0, NotSerialized) { Return (0x0F) } }
        Device (CPU2) { Name (_HID, "ACPI0007") Name (_UID, 2) Method (_STA, 0, NotSerialized) { Return (0x0F) } }
        Device (CPU3) { Name (_HID, "ACPI0007") Name (_UID, 3) Method (_STA, 0, NotSerialized) { Return (0x0F) } }
        Device (CPU4) { Name (_HID, "ACPI0007") Name (_UID, 4) Method (_STA, 0, NotSerialized) { Return (0x0F) } }
        Device (CPU5) { Name (_HID, "ACPI0007") Name (_UID, 5) Method (_STA, 0, NotSerialized) { Return (0x0F) } }
        Device (CPU6) { Name (_HID, "ACPI0007") Name (_UID, 6) Method (_STA, 0, NotSerialized) { Return (0x0F) } }
        Device (CPU7) { Name (_HID, "ACPI0007") Name (_UID, 7) Method (_STA, 0, NotSerialized) { Return (0x0F) } }

        // =====================================================================
        // UFS Host Controller (garnet.dts: ufshc@1d84000, SPI 0x109 -> GSIV 0x129)
        // =====================================================================
        Device (UFS0)
        {
            Alias (\_SB.EMUL, EMUL)
            Name (_HID, "QCOM24A5")
            Name (_UID, 0)
            Name (_CCA, 1)

            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x01D84000, 0x0001C000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 0x00000129 }
            })

            Method (_SUB, 0, NotSerialized) { Return (\_SB.PSUB) }
            Method (_STA, 0, NotSerialized) { Return (0x0F) }

            Device (DEV0)
            {
                Name (_ADR, 8)
                Name (_RMV, 0)
            }
        }

        // =====================================================================
        // ACPI Bridge Device & Secure Channel Manager
        // =====================================================================
        Device (ABD)
        {
            Name (_HID, "QCOM0427")
            Name (_UID, 0)
            Name (AVBL, 0)

            OperationRegion (ROP1, GenericSerialBus, 0x00000000, 0x00000100)

            Method (_REG, 2, NotSerialized)
            {
                If (Arg0 == 9)
                {
                    AVBL = Arg1
                }
            }

            Method (_SUB, 0, NotSerialized) { Return (\_SB.PSUB) }
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        Device (SCM0)
        {
            Name (_HID, "QCOM04DD")
            Name (_UID, 0)

            Method (_SUB, 0, NotSerialized) { Return (\_SB.PSUB) }
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        Device (SOCP)
        {
            Name (_HID, "QCOM06DD")
            Name (_UID, 0)

            Method (_SUB, 0, NotSerialized) { Return (\_SB.PSUB) }
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        // =====================================================================
        // TLMM GPIO Controller (garnet.dts: pinctrl@f000000, SPI 0xD0 -> GSIV 0xF0)
        // Driver: qcgpio7280.cab (ACPI\QCOM0A0C)
        // =====================================================================
        Device (GIO0)
        {
            Name (_HID, "QCOM0A0C")
            Name (_UID, 0)
            Alias (\_SB.PSUB, _SUB)

            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x0F100000, 0x00300000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Shared, ,, ) { 0x000000F0 }
                Interrupt (ResourceConsumer, Level, ActiveHigh, Shared, ,, ) { 0x000000F0 }
                Interrupt (ResourceConsumer, Level, ActiveHigh, Shared, ,, ) { 0x000000F0 }
            })

            Method (OFNI, 0, NotSerialized)
            {
                // Total TLMM GPIO count on SM7435 (parrot): 142 (0x008E)
                Return (Buffer (0x02) { 0x8E, 0x00 })
            }

            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        // =====================================================================
        // QUPv3 GPI DMA Engines (garnet.dts: gpi-dma@900000 & gpi-dma@a00000)
        // Driver: qcgpi7280.cab (ACPI\QCOM0A88)
        // =====================================================================
        Device (QGP0)
        {
            Name (_HID, "QCOM0A88")
            Alias (\_SB.PSUB, _SUB)
            Name (_UID, 0)
            Name (_CCA, 0)

            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x00904000, 0x00050000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 0x00000114 }
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 0x00000115 }
            })

            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        Device (QGP1)
        {
            Name (_HID, "QCOM0A88")
            Alias (\_SB.PSUB, _SUB)
            Name (_UID, 1)
            Name (_CCA, 0)

            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x00A04000, 0x00050000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 0x00000137 }
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 0x00000138 }
            })

            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        // =====================================================================
        // QUPv3 SPI Controller for Touchscreen (garnet.dts: spi@a8c000, QUP_1_SE_3)
        // IRQ: SPI 0x164 -> GSIV 0x184
        // Driver: qcspi8280.cab (ACPI\QCOM060E)
        // =====================================================================
        Device (SPI3)
        {
            Name (_HID, "QCOM060E")
            Alias (\_SB.PSUB, _SUB)
            Name (_UID, 11)
            Name (_DEP, Package (0x01) { \_SB.QGP1 })
            Name (_CCA, 0)
            Name (_STR, Unicode ("QUP_1_SE_3"))

            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x00A8C000, 0x00004000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 0x00000184 }
            })

            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        // =====================================================================
        // Goodix GT9916R SPI Touchscreen (garnet.dts: n16-touch@0 on spi@a8c000)
        //   SPI max freq: 12 MHz (0x00B71B00)
        //   IRQ GPIO:     TLMM GPIO 98 (0x0062), ActiveLow
        //   Panel:        1220 x 2712 (0x4C4 x 0xA98)
        // Driver: goodix9916r.sys (ACPI\GTX09916)
        // =====================================================================
        Device (TSC0)
        {
            Name (_HID, "GTX09916")
            Alias (\_SB.PSUB, _SUB)
            Name (_UID, 0)
            Name (_DEP, Package (0x02)
            {
                \_SB.GIO0,
                \_SB.SPI3
            })

            Name (_CRS, ResourceTemplate ()
            {
                SpiSerialBusV2 (
                    0x0000,
                    PolarityLow,
                    FourWireMode,
                    0x08,
                    ControllerInitiated,
                    0x00B71B00,
                    ClockPolarityLow,
                    ClockPhaseFirst,
                    "\\_SB.SPI3",
                    0x00,
                    ResourceConsumer,
                    ,
                    Exclusive,
                )
                GpioInt (
                    Edge,
                    ActiveLow,
                    ExclusiveAndWake,
                    PullUp,
                    0x0000,
                    "\\_SB.GIO0",
                    0x00,
                    ResourceConsumer,
                    ,
                )
                {
                    0x0062
                }
            })

            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        // =====================================================================
        // Active QUPv3 GENI I2C Buses (from garnet.dts)
        // Driver: qci2c7280.cab (ACPI\QCOM0A10)
        // =====================================================================
        Device (I2C2)
        {
            Name (_HID, "QCOM0A10")
            Alias (\_SB.PSUB, _SUB)
            Name (_UID, 2)
            Name (_DEP, Package (0x01) { \_SB.QGP0 })
            Name (_CCA, 0)
            Name (_STR, Unicode ("QUP_0_SE_2,Shared"))

            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x00988000, 0x00004000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 0x0000027B }
            })

            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        Device (I2C4)
        {
            Name (_HID, "QCOM0A10")
            Alias (\_SB.PSUB, _SUB)
            Name (_UID, 4)
            Name (_DEP, Package (0x01) { \_SB.QGP0 })
            Name (_CCA, 0)
            Name (_STR, Unicode ("QUP_0_SE_4"))

            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x00990000, 0x00004000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 0x0000027D }
            })

            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        Device (I2C5)
        {
            Name (_HID, "QCOM0A10")
            Alias (\_SB.PSUB, _SUB)
            Name (_UID, 5)
            Name (_DEP, Package (0x01) { \_SB.QGP0 })
            Name (_CCA, 0)
            Name (_STR, Unicode ("QUP_0_SE_5"))

            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x00994000, 0x00004000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 0x0000027E }
            })

            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        Device (IC08)
        {
            Name (_HID, "QCOM0A10")
            Alias (\_SB.PSUB, _SUB)
            Name (_UID, 8)
            Name (_DEP, Package (0x01) { \_SB.QGP1 })
            Name (_CCA, 0)
            Name (_STR, Unicode ("QUP_1_SE_0"))

            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x00A80000, 0x00004000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 0x00000181 }
            })

            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        Device (IC09)
        {
            Name (_HID, "QCOM0A10")
            Alias (\_SB.PSUB, _SUB)
            Name (_UID, 9)
            Name (_DEP, Package (0x01) { \_SB.QGP1 })
            Name (_CCA, 0)
            Name (_STR, Unicode ("QUP_1_SE_1"))

            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x00A84000, 0x00004000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 0x00000182 }
            })

            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        // =====================================================================
        // QUPv3 UARTs (Debug Console UART 0x98C000 & Bluetooth HS-UART 0xA94000)
        // Driver: qcuart7280.cab (ACPI\QCOM0A16)
        // =====================================================================
        Device (UARD)
        {
            Name (_HID, "QCOM0A16")
            Alias (\_SB.PSUB, _SUB)
            Name (_UID, 3)
            Name (_CCA, 0)
            Name (_STR, Unicode ("QUP_0_SE_3,DBG"))

            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x0098C000, 0x00004000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 0x0000027C }
            })

            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        Device (UAR5)
        {
            Name (_HID, "QCOM0A16")
            Alias (\_SB.PSUB, _SUB)
            Name (_UID, 13)
            Name (_DEP, Package (0x01) { \_SB.GIO0 })
            Name (_CCA, 0)
            Name (_STR, Unicode ("QUP_1_SE_5,4W,BT"))

            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x00A94000, 0x00004000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 0x00000186 }
                GpioInt (Edge, ActiveLow, Exclusive, PullDown, 0x0000, "\\_SB.GIO0", 0x00, ResourceConsumer, , ) { 0x0011 }
            })

            Method (_STA, 0, NotSerialized) { Return (0x0B) }
        }

        Device (BTH0)
        {
            Name (_HID, "QCOM0A6B")
            Alias (\_SB.PSUB, _SUB)
            Name (_UID, 0)
            Name (_DEP, Package (0x02) { \_SB.UAR5, \_SB.GIO0 })

            Name (_CRS, ResourceTemplate ()
            {
                UartSerialBusV2 (
                    0x0001C200,
                    DataBitsEight,
                    StopBitsOne,
                    0xC0,
                    LittleEndian,
                    ParityTypeNone,
                    FlowControlHardware,
                    0x0010,
                    0x0010,
                    "\\_SB.UAR5",
                    0x00,
                    ResourceConsumer,
                    ,
                    Exclusive,
                )
            })

            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        // =====================================================================
        // SPMI Bus, PMIC Stack (PMK8350 / PM6450 / PM8350B), RTC, Side Buttons
        // =====================================================================
        Device (SPMI)
        {
            Name (_HID, "QCOM0A0B")
            Name (_CID, "PNP0CA2")
            Alias (\_SB.PSUB, _SUB)
            Name (_UID, 1)
            Name (_CCA, 0)

            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x0C400000, 0x00500000)
            })

            Name (CONF, Buffer ()
            {
                0x00, 0x01, 0x01, 0x01, 0xFF, 0x00, 0x02, 0x00,
                0x0A, 0x07, 0x04, 0x07, 0x01, 0xFF, 0x10, 0x01,
                0x00, 0x01, 0x0C, 0x40, 0x00, 0x00, 0x00, 0x50,
                0x00, 0x00
            })

            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        Device (PMIC)
        {
            Name (_HID, "QCOM0A2B")
            Name (_CID, "PNP0CA3")
            Alias (\_SB.PSUB, _SUB)
            Name (_DEP, Package () { \_SB.SPMI })

            Name (PMCF, Package ()
            {
                0x03,
                Package () { 0x00, 0x10 },  // PMK8350 (SID 0)
                Package () { 0x01, 0x10 },  // PM6450  (SID 1)
                Package () { 0x02, 0x10 }   // PM8350B (SID 2)
            })

            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        Device (PM01)
        {
            Name (_HID, "QCOM0A2D")
            Alias (\_SB.PSUB, _SUB)
            Name (_DEP, Package () { \_SB.PMIC })
            Name (_UID, 1)

            Name (_CRS, ResourceTemplate ()
            {
                Interrupt (ResourceConsumer, Level, ActiveHigh, Shared, ,, ) { 0x00000201 }
                Interrupt (ResourceConsumer, Level, ActiveHigh, Shared, ,, ) { 0x00000203 }
            })

            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        Device (PMAP)
        {
            Name (_HID, "QCOM0A2C")
            Alias (\_SB.PSUB, _SUB)
            Name (_DEP, Package () { \_SB.PMIC, \_SB.ABD, \_SB.SCM0 })

            Method (GEPT, 0, NotSerialized) { Return (0x02) }
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        Device (PRTC)
        {
            Name (_HID, "ACPI000E")
            Name (_DEP, Package () { \_SB.PMAP })
            Name (_GCP, 4)

            Field (\_SB.ABD.ROP1, BufferAcc, NoLock, Preserve)
            {
                Connection (I2CSerialBus (0x02, ControllerInitiated, 0, AddressingMode7Bit, "\\_SB.ABD", 0, ResourceConsumer, , )),
                AccessAs (BufferAcc, AttribRawBytes (24)),
                FLD0, 192
            }

            Method (_GRT, 0, NotSerialized)
            {
                Name (BUFF, Buffer (0x1A) {})
                CreateField (BUFF, 0x10, 0x80, TME1)
                BUFF = FLD0
                Return (TME1)
            }

            Method (_SRT, 1, NotSerialized)
            {
                Name (BUFF, Buffer (0x32) {})
                CreateByteField (BUFF, 0x00, STAT)
                CreateField (BUFF, 0x10, 0x80, TME1)
                CreateField (BUFF, 0x90, 0x20, ACT1)
                CreateField (BUFF, 0xB0, 0x20, ACW1)
                ACT1 = 0
                TME1 = Arg0
                ACW1 = 0
                BUFF = FLD0 = BUFF
                If (STAT != 0) { Return (0x01) }
                Return (0x00)
            }

            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        // Side Buttons: Power (PMK8350 PON), Volume Up (PM6450 GPIO1), Volume Down (PMK8350 RESIN)
        // Driver: inbox hidinterrupt.sys (ACPI\ACPI0011)
        Device (BTNS)
        {
            Name (_HID, "ACPI0011")
            Alias (\_SB.PSUB, _SUB)
            Name (_UID, 0)
            Name (_DEP, Package () { \_SB.PM01 })

            Name (_CRS, ResourceTemplate ()
            {
                GpioInt (Edge, ActiveBoth, ExclusiveAndWake, PullDown, 0x0000, "\\_SB.PM01", 0x00, ResourceConsumer, , ) { 0x0007 }
                GpioInt (Edge, ActiveBoth, Exclusive, PullUp, 0x0000, "\\_SB.PM01", 0x00, ResourceConsumer, , ) { 0x0001 }
                GpioInt (Edge, ActiveBoth, Exclusive, PullDown, 0x0000, "\\_SB.PM01", 0x00, ResourceConsumer, , ) { 0x0006 }
            })

            Name (_DSD, Package (0x02)
            {
                ToUUID ("fa6bd625-9ce8-470d-a2c7-b3ca36c4282e"),
                Package (0x04)
                {
                    Package (0x05) { Zero, One,  Zero, One,  0x0D },  // Collection
                    Package (0x05) { One,  Zero, One,  One,  0x81 },  // Power Button
                    Package (0x05) { One,  One,  One,  0x0C, 0xE9 },  // Volume Up
                    Package (0x05) { One,  0x02, One,  0x0C, 0xEA }   // Volume Down
                }
            })

            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        // =====================================================================
        // Qualcomm IPC / IPCC / GLink / TFTP / BAM Core Stack
        // =====================================================================
        Device (IPCC)
        {
            Name (_HID, "QCOM06C2")
            Alias (\_SB.PSUB, _SUB)
            Name (_UID, 0)

            Name (_CRS, ResourceTemplate ()
            {
                Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive, ,, ) { 0x00000105 }
                Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive, ,, ) { 0x00000106 }
                Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive, ,, ) { 0x00000107 }
                Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive, ,, ) { 0x000002EA }
            })

            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        Device (RPEN)
        {
            Name (_HID, "QCOM06E1")
            Alias (\_SB.PSUB, _SUB)
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        Device (GLNK)
        {
            Name (_HID, "QCOM0A84")
            Alias (\_SB.PSUB, _SUB)
            Name (_DEP, Package () { \_SB.IPCC, \_SB.RPEN })
            Name (_UID, 0)
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        Device (IPC0)
        {
            Name (_HID, "QCOM0A0D")
            Alias (\_SB.PSUB, _SUB)
            Name (_DEP, Package () { \_SB.GLNK })
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        Device (TFTP)
        {
            Name (_HID, "QCOM06DC")
            Alias (\_SB.PSUB, _SUB)
            Name (_DEP, Package () { \_SB.IPC0 })
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        Device (PMGK)
        {
            Name (_HID, "QCOM068E")
            Alias (\_SB.PSUB, _SUB)
            Name (_DEP, Package () { \_SB.GLNK, \_SB.ABD })

            Field (\_SB.ABD.ROP1, BufferAcc, NoLock, Preserve)
            {
                Connection (I2CSerialBus (0x03, ControllerInitiated, 0, AddressingMode7Bit, "\\_SB.ABD", 0, ResourceConsumer, , )),
                AccessAs (BufferAcc, AttribRawBytes (48)),
                UCSI, 384
            }

            Method (GEPT, 0, NotSerialized) { Return (Buffer () { 0x03, 0x04, 0x06 }) }
            Method (USBN, 1, NotSerialized) { Return (0) }
            Method (UPAN, 1, NotSerialized) { Return (0) }
            Method (LKST, 1, NotSerialized) { Return (0) }
            Method (OEMN, 1, NotSerialized) { Return (0) }
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        Device (BAM1)
        {
            Name (_HID, "QCOM0A0A")
            Alias (\_SB.PSUB, _SUB)
            Name (_UID, 1)
            Name (_CCA, 1)

            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x01DC4000, 0x00024000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 0x00000130 }
            })

            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        Device (BAM5)
        {
            Name (_HID, "QCOM0A0A")
            Alias (\_SB.PSUB, _SUB)
            Name (_UID, 5)
            Name (_CCA, 0)

            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x03304000, 0x00020000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 0x000000C4 }
            })

            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        // =====================================================================
        // USB 3.0 Dual-Role Synopsys DWC3 (garnet.dts: ssusb@a600000)
        // =====================================================================
        Name (QUFN, Zero)
        Name (DPP0, Buffer (One) { 0x00 })
        Name (DPP1, Buffer (One) { 0x00 })
        Name (MPP0, Buffer (One) { 0x00 })
        Name (MPP1, Buffer (One) { 0x00 })
        Name (HPDB, Zero)
        Name (HPDS, Buffer (One) { 0x00 })
        Name (PINA, Zero)
        Name (DPPN, 0x0D)
        Name (CCST, Buffer (One) { 0x02 })
        Name (PORT, Buffer (One) { 0x02 })
        Name (HIRQ, Buffer (One) { 0x00 })
        Name (HSFL, Buffer (One) { 0x00 })
        Name (USBC, Buffer (One) { 0x0B })
        Name (MUXC, Buffer (One) { 0x00 })

        Device (URS0)
        {
            Name (_HID, "QCOM0A8B")
            Name (_CID, Package (0x02)
            {
                "PNP0CA1",
                "QCOMFFE1"
            })
            Alias (PSUB, _SUB)
            Name (_UID, Zero)
            Name (_CCA, Zero)

            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x0A600000, 0x000FFFFF)
            })

            Method (_STA, 0, NotSerialized) { Return (0x0F) }

            Device (USB0)
            {
                Name (_ADR, Zero)
                Name (_S0W, 0x03)
                Name (_PLD, Package (0x01)
                {
                    ToPLD (
                        PLD_Revision           = 0x2,
                        PLD_IgnoreColor        = 0x1,
                        PLD_Red                = 0x0,
                        PLD_Green              = 0x0,
                        PLD_Blue               = 0x0,
                        PLD_Width              = 0x0,
                        PLD_Height             = 0x0,
                        PLD_UserVisible        = 0x1,
                        PLD_Dock               = 0x0,
                        PLD_Lid                = 0x0,
                        PLD_Panel              = "BOTTOM",
                        PLD_VerticalPosition   = "CENTER",
                        PLD_HorizontalPosition = "CENTER",
                        PLD_Shape              = "VERTICALRECTANGLE",
                        PLD_GroupOrientation   = 0x0,
                        PLD_GroupToken         = 0x0,
                        PLD_GroupPosition      = 0x0,
                        PLD_Bay                = 0x0,
                        PLD_Ejectable          = 0x0,
                        PLD_EjectRequired      = 0x0,
                        PLD_CabinetNumber      = 0x0,
                        PLD_CardCageNumber     = 0x0,
                        PLD_Reference          = 0x0,
                        PLD_Rotation           = 0x0,
                        PLD_Order              = 0x0,
                        PLD_VerticalOffset     = 0xFFFF,
                        PLD_HorizontalOffset   = 0xFFFF)
                })
                Name (_UPC, Package (0x04) { One, 0x09, Zero, Zero })
                Name (_CRS, ResourceTemplate ()
                {
                    Interrupt (ResourceConsumer, Level, ActiveHigh, Shared, ,, )        { 0x000000A5 }
                    Interrupt (ResourceConsumer, Level, ActiveHigh, SharedAndWake, ,, ) { 0x000000A2 }
                    Interrupt (ResourceConsumer, Level, ActiveHigh, SharedAndWake, ,, ) { 0x00000211 }
                    Interrupt (ResourceConsumer, Edge,  ActiveHigh, SharedAndWake, ,, ) { 0x0000020F }
                    Interrupt (ResourceConsumer, Edge,  ActiveHigh, SharedAndWake, ,, ) { 0x0000020E }
                })

                Method (_STA, 0, NotSerialized) { Return (0x0F) }
                Method (DPM0, 1, NotSerialized) { DPP0 = Arg0 }
                Method (CCVL, 0, NotSerialized) { Return (CCST) }
                Method (HSEN, 0, NotSerialized) { Return (HSFL) }

                Method (_DSM, 4, Serialized)
                {
                    Switch (ToBuffer (Arg0))
                    {
                        Case (ToUUID ("ce2ee385-00e6-48cb-9f05-2edb927c4899"))
                        {
                            Switch (ToInteger (Arg2))
                            {
                                Case (Zero)
                                {
                                    Switch (ToInteger (Arg1))
                                    {
                                        Case (Zero) { Return (Buffer (One) { 0x1D }) }
                                        Default     { Return (Buffer (One) { 0x01 }) }
                                    }
                                }
                                Case (0x02) { Return (Zero) }
                                Case (0x03) { Return (Zero) }
                                Case (0x04) { Return (0x02) }
                                Default     { Return (Buffer (One) { 0x00 }) }
                            }
                        }
                        Default { Return (Buffer (One) { 0x00 }) }
                    }
                }

                Method (PHYC, 0, NotSerialized)
                {
                    Name (CFG0, Package (0x00){})
                    Return (CFG0)
                }
            }

            Device (UFN0)
            {
                Name (_ADR, One)
                Name (_S0W, 0x03)
                Name (_UPC, Package (0x04) { One, 0x09, Zero, Zero })
                Name (_CRS, ResourceTemplate ()
                {
                    Interrupt (ResourceConsumer, Level, ActiveHigh, Shared, ,, )        { 0x000000A5 }
                    Interrupt (ResourceConsumer, Level, ActiveHigh, SharedAndWake, ,, ) { 0x000000A2 }
                })

                Method (_STA, 0, NotSerialized) { Return (0x0F) }
                Method (CCVL, 0, NotSerialized) { Return (CCST) }

                Method (_DSM, 4, Serialized)
                {
                    Switch (ToBuffer (Arg0))
                    {
                        Case (ToUUID ("fe56cfeb-49d5-4378-a8a2-2978dbe54ad2"))
                        {
                            Switch (ToInteger (Arg2))
                            {
                                Case (Zero)
                                {
                                    Switch (ToInteger (Arg1))
                                    {
                                        Case (Zero) { Return (Buffer (One) { 0x03 }) }
                                        Default     { Return (Buffer (One) { 0x01 }) }
                                    }
                                }
                                Case (One) { Return (0x20) }
                                Default    { Return (Buffer (One) { 0x00 }) }
                            }
                        }
                        Case (ToUUID ("18de299f-9476-4fc9-b43b-8aeb713ed751"))
                        {
                            Switch (ToInteger (Arg2))
                            {
                                Case (Zero)
                                {
                                    Switch (ToInteger (Arg1))
                                    {
                                        Case (Zero) { Return (Buffer (One) { 0x03 }) }
                                        Default     { Return (Buffer (One) { 0x01 }) }
                                    }
                                }
                                Case (One) { Return (0x39) }
                                Default    { Return (Buffer (One) { 0x00 }) }
                            }
                        }
                        Default { Return (Buffer (One) { 0x00 }) }
                    }
                }

                Method (PHYC, 0, NotSerialized)
                {
                    Name (CFG0, Package (0x00){})
                    Return (CFG0)
                }
            }
        }
    }
}
