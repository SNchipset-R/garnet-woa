/*++
    Copyright (c) Microsoft Corporation. All Rights Reserved. 
    Sample code. Dealpoint ID #843729.

    Module Name:

        device.h

    Abstract:

        Declarations of WDF device specific entry points

    Environment:

        Kernel mode

    Revision History:

--*/

#pragma once


EVT_WDF_DEVICE_D0_ENTRY OnD0Entry;

EVT_WDF_DEVICE_D0_EXIT OnD0Exit;

EVT_WDF_DEVICE_D0_EXIT_PRE_INTERRUPTS_DISABLED OnD0ExitPreInterruptsDisabled;

EVT_WDF_INTERRUPT_ISR OnInterruptIsr;

EVT_WDF_INTERRUPT_ENABLE OnInterruptEnable;

EVT_WDF_INTERRUPT_DISABLE OnInterruptDisable;

EVT_WDF_WORKITEM OnInterruptServiceWorkItem;

// 1.0.10.0: deferred storm mask (WdfInterruptDisable outside the ISR).
EVT_WDF_WORKITEM OnStormDisableWorkItem;
EVT_WDF_WORKITEM OnRecoveryWorkItem;

// Called once the chip-ID probe succeeds (ftinternal.c): sets
// InterruptReady only (1.0.10.0). Never called on the inert/FtDisableSpi path.
VOID
TchArmInterruptAfterChipId(
    IN WDFDEVICE FxDevice
);

// Called after a failed SPI frame read. It only queues PASSIVE recovery;
// the ISR never resets GPIO or waits.
VOID
TchNoteFrameFailure(
    IN WDFDEVICE FxDevice,
    IN NTSTATUS Status
);
VOID
TchNoteFrameSuccess(
    IN WDFDEVICE FxDevice
);

// PASSIVE only. Display-off has already set DisplayIrqMasked and disabled the
// framework interrupt before this flushes bounded storm/recovery work.
VOID
TchQuiesceDisplayWork(
    IN WDFDEVICE Device
);

// Reset P3 storm/recovery accounting after a successful display-on reprobe.
VOID
TchResetRecoveryAndStormState(
    IN WDFDEVICE Device
);

EVT_WDF_DEVICE_PREPARE_HARDWARE OnPrepareHardware;

EVT_WDF_DEVICE_RELEASE_HARDWARE OnReleaseHardware;

NTSTATUS TchResetController(IN WDFDEVICE Device);
