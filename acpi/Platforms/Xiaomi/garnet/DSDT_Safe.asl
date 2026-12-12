/*
 * Safe Core DSDT for Xiaomi garnet (SM7435 / Netrani / parrot)
 *
 * Includes ONLY rock-solid inbox Windows 11 ARM64 devices:
 *   - CPU0..CPU7 (ACPI0007)
 *   - UFS0 (QCOM24A5 -> inbox storufs.sys, _CCA=1 paired with IortDtDxe)
 *   - URS0 -> USB0 + UFN0 (QCOM0A8B / PNP0CA1 / QCOMFFE1 -> inbox urssynopsys.sys + usbxhci.sys)
 *
 * Use this profile first to confirm clean WinPE / Windows 11 boot without risk of
 * proprietary peripheral driver BSODs.
 */
DefinitionBlock ("DSDT.aml", "DSDT", 2, "QCOMM ", "SM7435  ", 3)
{
    Scope (\_SB)
    {
        Name (PSUB, "MTP07280")
        Name (EMUL, 0xFFFFFFFF)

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
        // Driver: Windows 11 ARM64 inbox storufs.sys (ACPI\QCOM24A5)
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
        // USB 3.0 Dual-Role Synopsys DWC3 (garnet.dts: ssusb@a600000)
        // IRQs from garnet.dts:
        //   dwc3:          SPI 0x85  -> GSIV 0xA5
        //   pwr_event_irq: SPI 0x82  -> GSIV 0xA2
        //   ss_phy_irq:    PDC 0x11  -> SPI 0x1F1 -> GSIV 0x211
        //   dm_hs_phy_irq: PDC 0x0F  -> SPI 0x1EF -> GSIV 0x20F
        //   dp_hs_phy_irq: PDC 0x0E  -> SPI 0x1EE -> GSIV 0x20E
        // Driver: inbox urssynopsys.sys + usbxhci.sys + QcXhciFilter7280 / QcUsbFnSsFilter7280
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
