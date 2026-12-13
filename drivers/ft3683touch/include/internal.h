// Copyright (c) Microsoft Corporation. All Rights Reserved. 
// Copyright (c) Bingxing Wang. All Rights Reserved. 

#pragma once

#include "controller.h"
#include <report.h>
#include <breadcrumbs.h>

#define DEFINE_GUID2(name, l, w1, w2, b1, b2, b3, b4, b5, b6, b7, b8) \
        EXTERN_C const GUID DECLSPEC_SELECTANY name \
                = { l, w1, w2, { b1, b2,  b3,  b4,  b5,  b6,  b7,  b8 } }

// AC/DC power source
// ------------------
//

// Specifies the power source for the system.  consumers may register for
// notification when the power source changes and will be notified with
// one of 3 values:
// 0 - Indicates the system is being powered by an AC power source.
// 1 - Indicates the system is being powered by a DC power source.
// 2 - Indicates the system is being powered by a short-term DC power
//     source.  For example, this would be the case if the system is
//     being powed by a short-term battery supply in a backing UPS
//     system.  When this value is recieved, the consumer should make
//     preparations for either a system hibernate or system shutdown.
//
// { 5D3E9A59-E9D5-4B00-A6BD-FF34FF516548 }
DEFINE_GUID2(GUID_ACDC_POWER_SOURCE, 0x5D3E9A59, 0xE9D5, 0x4B00, 0xA6, 0xBD, 0xFF, 0x34, 0xFF, 0x51, 0x65, 0x48);

//
// Specifies a change in the current monitor's display state.
//
// {6fe69556-704a-47a0-8f24-c28d936fda47}
//
DEFINE_GUID2(GUID_CONSOLE_DISPLAY_STATE, 0x6fe69556, 0x704a, 0x47a0, 0x8f, 0x24, 0xc2, 0x8d, 0x93, 0x6f, 0xda, 0x47);

#define TOUCH_DELAY_TO_COMMUNICATE 200000
#define TOUCH_POWER_RAIL_STABLE_TIME 2000

typedef struct _TOUCH_POWER_CONTEXT
{
    WDFIOTARGET TouchPowerIOTarget;
    BOOLEAN TouchPowerOpen;
    PVOID TouchPowerNotify;
} TOUCH_POWER_CONTEXT;

//
// Device context
//

typedef struct _DEVICE_EXTENSION
{
    //
    // HID Touch input mode (touch vs. mouse)
    // 
    UCHAR InputMode;

    //
    // Device related
    //
    WDFDEVICE FxDevice;
    WDFQUEUE DefaultQueue;

    //
    // Interrupt servicing
    //
    WDFINTERRUPT InterruptObject;
    WDFWORKITEM InterruptServiceWorkItem;
    KSPIN_LOCK InterruptServiceLock;
    BOOLEAN InterruptServiceStopping;
    BOOLEAN ServiceInterruptsAfterD0Entry;
    volatile LONG ConsecutiveFrameFailures;
    volatile LONG RecoveryQueued;
    BOOLEAN RecoveryDisabled;
    LARGE_INTEGER RecoveryWindowStart;
    ULONG RecoveryCount;
    WDFWORKITEM RecoveryWorkItem;
    
    //
    // SPB (SPI) target used for the lifetime of the device
    //
    SPB_CONTEXT SpbContext;

    //
    // Reset GPIO line in case it exists used for power up sequence of the controller
    //
    LARGE_INTEGER ResetGpioId;
    WDFIOTARGET ResetGpio;
    BOOLEAN HasResetGpio;

    // 
    // Power related
    //
    WDFQUEUE IdleQueue;

    //
    // Touch related members used for the lifetime of the device
    //
    VOID *TouchContext;

    //
    // Report
    //
    REPORT_CONTEXT ReportContext;

	//
	// PTP New
	//
	BOOLEAN PtpInputOn;

    //
    // PoFx
    //
    PVOID PoFxPowerSettingCallbackHandle1;
    PVOID PoFxPowerSettingCallbackHandle2;

    //
    // Touch Power
    //
    TOUCH_POWER_CONTEXT TouchPowerContext;

    //
    // Diagnostic breadcrumbs (see breadcrumbs.h); SSH-readable registry
    // mirror of bring-up state, never consulted by any code path.
    //
    volatile LONG FtIrqCount;
    volatile LONG FtReportCount;
    volatile LONG FtStage;
    volatile LONG FtLastStatus;
    volatile LONG FtSpiStatus;
    volatile LONG FtSpiBytes;
    volatile LONG FtSpiTxLen;
    KSPIN_LOCK FtBreadcrumbLock;
    WCHAR FtStageName[24];
    UCHAR FtSpiRx[16];
    ULONG FtSpiRxLength;
    volatile LONG FtSpiOrdinal;

    //
    // 1.0.10.0: TRUE once chip ID is confirmed (TchArmInterruptAfterChipId).
    // ISR acks without SPI while FALSE; no WdfInterruptDisable/Enable.
    //
    BOOLEAN InterruptReady;

    //
    // Display-off owns a framework IRQ mask while the controller is asleep.
    // This gate is checked before ISR storm accounting, so an asserted
    // level IRQ from sleeping silicon cannot trip/re-arm the P3 guard.
    //
    volatile LONG DisplayIrqMasked;
    // Serializes complete display setting transitions. ControllerLock cannot
    // serve this role because WdfInterruptDisable must run without it held.
    WDFWAITLOCK DisplayPowerLock;

    //
    // Level-triggered IRQ storm guard: >1000 IRQs in 1 s disables from its
    // work item, then re-enables after a bounded cooldown. Three trips/minute
    // remain disabled until D0Entry.
    //
    LARGE_INTEGER StormWindowStart;
    ULONG StormWindowCount;
    volatile LONG StormTripped;
    LARGE_INTEGER StormTripWindowStart;
    ULONG StormTripCount;
    BOOLEAN StormDisabled;
    WDFWORKITEM StormWorkItem;

    //
    // P3.1: set (interlocked) in EvtDeviceD0ExitPreInterruptsDisabled and
    // ReleaseHardware, before KMDF disconnects the interrupt; cleared in
    // D0Entry. Storm/recovery work items check it right before
    // WdfInterruptDisable/Enable and the reset. StormCooldownAbort wakes a
    // cooldown wait early so the teardown flush returns promptly.
    //
    volatile LONG TeardownStopping;
    KEVENT StormCooldownAbort;

#if FT_DIAG
    // P6 frame capture ring: appended from work item, published by heartbeat.
    KSPIN_LOCK       FtFrameRingLock;
    volatile ULONG   FtFrameRingIdx;
    FT_FRAME_ENTRY   FtFrameRing[FT_FRAME_RING_COUNT];
#endif
} DEVICE_EXTENSION, *PDEVICE_EXTENSION;

WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(DEVICE_EXTENSION, GetDeviceContext)
