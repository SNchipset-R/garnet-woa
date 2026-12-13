/*++
 * Gt9916rTouch - Clean-room MIT KMDF 1.15 SPI HID Touch Minidriver
 * Target: Xiaomi Redmi Note 13 Pro 5G / POCO X6 5G (garnet, SM7435)
 *         Goodix GT9916R (Berlin-D) SPI touchscreen on QUP_1_SE_3 (SP12)
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 garnet-woa contributors
 --*/
#pragma once

#include <ntddk.h>
#include <wdf.h>
#include <hidport.h>
#include <spb.h>
#include <gpio.h>

#define GT_POOL_TAG                 '99TG'
#define GT_DRIVER_VERSION_STR       "1.0.0.0"

/* Goodix Berlin-D (GT9916R) SPI transport constants */
#define GT_SPI_FLAG_WR              0xF0
#define GT_SPI_FLAG_RD              0xF1
#define GT_SPI_WR_PREFIX_LEN        5       /* 1 flag + 4 BE addr */
#define GT_SPI_DEFAULT_DUMMY_LEN    3       /* Berlin-D = 3 dummy bytes (8B prefix) */
#define GT_SPI_MAX_DUMMY_LEN        4       /* Berlin-A = 4 dummy bytes (9B prefix) */
#define GT_SPB_TIMEOUT_MS           100
#define GT_GPIO_TIMEOUT_MS          500
#define GT_SPI_RETRY_COUNT          3
#define GT_SPI_MAX_XFER             256

/* Goodix Berlin-D memory-mapped registers */
#define GT_REG_FW_VERSION_ADDR      0x10014u
#define GT_REG_IC_INFO_ADDR_D       0x10070u
#define GT_REG_IC_INFO_ADDR_A       0x10068u
#define GT_REG_TOUCH_DATA_FALLBACK  0x10308u

/* Touch packet layout (Berlin-D) */
#define GT_EVENT_HEAD_LEN           8
#define GT_BYTES_PER_POINT          8
#define GT_CHECKSUM_LEN             2
#define GT_EVENT_TOUCH_FLAG         0x80
#define GT_MAX_CONTACTS             10
#define GT_MAX_FRAME_LEN            (GT_EVENT_HEAD_LEN + GT_MAX_CONTACTS * GT_BYTES_PER_POINT + GT_CHECKSUM_LEN)

/* Display geometry for Xiaomi garnet (1220 x 2712) */
#define GT_DEFAULT_MAX_X            1220u
#define GT_DEFAULT_MAX_Y            2712u

/* Safety: IRQ storm guard (matches Ft3683Touch thresholds) */
#define GT_STORM_WINDOW_100NS       (10LL * 1000 * 1000) /* 1 second */
#define GT_STORM_THRESHOLD          1000
#define GT_STORM_COOLDOWN_MS        2000
#define GT_STORM_MAX_TRIPS          3

/* HID Report IDs */
#define GT_REPORTID_FINGER          0x01
#define GT_REPORTID_REPORTMODE      0x07
#define GT_REPORTID_DEVICE_CAPS     0x08
#define GT_REPORTID_PTPHQA          0x0E

#define GT_VID                      0x27C6  /* Goodix USB/HID VID */
#define GT_PID                      0x9916  /* GT9916R */
#define GT_VER                      0x0100

#pragma pack(push, 1)

typedef struct _GT_HID_CONTACT {
    UCHAR   TipSwitch  : 1;
    UCHAR   InRange    : 1;
    UCHAR   Confidence : 1;
    UCHAR   Padding    : 5;
    UCHAR   ContactID;
    USHORT  X;
    USHORT  Y;
} GT_HID_CONTACT, *PGT_HID_CONTACT;

typedef struct _GT_HID_TOUCH_REPORT {
    UCHAR          ReportID;
    GT_HID_CONTACT Contacts[GT_MAX_CONTACTS];
    UCHAR          ContactCount;
} GT_HID_TOUCH_REPORT, *PGT_HID_TOUCH_REPORT;

typedef struct _GT_HID_CAPS_REPORT {
    UCHAR ReportID;
    UCHAR MaximumContactPoints;
} GT_HID_CAPS_REPORT, *PGT_HID_CAPS_REPORT;

typedef struct _GT_HID_MODE_REPORT {
    UCHAR ReportID;
    UCHAR Mode;
    UCHAR DeviceID;
} GT_HID_MODE_REPORT, *PGT_HID_MODE_REPORT;

typedef struct _GT_HID_HQA_REPORT {
    UCHAR ReportID;
    UCHAR Blob[256];
} GT_HID_HQA_REPORT, *PGT_HID_HQA_REPORT;

#pragma pack(pop)

typedef struct _GT_CONTACT_STATE {
    BOOLEAN Active;
    USHORT  X;
    USHORT  Y;
} GT_CONTACT_STATE;

typedef struct _GT_DEVICE_CONTEXT {
    WDFDEVICE        FxDevice;
    WDFQUEUE         IoQueue;
    WDFQUEUE         PingPongQueue;
    WDFINTERRUPT     Interrupt;
    WDFWORKITEM      StormWorkItem;

    /* SPB (SPI) target */
    LARGE_INTEGER    SpbResHubId;
    BOOLEAN          HasSpb;
    WDFIOTARGET      SpbTarget;
    WDFWAITLOCK      SpbLock;
    WDFMEMORY        TxMemory;
    WDFMEMORY        RxMemory;

    /* Reset GPIO target (optional - GPIO 96 on garnet) */
    LARGE_INTEGER    ResetGpioId;
    BOOLEAN          HasResetGpio;
    WDFIOTARGET      ResetGpioTarget;

    /* Chip state & registry tunables */
    ULONG            SpiDummyLen;
    ULONG            TouchDataAddr;
    ULONG            MaxX;
    ULONG            MaxY;
    ULONG            SwapXY;
    ULONG            InvertX;
    ULONG            InvertY;
    BOOLEAN          SpiDisabled;
    BOOLEAN          InterruptReady;
    volatile LONG    TeardownStopping;
    volatile LONG    StormTripped;
    BOOLEAN          StormDisabled;
    LARGE_INTEGER    StormWindowStart;
    ULONG            StormWindowCount;
    ULONG            StormTripCount;
    KEVENT           StormAbortEvent;

    /* Touch tracking across frames */
    WDFWAITLOCK      TouchLock;
    GT_CONTACT_STATE Slots[GT_MAX_CONTACTS];
    UCHAR            PatchPid[9];
    ULONG            IrqCount;
    ULONG            ReportCount;
    NTSTATUS         ProbeStatus;
} GT_DEVICE_CONTEXT, *PGT_DEVICE_CONTEXT;

WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(GT_DEVICE_CONTEXT, GtGetDeviceContext)

/* SPB / Hardware helpers (gt9916r_spb.c) */
NTSTATUS GtSpbInitialize(_In_ PGT_DEVICE_CONTEXT Ctx);
VOID     GtSpbDeinitialize(_In_ PGT_DEVICE_CONTEXT Ctx);
NTSTATUS GtResetGpioInitialize(_In_ PGT_DEVICE_CONTEXT Ctx);
VOID     GtResetGpioDeinitialize(_In_ PGT_DEVICE_CONTEXT Ctx);
NTSTATUS GtResetController(_In_ PGT_DEVICE_CONTEXT Ctx);

NTSTATUS GtSpiRead(_In_ PGT_DEVICE_CONTEXT Ctx, _In_ ULONG RegAddr, _Out_writes_bytes_(Len) PUCHAR Buf, _In_ ULONG Len);
NTSTATUS GtSpiWrite(_In_ PGT_DEVICE_CONTEXT Ctx, _In_ ULONG RegAddr, _In_reads_bytes_(Len) const UCHAR* Buf, _In_ ULONG Len);
NTSTATUS GtProbeChip(_In_ PGT_DEVICE_CONTEXT Ctx);
NTSTATUS GtReadTouchFrame(_In_ PGT_DEVICE_CONTEXT Ctx, _Out_ GT_CONTACT_STATE Contacts[GT_MAX_CONTACTS], _Out_ PBOOLEAN HasEvent);
VOID     GtWriteTelemetry(_In_ PGT_DEVICE_CONTEXT Ctx);
