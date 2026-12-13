/*
 * Intel ACPI Component Architecture
 * AML/ASL+ Disassembler version 20251212 (64-bit version)
 * Copyright (c) 2000 - 2025 Intel Corporation
 *
 * Disassembly of DSDT.aml
 *
 * Original Table Header:
 *     Signature        "DSDT"
 *     Length           0x00000162 (354)
 *     Revision         0x02
 *     Checksum         0xE5
 *     OEM ID           "QCOMM "
 *     OEM Table ID     "SM8250 "
 *     OEM Revision     0x00000003 (3)
 *     Compiler ID      "MSFT"
 *     Compiler Version 0x05000000 (83886080)
 *
 * Prepared variant: DSDT.usb2.dsl + USB0 _DSM advertising only function 6
 * (return 1 = 32-bit register access). DSDT.aml / DSDT.dsl left untouched.
 */
DefinitionBlock ("", "DSDT", 2, "QCOMM ", "SM8250 ", 0x00000003)
{
    Scope (\_SB)
    {
        Device (CPU0)
        {
            Name (_HID, "ACPI0007" /* Processor Device */)  // _HID: Hardware ID
            Name (_UID, Zero)  // _UID: Unique ID
            Method (_STA, 0, NotSerialized)  // _STA: Status
            {
                Return (0x0F)
            }
        }

        Device (CPU1)
        {
            Name (_HID, "ACPI0007" /* Processor Device */)  // _HID: Hardware ID
            Name (_UID, One)  // _UID: Unique ID
            Method (_STA, 0, NotSerialized)  // _STA: Status
            {
                Return (0x0F)
            }
        }

        Device (CPU2)
        {
            Name (_HID, "ACPI0007" /* Processor Device */)  // _HID: Hardware ID
            Name (_UID, 0x02)  // _UID: Unique ID
            Method (_STA, 0, NotSerialized)  // _STA: Status
            {
                Return (0x0F)
            }
        }

        Device (CPU3)
        {
            Name (_HID, "ACPI0007" /* Processor Device */)  // _HID: Hardware ID
            Name (_UID, 0x03)  // _UID: Unique ID
            Method (_STA, 0, NotSerialized)  // _STA: Status
            {
                Return (0x0F)
            }
        }

        Device (CPU4)
        {
            Name (_HID, "ACPI0007" /* Processor Device */)  // _HID: Hardware ID
            Name (_UID, 0x04)  // _UID: Unique ID
            Method (_STA, 0, NotSerialized)  // _STA: Status
            {
                Return (0x0F)
            }
        }

        Device (CPU5)
        {
            Name (_HID, "ACPI0007" /* Processor Device */)  // _HID: Hardware ID
            Name (_UID, 0x05)  // _UID: Unique ID
            Method (_STA, 0, NotSerialized)  // _STA: Status
            {
                Return (0x0F)
            }
        }

        Device (CPU6)
        {
            Name (_HID, "ACPI0007" /* Processor Device */)  // _HID: Hardware ID
            Name (_UID, 0x06)  // _UID: Unique ID
            Method (_STA, 0, NotSerialized)  // _STA: Status
            {
                Return (0x0F)
            }
        }

        Device (CPU7)
        {
            Name (_HID, "ACPI0007" /* Processor Device */)  // _HID: Hardware ID
            Name (_UID, 0x07)  // _UID: Unique ID
            Method (_STA, 0, NotSerialized)  // _STA: Status
            {
                Return (0x0F)
            }
        }

        //
        // Minimal generic xHCI controller (prepared, not wired).
        // UEFI XhciPciEmulationDxe leaves the DWC3 core at 0x0A600000 in
        // host/xHCI mode; expose it directly so inbox USBXHCI can bind
        // without a Qualcomm URS/QUSB role-switch or PEP dependency.
        // DTS: ssusb@a600000 reg 0xa600000/0x100000 (garnet.dts:734-737);
        // dwc3@a600000 SPI 0x85=133 -> GSIV 165, level-high (garnet.dts:758-766);
        // dma-coherent -> _CCA=1 (garnet.dts:764).
        //
        Device (USB0)
        {
            Name (_HID, "PNP0D10")  // Generic xHCI host controller
            Name (_CID, "PNP0D15")  // Secondary xHCI PNP ID
            Name (_UID, Zero)
            Name (_CCA, Zero)  // _CCA=0: non-coherent DMA (as working Qcom ports); test vs DTS dma-coherent
            Name (_STA, 0x0F)  // _STA: Status
            //
            // Power-keep hints: no Qualcomm PEP, no _DEP dependency.
            // _S0W=0 declares D0 as the deepest wake-capable state in S0,
            // i.e. no D3 while S0. Kept truthful to D0 wake support.
            // No _PR0/_PR3 and no _PS0/_PS3: unverified GDSC/PHY sequencing
            // is not fabricated in AML; rails/clocks stay firmware-owned
            // (DESIGN_USB_POWER_NO_PEP.md sec.1/C).
            // No _DSD and no _DSW: neither is a documented D0 policy switch
            // for this inbox stack; wake arming is not a D-state ban.
            //
            Name (_S0W, Zero)  // _S0W: deepest S0 wake state = D0
            Name (_CRS, ResourceTemplate ()  // _CRS: Current Resource Settings
            {
                Memory32Fixed (ReadWrite, 0x0A600000, 0x00100000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 165 }
            })
            //
            // Microsoft USB _DSM (UUID ce2ee385-...). Function 6 returns 1 to
            // force 32-bit register access; bitmap 0x41 advertises only
            // functions 0 (query) and 6. No MMIO, no reset, no PEP calls.
            // Revision 0; all other functions return an empty-buffer bitmap.
            //
            Method (_DSM, 4, Serialized)  // _DSM: Device-Specific Method
            {
                If (LEqual (Arg0, ToUUID ("ce2ee385-00e6-48cb-9f05-2edb927c4899")))
                {
                    If (LGreaterEqual (Arg1, Zero)) // any revision
                    {
                        If (LEqual (Arg2, Zero)) { Return (Buffer (One) { 0x41 }) }
                        If (LEqual (Arg2, 0x06)) { Return (One) }
                    }
                }
                Return (Buffer (One) { 0x00 })
            }
        }

        // G17b: SPMI arb v7 (qcspmi8380, QCOM0C0B). _CRS + CONF verbatim from
        // Lenovo Yoga Slim 7x (X1E80100). G17c: APID fields = garnet SPMIDxe (0x300/0x100);
        // bytes 8-11 X1E placeholders. Verified working (qcspmi8380, 2026-11-27).
        Device (SPMI)
        {
            Name (_HID, "QCOM0C0B")
            Name (_CID, "PNP0CA2")
            Name (_UID, One)
            Name (_CCA, Zero)
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x0C400000, 0x00500000)
            })
            Method (CONF, 0, NotSerialized)
            {
                Return (Buffer (0x34)
                {
                    0x00, 0x01, 0x01, 0x02, 0xFF, 0x00, 0x03, 0x00,
                    0x0B, 0x08, 0x08, 0x0A, 0x02, 0xFF, 0x18, 0x01,
                    0x00, 0x02, 0x0C, 0x40, 0x00, 0x00, 0x00, 0x50,
                    0x00, 0x00,
                    0x00, 0x01, 0x01, 0x00, 0xFF, 0x00, 0x01, 0x00,
                    0x03, 0x00, 0x00, 0x0A, 0x00, 0xFF, 0x08, 0x01,
                    0x00, 0x02, 0x0C, 0x40, 0x00, 0x00, 0x00, 0x50,
                    0x00, 0x00
                })
            }
        }

        // G18: Qualcomm PMIC bus client (qcpmic7280, BOOT_START). PMCF mandatory.
        // DT SIDs on SPMI bus 0: 0 PMK8350, 1 PM6450, 3 PM8350B,
        // 4/5 PM6150L, 6 PMR735A. 0x10 is lisa's unused-slot sentinel.
        Device (PMIC)
        {
            Name (_DEP, Package (One) { \_SB.SPMI })
            Name (_HID, "QCOM0A2B")
            Name (_CID, "PNP0CA3")
            Method (PMCF, 0, NotSerialized)
            {
                Name (CFG0, Package (0x0B)
                {
                    0x0A,
                    Package (0x02) { Zero, 0x10 },
                    Package (0x02) { One, 0x10 },
                    Package (0x02) { 0x03, 0x10 },
                    Package (0x02) { 0x04, 0x10 },
                    Package (0x02) { 0x05, 0x10 },
                    Package (0x02) { 0x06, 0x10 },
                    Package (0x02) { 0x10, 0x10 },
                    Package (0x02) { 0x10, 0x10 },
                    Package (0x02) { 0x10, 0x10 },
                    Package (0x02) { 0x10, 0x10 }
                })
                Return (CFG0)
            }
        }

        // G19: PMIC GPIO controller (qcpmicgpio7280). IRQ 0x201 = GSIV 513 =
        // GIC SPI 481 = PDC pin 1 = garnet SPMI periph_irq (live DT); _DSM from lisa.
        Device (PM01)
        {
            Name (_HID, "QCOM0A2D")
            Name (_UID, One)
            Name (_DEP, Package (One) { \_SB.PMIC })
            Method (_CRS, 0, NotSerialized)
            {
                Name (RBUF, ResourceTemplate ()
                {
                    Interrupt (ResourceConsumer, Level, ActiveHigh, Shared, ,, ) { 0x201 }
                })
                Return (RBUF)
            }
            Method (_DSM, 4, NotSerialized)
            {
                If (LEqual (Arg0, ToUUID ("4f248f40-d5e2-499f-834c-27758ea1cd3f")))
                {
                    If (LEqual (Arg2, Zero)) { Return (Buffer (One) { 0x03 }) }
                    If (LEqual (Arg2, One)) { Return (Package (0x02) { 0x07, 0x06 }) }
                }
                Return (Buffer (One) { Zero })
            }
        }

        // G20c DIAG: one ACPI0011 per button so a failing PM01 pin is isolated
        // (G20b single BTNS: hidinterrupt Code 10 0xC000009E). Pin = (bank << 6) + gpio
        // (PM01_PIN_NUMBERING.md). 7/6 = PMK8350 PON kpdpwr/resin (G20c OK). G20d: vol+ 0xC0 =
        // bank3 idx0 (Linux hwirq 0 for DT gpio1; 0xC1 rejected in G20c).
        Device (BTN0)
        {
            Name (_HID, "ACPI0011")
            Name (_UID, Zero)
            Method (_CRS, 0, NotSerialized)
            {
                Name (RBUF, ResourceTemplate ()
                {
                    GpioInt (Edge, ActiveBoth, Exclusive, PullDown, 0x0000,
                        "\\_SB.PM01", 0x00, ResourceConsumer, , ) { 0x0007 }
                })
                Return (RBUF)
            }
            Name (_DSD, Package (0x02)
            {
                ToUUID ("fa6bd625-9ce8-470d-a2c7-b3ca36c4282e"),
                Package (0x02)
                {
                    Package (0x05) { Zero, One, Zero, One, 0x0D },
                    Package (0x05) { One, Zero, One, One, 0x81 }
                }
            })
        }
        Device (BTN1)
        {
            Name (_HID, "ACPI0011")
            Name (_UID, One)
            Method (_CRS, 0, NotSerialized)
            {
                Name (RBUF, ResourceTemplate ()
                {
                    GpioInt (Edge, ActiveBoth, Exclusive, PullUp, 0x0000,
                        "\\_SB.PM01", 0x00, ResourceConsumer, , ) { 0x00C1 }
                })
                Return (RBUF)
            }
            Name (_DSD, Package (0x02)
            {
                ToUUID ("fa6bd625-9ce8-470d-a2c7-b3ca36c4282e"),
                Package (0x02)
                {
                    Package (0x05) { Zero, One, Zero, One, 0x0D },
                    Package (0x05) { One, Zero, One, 0x0C, 0xE9 }
                }
            })
        }
        Device (BTN2)
        {
            Name (_HID, "ACPI0011")
            Name (_UID, 0x02)
            Method (_CRS, 0, NotSerialized)
            {
                Name (RBUF, ResourceTemplate ()
                {
                    GpioInt (Edge, ActiveBoth, Exclusive, PullDown, 0x0000,
                        "\\_SB.PM01", 0x00, ResourceConsumer, , ) { 0x0006 }
                })
                Return (RBUF)
            }
            Name (_DSD, Package (0x02)
            {
                ToUUID ("fa6bd625-9ce8-470d-a2c7-b3ca36c4282e"),
                Package (0x02)
                {
                    Package (0x05) { Zero, One, Zero, One, 0x0D },
                    Package (0x05) { One, Zero, One, 0x0C, 0xEA }
                }
            })
        }





        // G15: TLMM GPIO controller only (no PEP/_DEP/_DSM). Base = TLMM 0x0F000000
        // + parrot REG_BASE 0x100000 (pin0 regs), as SC7280/SM7325 donors (lisa GIO0).
        // G28: QGP1 declares all 12 GPII IRQs (GSIV 311-316, 325-330); touch uses GPII3 (GSIV 314).
        // G23: GPI1 + QUPv3_1 SE9 SPI (touch bus). Shapes from lisa QGP1/SP14 (no PEP/MMU _DEP).
        // GPI: skip first 0x4000 (lisa); IRQ GSIV 311/312. SE clocks enabled by KEP (G22).
        // G26: garnet minipep node (our KMDF stub publishes {55BECA03-...} for qcspi8380). MINIPEP_DESIGN.md.
        Device (PEP0)  // G27: renamed from MPEP so SP12 can _DEP on it like donors
        {
            Name (_HID, "GRNT0001")
            Name (_UID, Zero)
            Name (_STA, 0x0F)
        }

        /*
         * G57 Stage-1 battery transport; draft only, not the live DSDT.
         *
         * OBSERVED DT: IPCC is 0x0ED18000/0x1000, GIC SPI 229 (GSIV 261),
         * level-high.  ADSP GLINK is remote PID 2, label "lpass", mbox
         * client 3/signal 0; SMP2P uses client 3/signal 2.  This ACPI
         * transport exposes only IPCC's hardware resources.  qcglink8280's
         * non-resource register parameters are supplied separately in its
         * service registry key; do not invent a GLNK SMEM _CRS.
         *
         * QCOM061B/QCOM06E0/QCOM060D are deliberately absent: qcsubsys/qcpil
         * can restart a UEFI-loaded ADSP, and IPC router is outside Stage-1.
         * PEP0 remains the existing touch-only GRNT0001 device.
         */
        Device (IPCC)
        {
            Name (_HID, "QCOM06C2")
            Name (_CID, "QCOMFFE2")
            Name (_UID, Zero)
            Method (_STA, 0, NotSerialized)
            {
                Return (0x0F)
            }
            Method (_CRS, 0, NotSerialized)
            {
                Name (RBUF, ResourceTemplate ()
                {
                    Memory32Fixed (ReadWrite, 0x0ED18000, 0x00001000)
                    Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, )
                    {
                        261
                    }
                })
                Return (RBUF)
            }
        }

        /*
         * Reset/Power/Error Notifier.  qcrpen.sys coordinates subsystem state
         * and creates \Device\RPEN; its INF supplies no MMIO/IRQ resources.
         */
        Device (RPEN)
        {
            Name (_HID, "QCOM06E1")
            Name (_UID, Zero)
            Method (_STA, 0, NotSerialized)
            {
                Return (0x0F)
            }
        }

        Device (GLNK)
        {
            Name (_HID, "QCOM0684")
            Name (_UID, Zero)
            Name (_DEP, Package (0x02)
            {
                \_SB.IPCC,
                \_SB.RPEN
            })
            Method (_STA, 0, NotSerialized)
            {
                Return (0x0F)
            }
        }

        // G68: experimental WPSS parent; missing donor dependencies may block start.
        Device (WPSS)
        {
            Name (_HID, "QCOM0AE2")
            Name (_UID, Zero)
            Name (_DEP, Package (0x03) { \_SB.GLNK, \_SB.IPCR, \_SB.RPEN })
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
            Method (_CRS, 0, NotSerialized)
            {
                Name (RBUF, ResourceTemplate ()
                {
                    Interrupt (ResourceConsumer, Edge, ActiveHigh, Exclusive) { 0x26B }
                })
                Return (RBUF)
            }

            // G69: WLAN child for qcsubsys Desktop\0 DeviceObjectName "QWLN" (QWLN._ADR/_STA eval).
            // mem0 = MSI doorbell (INFERRED: SC7280 0x17A10040 = GICD+0x10040; garnet GICD 0x17200000)
            // mem1 = wlan_fw_region 0x82A00000/0x300000 (garnet DT, MSA). IRQs = icnss CE0..CE11 GSIV (garnet DT/Android irq_map)
            Device (QWLN)
            {
                Name (_ADR, Zero)
                Method (_STA, 0, NotSerialized) { Return (0x0F) }
                Name (_S0W, 0x03)
                Name (_S4W, 0x03)
                Name (_PRR, Package (One) { \_SB.WPSS.QWLN.WRST })
                Method (_CRS, 0, NotSerialized)
                {
                    Name (RBUF, ResourceTemplate ()
                    {
                        Memory32Fixed (ReadWrite, 0x22800000, 0x00800000, )  // G77: CE (icnss membase)
                        Memory32Fixed (ReadWrite, 0x17210040, 0x00000010, )  // positional: unread by qcwlan7180 scanners
                        Memory32Fixed (ReadWrite, 0x82A00000, 0x00300000, )  // MSA (third)
                        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 0x1A5 }  // CE0
                        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 0x1BD }  // CE1
                        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 0x1C0 }  // CE2
                        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 0x1C1 }  // CE3
                        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 0x1D2 }  // CE4
                        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 0x1D3 }  // CE5
                        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 0x1D6 }  // CE6
                        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 0x1D7 }  // CE7
                        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 0x1D8 }  // CE8
                        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 0x1E3 }  // CE9
                        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 0x1E5 }  // CE10
                        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 0x1E6 }  // CE11
                    })
                    Return (RBUF)
                }
                PowerResource (WRST, 0x05, 0x0000)
                {
                    Method (_STA, 0, NotSerialized) { Return (0x0F) }
                    Method (_ON, 0, NotSerialized) { }
                    Method (_OFF, 0, NotSerialized) { }
                    Method (_RST, 0, NotSerialized) { }
                }
            }
        }

        // G70: PD service registry (servreg locator / pd-mapper) for WPSS root_pd (donor PDSR, deps adapted: no PEP0/IPC0)
        Device (PDSR)
        {
            Name (_HID, "QCOM06DF")
            Name (_UID, Zero)
            Name (_DEP, Package (0x02) { \_SB.GLNK, \_SB.IPCR })
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        Device (IPCR)
        {
            Name (_HID, "QCOM0A0D")
            Name (_UID, Zero)
            Name (_DEP, Package (One)
            {
                \_SB.GLNK
            })
            Method (_STA, 0, NotSerialized)
            {
                Return (0x0F)
            }
            Method (_CRS, 0, NotSerialized)
            {
                Name (RBUF, Buffer (0x02) { 0x79, 0x00 })
                Return (RBUF)
            }
        }

        Device (PMGK)
        {
            Name (_HID, "QCOM068E")
            Name (_UID, Zero)
            Name (_DEP, Package (One)
            {
                \_SB.GLNK
            })
            Method (_STA, 0, NotSerialized)
            {
                Return (0x0B)
            }
            Method (_CRS, 0, NotSerialized)
            {
                Name (RBUF, Buffer (0x02) { 0x79, 0x00 })
                Return (RBUF)
            }
        }

        Device (BAT0)
        {
            Name (_HID, "QCOM062A")
            Name (_UID, Zero)
            Name (_DEP, Package (One)
            {
                \_SB.PMGK
            })
            Method (_STA, 0, NotSerialized)
            {
                Return (0x0F)
            }
            Method (_CRS, 0, NotSerialized)
            {
                Name (RBUF, Buffer (0x02) { 0x79, 0x00 })
                Return (RBUF)
            }
        }

        Device (QGP1)
        {
            Name (_HID, "QCOM0A88")
            Name (_UID, One)
            Name (_CCA, Zero)
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x00A04000, 0x00050000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 311 }
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 312 }
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 313 }
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 314 }
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 315 }
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 316 }
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 325 }
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 326 }
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 327 }
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 328 }
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 329 }
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 330 }
            })
        }
        // G24A: SPI9 = QUPv3_1 SE9 with qcspi8380 1.0.4458.2600 (qcspi7180/QCOM080F crashed in G23). No PEP/MMU.
        // G26: touch SE = wrapper1 local SE3 (0xA8C000); name SP12 matches qcspi8380 BSRC entry
        // (gcc_qupv3_wrap1_s3_clk). TOUCH_SE_INDEX.md.
        Device (SP12)
        {
            Name (_HID, "QCOM0C0E")
            Name (_UID, 0x0C)
            Name (_DEP, Package (0x02) { \_SB.PEP0, \_SB.QGP1 })
            Name (_CCA, Zero)
            Name (_STR, Unicode ("QUP_1_SE_3"))  // G27: 0-based local SE (donor address math)
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x00A8C000, 0x00004000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 388 }
            })
        }

        // G28: FocalTech FT3683G touch on SP12 CS0 (QRD7325 TSC1 shape). TOUCH_NEXT_STEPS.md.
        Device (UAR9)
        {
            Name (_HID, "QCOM0818")
            Name (_UID, 9)
            Name (_CCA, Zero)
            Name (_DEP, Package () { \_SB.PEP0 })
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x00A94000, 0x00004000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 390 }
            })
        }

        Device (BTH0)
        {
            Name (_HID, "QCOM0871")
            Name (_SUB, "IDP07180")
            Name (_UID, Zero)
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
            Name (_DEP, Package () { \_SB.PEP0, \_SB.UAR9 })
            Name (_CRS, ResourceTemplate ()
            {
                UartSerialBus (115200, DataBitsEight, StopBitsOne,
                    0xC0, LittleEndian, ParityTypeNone, FlowControlHardware,
                    0x20, 0x20, "\\_SB.UAR9", 0, ResourceConsumer, , )
            })
        }

        Device (TCH0)
        {
            Name (_HID, "GTX09916")
            Name (_CID, "GDIX9916")
            Name (_UID, Zero)
            Name (_CCA, Zero)
            Name (_DEP, Package (0x02) { \_SB.SP12, \_SB.GIO0 })
            Name (_CRS, ResourceTemplate ()
            {
                // V1 SpiSerialBus required by qcspi8380 (rejects SpiSerialBusV2).
                // Goodix GT9916R (Berlin-D) on Xiaomi garnet CSOT panels.
                SpiSerialBus (0x0000, PolarityLow, FourWireMode, 0x08,
                    ControllerInitiated, 4000000, ClockPolarityLow,
                    ClockPhaseFirst, "\\_SB.SP12",
                    0x00, ResourceConsumer, , )
                GpioInt (Level, ActiveLow, ExclusiveAndWake, PullUp, 0x0000,
                    "\\_SB.GIO0", 0x00, ResourceConsumer, , ) { 0x0062 }
                GpioIo (Exclusive, PullUp, 0x0000, 0x0000, IoRestrictionOutputOnly,
                    "\\_SB.GIO0", 0x00, ResourceConsumer, , ) { 0x0060 }
            })
        }



        // Adreno 710 (GEN7_3_0 / SM7435 / parrot) Display & GPU device node.
        // Binds GarnetDisp.sys (Route R2 KMDOD, safe GOP) or Adreno710.sys (Route R4 KMD).
        // Exposes ONLY GPU-local MMIO/IRQs (NO APPS RPMh TCS).
        Device (GPU0)
        {
            Name (_HID, "QCOM0710")
            Name (_CID, "GRNT0710")
            Name (_UID, Zero)
            Name (_CCA, Zero)
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x03D00000, 0x00040000)  // KGSL_3D0
                Memory32Fixed (ReadWrite, 0x03D68000, 0x00037000)  // GMU (ITCM+DTCM+CX)
                Memory32Fixed (ReadWrite, 0x03D90000, 0x00010000)  // GPU_CC
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 332 }  // KGSL SPI 0x12C
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 336 }  // HFI  SPI 0x130
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 337 }  // GMU  SPI 0x131
            })
        }

        Device (GIO0)
        {
            Name (_HID, "QCOM0A0C")
            Name (_UID, Zero)
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x0F100000, 0x00300000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Shared, ,, ) { 240 }
            })
            // qcgpio reads pin count from OFNI (donors: lisa 0xAF=175). Parrot: 141 GPIOs.
            Method (OFNI, 0, NotSerialized)
            {
                Return (Buffer (0x02) { 0x8D, 0x00 })
            }
        }
    }
}
