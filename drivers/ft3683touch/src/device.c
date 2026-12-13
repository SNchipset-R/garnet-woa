/*++
    Copyright (c) Microsoft Corporation. All Rights Reserved.
    Copyright (c) Bingxing Wang. All Rights Reserved.
    Copyright (c) LumiaWoA authors. All Rights Reserved.

    Module Name:

        device.c

    Abstract:

        Code for handling WDF device-specific requests

    Environment:

        Kernel mode

    Revision History:

--*/

#include <internal.h>
#include <controller.h>
#include <device.h>
#include <_spb.h>
#include <idle.h>
#include <hid.h>
#include <gpio.h>
#include <device.h>
#include <chip/ftinternal.h>
#include <report.h>
#include <touch_power/touch_power.h>
#include <breadcrumbs.h>

#ifdef ALLOC_PRAGMA
#pragma alloc_text(PAGE, OnD0Exit)
#endif

// 1.0.10.0 storm guard: 1 s window (KeQueryInterruptTime, 100 ns units),
// 1000 IRQs. Chip report rate <= ~240 Hz, so only a stuck-asserted line trips.
#define FT_IRQ_STORM_WINDOW_100NS (10LL * 1000 * 1000)
#define FT_IRQ_STORM_THRESHOLD 1000
#define FT_STORM_COOLDOWN_MS 2000
#define FT_STORM_MAX_TRIPS_PER_MINUTE 3
#define FT_RECOVERY_FAILURE_THRESHOLD 5
#define FT_RECOVERY_WINDOW_100NS (60LL * 10 * 1000 * 1000)
#define FT_RECOVERY_MAX_PER_MINUTE 3

VOID
TchResetRecoveryAndStormState(IN WDFDEVICE Device)
{
    PDEVICE_EXTENSION devContext = GetDeviceContext(Device);
    devContext->StormWindowStart.QuadPart = 0;
    devContext->StormWindowCount = 0;
    devContext->StormTripWindowStart.QuadPart = 0;
    devContext->StormTripCount = 0;
    devContext->StormDisabled = FALSE;
    InterlockedExchange(&devContext->StormTripped, 0);
    InterlockedExchange(&devContext->ConsecutiveFrameFailures, 0);
    InterlockedExchange(&devContext->RecoveryQueued, 0);
    devContext->RecoveryDisabled = FALSE;
    devContext->RecoveryWindowStart.QuadPart = 0;
    devContext->RecoveryCount = 0;
}

VOID
TchQuiesceDisplayWork(IN WDFDEVICE Device)
{
    PDEVICE_EXTENSION devContext = GetDeviceContext(Device);
    // A storm worker may already be in its bounded cooldown. Wake it before
    // flushing; DisplayIrqMasked prevents it from re-enabling the line.
    KeSetEvent(&devContext->StormCooldownAbort, IO_NO_INCREMENT, FALSE);
    // A deferred first-service may be queued by HIDCLASS after D0Entry.
    // DisplayIrqMasked is set before this routine, so it must not access SPI
    // while display-off sleeps the IC and requests rail-off.
    if (devContext->InterruptServiceWorkItem != NULL)
        WdfWorkItemFlush(devContext->InterruptServiceWorkItem);
    if (devContext->StormWorkItem != NULL)
        WdfWorkItemFlush(devContext->StormWorkItem);
    if (devContext->RecoveryWorkItem != NULL)
        WdfWorkItemFlush(devContext->RecoveryWorkItem);
    if (InterlockedCompareExchange(&devContext->TeardownStopping, 0, 0) == 0)
        KeClearEvent(&devContext->StormCooldownAbort);
}

// P3.1: teardown gate for storm/recovery work items (PASSIVE). Sets the
// stopping flag, aborts a storm cooldown wait, then flushes both work
// items. Bounded: cooldown wakes at once; recovery = reset (210 ms) +
// probe (<= ~1.3 s) + bounded SPI/GPIO timeouts. Idempotent.
static VOID
FtStopRecoveryAndStormWork(IN PDEVICE_EXTENSION devContext)
{
    InterlockedExchange(&devContext->TeardownStopping, 1);
    KeSetEvent(&devContext->StormCooldownAbort, IO_NO_INCREMENT, FALSE);
    if (devContext->StormWorkItem != NULL)
        WdfWorkItemFlush(devContext->StormWorkItem);
    if (devContext->RecoveryWorkItem != NULL)
        WdfWorkItemFlush(devContext->RecoveryWorkItem);
}

NTSTATUS
OnD0ExitPreInterruptsDisabled(
    IN WDFDEVICE Device,
    IN WDF_POWER_DEVICE_STATE TargetState
)
/*++
  P3.1: runs before KMDF disables/disconnects the interrupt, so no storm
  re-arm (WdfInterruptEnable) or recovery reset can race that disconnect.
  Never fails (see OnD0Exit).
--*/
{
    UNREFERENCED_PARAMETER(TargetState);
    FtStopRecoveryAndStormWork(GetDeviceContext(Device));
    // Drain an already-running display callback after closing its final
    // re-enable check with TeardownStopping.
    WdfWaitLockAcquire(GetDeviceContext(Device)->DisplayPowerLock, NULL);
    WdfWaitLockRelease(GetDeviceContext(Device)->DisplayPowerLock);
    return STATUS_SUCCESS;
}

VOID
TchNoteFrameFailure(IN WDFDEVICE FxDevice, IN NTSTATUS Status)
{
    PDEVICE_EXTENSION devContext = GetDeviceContext(FxDevice);

    FT3683_CONTROLLER_CONTEXT* controller =
        (FT3683_CONTROLLER_CONTEXT*)devContext->TouchContext;

    UNREFERENCED_PARAMETER(Status);
    if (devContext->InterruptServiceStopping || devContext->RecoveryDisabled ||
        InterlockedCompareExchange(&devContext->DisplayIrqMasked, 0, 0) != 0 ||
        InterlockedCompareExchange(&devContext->TeardownStopping, 0, 0) != 0)
        return;

    // P3.1: never queue recovery for a sleeping chip / display off.
    // Callers hold ControllerLock, so DisplayOff/DevicePowerState are stable.
    if (controller == NULL || controller->DisplayOff ||
        controller->DevicePowerState != PowerDeviceD0)
    {
        InterlockedExchange(&devContext->ConsecutiveFrameFailures, 0);
        return;
    }

    if (InterlockedIncrement(&devContext->ConsecutiveFrameFailures) >=
        FT_RECOVERY_FAILURE_THRESHOLD &&
        InterlockedCompareExchange(&devContext->RecoveryQueued, 1, 0) == 0)
    {
        WdfWorkItemEnqueue(devContext->RecoveryWorkItem);
    }
}

VOID
TchNoteFrameSuccess(IN WDFDEVICE FxDevice)
{
    InterlockedExchange(&GetDeviceContext(FxDevice)->ConsecutiveFrameFailures, 0);
}

BOOLEAN
OnInterruptIsr(
    IN WDFINTERRUPT Interrupt,
    IN ULONG MessageID
)
/*++

  Routine Description:

    This routine responds to interrupts generated by the
    controller. If one is recognized, it queues a DPC for
    processing.

    This is a PASSIVE_LEVEL ISR. ACPI should specify
    level-triggered interrupts for the FT3683G.

  Arguments:

    Interrupt - a handle to a framework interrupt object
    MessageID - message number identifying the device's
        hardware interrupt message (if using MSI)

  Return Value:

    TRUE if interrupt recognized.

--*/
{
    PDEVICE_EXTENSION devContext;
    NTSTATUS status;

    UNREFERENCED_PARAMETER(MessageID);

    Trace(
        TRACE_LEVEL_ERROR,
        TRACE_REPORTING,
        "OnInterruptIsr - Entry");

    status = STATUS_SUCCESS;
    devContext = GetDeviceContext(WdfInterruptGetDevice(Interrupt));

    FtBreadcrumbIncrementIrqCount(devContext->FxDevice);

    //
    // 1.0.10.0: storm already tripped -> masking is pending in the work
    // item; ack without SPI. Never call WdfInterruptDisable/Enable or
    // anything taking the interrupt lock here: this passive ISR runs with
    // that lock held, and disconnect waits for the ISR -> self-deadlock
    // (1.0.9.0 dump: StormWindowCount=51, stage 30 never written).
    //
    if (InterlockedCompareExchange(&devContext->DisplayIrqMasked, 0, 0) != 0 ||
        devContext->StormTripped != 0 || devContext->RecoveryQueued != 0)
    {
        goto exit;
    }

    {
        LARGE_INTEGER now;
        now.QuadPart = (LONGLONG)KeQueryInterruptTime();

        if (devContext->StormWindowStart.QuadPart == 0 ||
            (now.QuadPart - devContext->StormWindowStart.QuadPart) > FT_IRQ_STORM_WINDOW_100NS)
        {
            devContext->StormWindowStart = now;
            devContext->StormWindowCount = 0;
        }

        devContext->StormWindowCount++;

        if (devContext->StormWindowCount > FT_IRQ_STORM_THRESHOLD &&
            InterlockedCompareExchange(&devContext->StormTripped, 1, 0) == 0)
        {
            // Defer framework masking: this passive ISR holds its lock.
            FtBreadcrumbSetDeviceStage(devContext->FxDevice, 30, L"IrqStorm:Tripped", STATUS_SUCCESS);
            WdfWorkItemEnqueue(devContext->StormWorkItem);
            goto exit;
        }
    }

    //
    // 1.0.10.0: replaces the WdfInterruptDisable in EvtInterruptEnable.
    // Not armed (chip ID not confirmed) or inert: ack only, no SPI. A
    // stuck level line is then caught by the storm guard above.
    //
    if (!devContext->InterruptReady)
    {
        goto exit;
    }

    //
    // Service touch interrupts.
    //
    status = Ft3683ServiceInterrupts(
        devContext->TouchContext,
        &devContext->SpbContext,
        &devContext->ReportContext);

    if (!NT_SUCCESS(status))
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_REPORTING,
            "Error servicing interrupts - 0x%08lX",
            status);
        goto exit;
    }

exit:
    return TRUE;
}

VOID
OnInterruptServiceWorkItem(
    IN WDFWORKITEM WorkItem
)
{
    PDEVICE_EXTENSION devContext;
    NTSTATUS status;

    devContext = GetDeviceContext(WdfWorkItemGetParentObject(WorkItem));
    // This is not a framework ISR: it can outlive interrupt disconnect and
    // must not issue SPI after display-off or D0 teardown has begun.
    if (devContext->InterruptServiceStopping ||
        !devContext->InterruptReady ||
        InterlockedCompareExchange(&devContext->DisplayIrqMasked, 0, 0) != 0 ||
        InterlockedCompareExchange(&devContext->TeardownStopping, 0, 0) != 0)
    {
        return;
    }
    status = Ft3683ServiceInterrupts(
        devContext->TouchContext,
        &devContext->SpbContext,
        &devContext->ReportContext);

    if (!NT_SUCCESS(status))
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_REPORTING,
            "Error servicing deferred interrupts - 0x%08lX",
            status);
    }
}

VOID
OnStormDisableWorkItem(
    IN WDFWORKITEM WorkItem
)
{
    PDEVICE_EXTENSION devContext;
    LARGE_INTEGER now, interval;

    devContext = GetDeviceContext(WdfWorkItemGetParentObject(WorkItem));

    if (devContext->InterruptServiceStopping ||
        InterlockedCompareExchange(&devContext->DisplayIrqMasked, 0, 0) != 0 ||
        InterlockedCompareExchange(&devContext->TeardownStopping, 0, 0) != 0)
    {
        // Teardown in progress: framework disconnects the interrupt itself.
        FtBreadcrumbSetDeviceStage(devContext->FxDevice, 31, L"IrqStorm:SkipStopping", STATUS_SUCCESS);
        return;
    }

    now.QuadPart = (LONGLONG)KeQueryInterruptTime();
    if (devContext->StormTripWindowStart.QuadPart == 0 ||
        now.QuadPart - devContext->StormTripWindowStart.QuadPart > FT_RECOVERY_WINDOW_100NS)
    {
        devContext->StormTripWindowStart = now;
        devContext->StormTripCount = 0;
    }
    devContext->StormTripCount++;
    // P3.1: re-check right before touching the framework interrupt.
    if (InterlockedCompareExchange(&devContext->TeardownStopping, 0, 0) != 0)
        return;
    WdfInterruptDisable(devContext->InterruptObject);
    if (devContext->StormTripCount >= FT_STORM_MAX_TRIPS_PER_MINUTE)
    {
        devContext->StormDisabled = TRUE;
        FtBreadcrumbSetDeviceStage(devContext->FxDevice, 32, L"IrqStorm:Disabled", STATUS_SUCCESS);
        return;
    }

    FtBreadcrumbSetDeviceStage(devContext->FxDevice, 31, L"IrqStorm:Cooldown", STATUS_SUCCESS);
    interval.QuadPart = -(LONGLONG)FT_STORM_COOLDOWN_MS * 10000;
    // P3.1: abortable cooldown (teardown sets StormCooldownAbort).
    (VOID)KeWaitForSingleObject(&devContext->StormCooldownAbort, Executive,
        KernelMode, FALSE, &interval);
    if (!devContext->InterruptServiceStopping && !devContext->StormDisabled &&
        InterlockedCompareExchange(&devContext->DisplayIrqMasked, 0, 0) == 0 &&
        InterlockedCompareExchange(&devContext->TeardownStopping, 0, 0) == 0)
    {
        devContext->StormWindowStart.QuadPart = 0;
        devContext->StormWindowCount = 0;
        InterlockedExchange(&devContext->StormTripped, 0);
        (VOID)WdfInterruptEnable(devContext->InterruptObject);
        FtBreadcrumbSetDeviceStage(devContext->FxDevice, 32, L"IrqStorm:Rearmed", STATUS_SUCCESS);
    }
}

VOID
OnRecoveryWorkItem(IN WDFWORKITEM WorkItem)
{
    PDEVICE_EXTENSION devContext = GetDeviceContext(WdfWorkItemGetParentObject(WorkItem));
    FT3683_CONTROLLER_CONTEXT* controller;
    DETECTED_OBJECTS noContacts;
    LARGE_INTEGER now;
    NTSTATUS status;

    if (devContext->InterruptServiceStopping || devContext->TouchContext == NULL ||
        InterlockedCompareExchange(&devContext->DisplayIrqMasked, 0, 0) != 0 ||
        InterlockedCompareExchange(&devContext->TeardownStopping, 0, 0) != 0)
        goto exit;

    controller = (FT3683_CONTROLLER_CONTEXT*)devContext->TouchContext;
    WdfWaitLockAcquire(controller->ControllerLock, NULL);
    // P3.1: re-check under the lock, right before the reset. Display off /
    // chip asleep: skip without consuming a recovery slot, drop the count.
    if (devContext->InterruptServiceStopping ||
        InterlockedCompareExchange(&devContext->DisplayIrqMasked, 0, 0) != 0 ||
        InterlockedCompareExchange(&devContext->TeardownStopping, 0, 0) != 0)
    {
        WdfWaitLockRelease(controller->ControllerLock);
        goto exit;
    }
    if (controller->DisplayOff || controller->DevicePowerState != PowerDeviceD0)
    {
        InterlockedExchange(&devContext->ConsecutiveFrameFailures, 0);
        WdfWaitLockRelease(controller->ControllerLock);
        goto exit;
    }

    now.QuadPart = (LONGLONG)KeQueryInterruptTime();
    if (devContext->RecoveryWindowStart.QuadPart == 0 ||
        now.QuadPart - devContext->RecoveryWindowStart.QuadPart > FT_RECOVERY_WINDOW_100NS)
    {
        devContext->RecoveryWindowStart = now;
        devContext->RecoveryCount = 0;
    }
    if (devContext->RecoveryCount >= FT_RECOVERY_MAX_PER_MINUTE)
    {
        devContext->RecoveryDisabled = TRUE;
        WdfWaitLockRelease(controller->ControllerLock);
        goto exit;
    }
    devContext->RecoveryCount++;

    devContext->InterruptReady = FALSE;
    RtlZeroMemory(&noContacts, sizeof(noContacts));
    (VOID)ReportObjects(&devContext->ReportContext, noContacts);
    status = TchResetController(devContext->FxDevice);
    if (NT_SUCCESS(status))
        status = TchStartDevice(controller, &devContext->SpbContext);
    if (!NT_SUCCESS(status) || controller->SpiDisabled)
        devContext->InterruptReady = FALSE;
    else
        InterlockedExchange(&devContext->ConsecutiveFrameFailures, 0);
    if (devContext->RecoveryCount >= FT_RECOVERY_MAX_PER_MINUTE)
        devContext->RecoveryDisabled = TRUE;
    WdfWaitLockRelease(controller->ControllerLock);

exit:
    InterlockedExchange(&devContext->RecoveryQueued, 0);
}

NTSTATUS
OnInterruptEnable(
    IN WDFINTERRUPT Interrupt,
    IN WDFDEVICE AssociatedDevice
)
/*++

  1.0.10.0: no WdfInterruptDisable here any more. EvtInterruptEnable runs
  inside the framework's connect/enable sequence with the interrupt lock
  held; calling WdfInterruptDisable re-enters the same FxInterrupt
  disconnect path (waits on the lock/ISR it is part of) -> deadlock risk.
  Gate instead: the ISR acks without SPI while !InterruptReady, and the
  deferred storm guard masks a stuck line. Normally InterruptReady is
  already TRUE here: chip-ID runs in EvtDeviceD0Entry, which KMDF calls
  before it connects interrupts.

--*/
{
    PDEVICE_EXTENSION devContext = GetDeviceContext(AssociatedDevice);

    UNREFERENCED_PARAMETER(Interrupt);

    if (!devContext->InterruptReady)
    {
        FtBreadcrumbSetDeviceStage(AssociatedDevice, 29, L"IntEnable:NotReady", STATUS_SUCCESS);
    }

    return STATUS_SUCCESS;
}

NTSTATUS
OnInterruptDisable(
    IN WDFINTERRUPT Interrupt,
    IN WDFDEVICE AssociatedDevice
)
{
    UNREFERENCED_PARAMETER(Interrupt);
    UNREFERENCED_PARAMETER(AssociatedDevice);
    // 1.0.10.0: RAM-only teardown marker (framework disconnect path; no
    // locks, no waits, no SPI).
    FtBreadcrumbRamUpdate(40, "IntDisable", 0, STATUS_SUCCESS, NULL, 0);
    return STATUS_SUCCESS;
}

VOID
TchArmInterruptAfterChipId(
    IN WDFDEVICE FxDevice
)
/*++
  1.0.10.0: flag only. Callers (Ft3683ProbeChipId via TchStartDevice)
  hold ControllerLock (D0Entry or display-on power callback); the ISR also
  takes ControllerLock, so WdfInterruptEnable (reconnect, waits on ISR)
  here could deadlock. In D0Entry the framework connects after we return.
--*/
{
    PDEVICE_EXTENSION devContext = GetDeviceContext(FxDevice);

    devContext->InterruptReady = TRUE;
    FtBreadcrumbSetDeviceStage(FxDevice, 29, L"InterruptEnable:Armed", STATUS_SUCCESS);
}

NTSTATUS
OnD0Entry(
    IN WDFDEVICE Device,
    IN WDF_POWER_DEVICE_STATE PreviousState
)
/*++

Routine Description:

    This routine will power on the hardware

Arguments:

    Device - WDF device to power on
    PreviousState - Prior power state

Return Value:

    NTSTATUS indicating success or failure

*/
{
    NTSTATUS status;
    PDEVICE_EXTENSION devContext;

    devContext = GetDeviceContext(Device);

    UNREFERENCED_PARAMETER(PreviousState);

    FtBreadcrumbSetDeviceStage(Device, 20, L"D0Entry:Begin", STATUS_SUCCESS);

    // 1.0.10.0: fresh storm guard per D0 cycle (framework reconnects the
    // interrupt after D0Entry; ISR not running yet).
    TchResetRecoveryAndStormState(Device);
    devContext->InterruptServiceStopping = FALSE;
    // P3.1: work items were flushed at the last teardown; re-open the gate.
    KeClearEvent(&devContext->StormCooldownAbort);
    InterlockedExchange(&devContext->TeardownStopping, 0);

    if (devContext->TouchContext == NULL)
    {
        FtBreadcrumbSetDeviceStage(Device, 21, L"D0Entry:NoCtx", STATUS_DEVICE_NOT_READY);
        return STATUS_DEVICE_NOT_READY;
    }

    // A setting callback performs a full rail/reset transition; do not race
    // that sequence with the PnP D0 reset path.
    WdfWaitLockAcquire(devContext->DisplayPowerLock, NULL);
    status = TchWakeDevice(devContext->TouchContext, &devContext->SpbContext);

    FtBreadcrumbSetDeviceStage(Device, 21, L"D0Entry:WakeDevice", status);

    if (!NT_SUCCESS(status))
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_POWER,
            "Error setting device to D0 - 0x%08lX",
            status);
    }

    //
    // N.B. The FT3683G IRQ is level-triggered, but cannot be enabled in
    //      ACPI until passive-level interrupt handling is added to the driver.
    //      Service chip in case we missed an edge during D3 or boot-up.
    //
    devContext->ServiceInterruptsAfterD0Entry = TRUE;

    //
    // Complete any pending Idle IRPs
    //
    TchCompleteIdleIrp(devContext);

    WdfWaitLockRelease(devContext->DisplayPowerLock);
    return status;
}

NTSTATUS
OnD0Exit(
    IN WDFDEVICE Device,
    IN WDF_POWER_DEVICE_STATE TargetState
)
/*++

Routine Description:

    This routine will power down the hardware

Arguments:

    Device - WDF device to power off

    PreviousState - Prior power state

Return Value:

    NTSTATUS indicating success or failure

*/
{
    NTSTATUS status;
    PDEVICE_EXTENSION devContext;

    PAGED_CODE();

    devContext = GetDeviceContext(Device);

    UNREFERENCED_PARAMETER(TargetState);

    // 1.0.10.0 teardown markers (RAM only). Interrupt is already
    // disconnected here (KMDF disconnects before EvtDeviceD0Exit), so no
    // ISR holds ControllerLock; other holders (service work item, power
    // callback) are bounded by FTS_SPB_TIMEOUT_MS x retries + fixed delays.
    FtBreadcrumbRamUpdate(41, "D0Exit:Enter", (ULONG)TargetState, STATUS_SUCCESS, NULL, 0);

    // Continuous-report timer must not fire into a powered-down stack.
    devContext->InterruptServiceStopping = TRUE;
    // Already done in OnD0ExitPreInterruptsDisabled; idempotent re-flush.
    FtStopRecoveryAndStormWork(devContext);
    ReportStopContinuousSimulationTimer(Device, FALSE);

    if (devContext->TouchContext == NULL)
    {
        FtBreadcrumbRamUpdate(42, "D0Exit:NoCtx", 0, STATUS_SUCCESS, NULL, 0);
        return STATUS_SUCCESS;
    }

    status = TchStandbyDevice(devContext->TouchContext, &devContext->SpbContext, &devContext->ReportContext);

    if (!NT_SUCCESS(status))
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_POWER,
            "Error exiting D0 - 0x%08lX", 
            status);
    }

    FtBreadcrumbRamUpdate(42, "D0Exit:Exit", 0, status, NULL, 0);

    // 1.0.10.0: never fail D0Exit. A failed Dx transition is not retried
    // and can surface as DRIVER_POWER_STATE_FAILURE / stuck remove; the chip
    // is reset on the next D0Entry anyway.
    return STATUS_SUCCESS;
}

NTSTATUS SetGPIO(WDFIOTARGET gpio, unsigned char* value)
{
    NTSTATUS status = STATUS_SUCCESS;
    WDF_MEMORY_DESCRIPTOR inputDescriptor, outputDescriptor;
    WDF_REQUEST_SEND_OPTIONS sendOptions;

    WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&inputDescriptor, value, 1);
    WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&outputDescriptor, value, 1);

    // 1.0.10.0: bounded (was infinite); runs under ControllerLock.
    WDF_REQUEST_SEND_OPTIONS_INIT(&sendOptions, WDF_REQUEST_SEND_OPTION_TIMEOUT);
    WDF_REQUEST_SEND_OPTIONS_SET_TIMEOUT(&sendOptions, WDF_REL_TIMEOUT_IN_MS(500));
    status = WdfIoTargetSendIoctlSynchronously(gpio, NULL, IOCTL_GPIO_WRITE_PINS, &inputDescriptor, &outputDescriptor, &sendOptions, NULL);

    return status;
}

NTSTATUS OpenIOTarget(PDEVICE_EXTENSION ctx, LARGE_INTEGER res, ACCESS_MASK use, WDFIOTARGET* target)
{
    NTSTATUS status = STATUS_SUCCESS;
    WDF_OBJECT_ATTRIBUTES ObjectAttributes;
    WDF_IO_TARGET_OPEN_PARAMS OpenParams;
    UNICODE_STRING ReadString;
    WCHAR ReadStringBuffer[260];

    Trace(TRACE_LEVEL_INFORMATION, TRACE_DRIVER, "OpenIOTarget Entry");

    RtlInitEmptyUnicodeString(&ReadString,
        ReadStringBuffer,
        sizeof(ReadStringBuffer));

    status = RESOURCE_HUB_CREATE_PATH_FROM_ID(&ReadString,
        res.LowPart,
        res.HighPart);
    if (!NT_SUCCESS(status)) {
        Trace(TRACE_LEVEL_INFORMATION, TRACE_DRIVER, "RESOURCE_HUB_CREATE_PATH_FROM_ID failed 0x%x", status);
        goto Exit;
    }

    WDF_OBJECT_ATTRIBUTES_INIT(&ObjectAttributes);
    ObjectAttributes.ParentObject = ctx->FxDevice;

    *target = NULL;
    status = WdfIoTargetCreate(ctx->FxDevice, &ObjectAttributes, target);
    if (!NT_SUCCESS(status)) {
        *target = NULL;
        Trace(TRACE_LEVEL_INFORMATION, TRACE_DRIVER, "WdfIoTargetCreate failed 0x%x", status);
        goto Exit;
    }

    WDF_IO_TARGET_OPEN_PARAMS_INIT_OPEN_BY_NAME(&OpenParams, &ReadString, use);
    status = WdfIoTargetOpen(*target, &OpenParams);
    if (!NT_SUCCESS(status)) {
        Trace(TRACE_LEVEL_INFORMATION, TRACE_DRIVER, "WdfIoTargetOpen failed 0x%x", status);
        // 1.0.10.0: don't keep an unopened handle (ReleaseHardware closes it).
        WdfObjectDelete(*target);
        *target = NULL;
        goto Exit;
    }

Exit:
    Trace(TRACE_LEVEL_INFORMATION, TRACE_DRIVER, "OpenIOTarget Exit");
    return status;
}

NTSTATUS
TchResetController(IN WDFDEVICE Device)
{
    PDEVICE_EXTENSION devContext = GetDeviceContext(Device);
    NTSTATUS status;
    unsigned char value = 0;
    LARGE_INTEGER interval;

    if (!devContext->HasResetGpio || devContext->ResetGpio == NULL)
    {
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }

    status = SetGPIO(devContext->ResetGpio, &value);
    if (!NT_SUCCESS(status))
    {
        return status;
    }
    interval.QuadPart = -1 * 10000;
    KeDelayExecutionThread(KernelMode, FALSE, &interval);

    value = 1;
    status = SetGPIO(devContext->ResetGpio, &value);
    if (!NT_SUCCESS(status))
    {
        FtBreadcrumbSetDeviceStage(Device, 22, L"ResetPulse", status);
        return status;
    }
    interval.QuadPart = -200 * 10000;
    KeDelayExecutionThread(KernelMode, FALSE, &interval);
    FtBreadcrumbSetDeviceStage(Device, 22, L"ResetPulse", STATUS_SUCCESS);
    return STATUS_SUCCESS;
}

NTSTATUS
OnPrepareHardware(
    IN WDFDEVICE FxDevice,
    IN WDFCMRESLIST FxResourcesRaw,
    IN WDFCMRESLIST FxResourcesTranslated
)
/*++

  Routine Description:

    This routine is called by the PnP manager and supplies thie device instance
    with it's SPB resources (CmResourceTypeConnection) needed to find the SPI
    driver.

  Arguments:

    FxDevice - a handle to the framework device object
    FxResourcesRaw - list of translated hardware resources that
        the PnP manager has assigned to the device
    FxResourcesTranslated - list of raw hardware resources that
        the PnP manager has assigned to the device

  Return Value:

    NTSTATUS indicating sucess or failure

--*/
{
    NTSTATUS status;
    PCM_PARTIAL_RESOURCE_DESCRIPTOR res;
    PDEVICE_EXTENSION devContext;
    ULONG resourceCount;
    ULONG i;

    UNREFERENCED_PARAMETER(FxResourcesRaw);

    // G30 diagnostic only: start the 1 ms CNTVCT heartbeat before any SPB
    // work, so a hang at stage 24/36 has an independent progress record.
    FtHeartbeatStart(FxDevice);

    status = STATUS_INSUFFICIENT_RESOURCES;
    devContext = GetDeviceContext(FxDevice);

    //
    // Get the resource hub connection ID of the SPI controller
    //
    resourceCount = WdfCmResourceListGetCount(FxResourcesTranslated);

    for (i = 0; i < resourceCount; i++)
    {
        res = WdfCmResourceListGetDescriptor(FxResourcesTranslated, i);

        if (res->Type == CmResourceTypeConnection &&
            res->u.Connection.Class == CM_RESOURCE_CONNECTION_CLASS_SERIAL &&
            res->u.Connection.Type == CM_RESOURCE_CONNECTION_TYPE_SERIAL_SPI)
        {
            devContext->SpbContext.ResHubId.LowPart =
                res->u.Connection.IdLowPart;
            devContext->SpbContext.ResHubId.HighPart =
                res->u.Connection.IdHighPart;

            status = STATUS_SUCCESS;
        }

        if (res->Type == CmResourceTypeConnection &&
            res->u.Connection.Class == CM_RESOURCE_CONNECTION_CLASS_GPIO &&
            res->u.Connection.Type == CM_RESOURCE_CONNECTION_TYPE_GPIO_IO)
        {
            devContext->ResetGpioId.LowPart =
                res->u.Connection.IdLowPart;
            devContext->ResetGpioId.HighPart =
                res->u.Connection.IdHighPart;

            devContext->HasResetGpio = TRUE;
        }
    }

    FtBreadcrumbSetDeviceStage(FxDevice, 10, L"PrepareHardware:ResourceScan", status);

    if (!NT_SUCCESS(status))
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_INIT,
            "Error finding CmResourceTypeConnection resource - 0x%08lX",
            status);

        goto exit;
    }

    if (!devContext->HasResetGpio)
    {
        status = STATUS_DEVICE_CONFIGURATION_ERROR;
        FtBreadcrumbSetDeviceStage(FxDevice, 11, L"PrepareHardware:NoResetGpio", status);
        goto exit;
    }

    status = OpenIOTarget(devContext, devContext->ResetGpioId, GENERIC_READ | GENERIC_WRITE, &devContext->ResetGpio);
    FtBreadcrumbSetDeviceStage(FxDevice, 11, L"PrepareHardware:ResetGpioOpen", status);
    if (!NT_SUCCESS(status))
    {
        Trace(TRACE_LEVEL_ERROR, TRACE_DRIVER, "OpenIOTarget failed for Reset GPIO 0x%x", status);
        goto exit;
    }

    //
    // Initialize Spb so the driver can issue reads/writes
    //
    status = SpbTargetInitialize(FxDevice, &devContext->SpbContext);
    FtBreadcrumbSetDeviceStage(FxDevice, 12, L"PrepareHardware:SpbInit", status);

    if (!NT_SUCCESS(status))
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_INIT,
            "Error in Spb initialization - 0x%08lX", 
            status);

        goto exit;
    }

    //
    // Initialize Touch Power so the driver can issue power state changes
    //
    status = PowerInitialize(FxDevice);
    FtBreadcrumbSetDeviceStage(FxDevice, 13, L"PrepareHardware:PowerInit", status);

    if (!NT_SUCCESS(status))
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_INIT,
            "Error in touch power initialization - 0x%08lX",
            status);

        goto exit;
    }

    //
    // Get screen properties and populate context
    //
    TchGetScreenProperties(&devContext->ReportContext.Props);

    //
    // Prepare the hardware for touch scanning
    //
    status = TchAllocateContext(&devContext->TouchContext, FxDevice);
    FtBreadcrumbSetDeviceStage(FxDevice, 14, L"PrepareHardware:AllocateContext", status);

    if (!NT_SUCCESS(status))
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_INIT,
            "Error allocating touch context - 0x%08lX", 
            status);

        goto exit;
    }

    //
    // 50 ms continuous-report simulation timer (used only if
    // Props.TouchHardwareLacksContinuousReporting)
    //
    status = ReportConfigureContinuousSimulationTimer(devContext->FxDevice);
    FtBreadcrumbSetDeviceStage(FxDevice, 16, L"PrepareHardware:ContinuousTimer", status);

    if (!NT_SUCCESS(status))
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_INIT,
            "Error configuring continuous timer - 0x%08lX",
            status);

        goto exit;
    }

    status = PoRegisterPowerSettingCallback(
        NULL,
        &GUID_ACDC_POWER_SOURCE,
        TchPowerSettingCallback,
        devContext,
        &devContext->PoFxPowerSettingCallbackHandle1
    );
    FtBreadcrumbSetDeviceStage(FxDevice, 17, L"PrepareHardware:PowerCallback1", status);

    if (!NT_SUCCESS(status))
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_INIT,
            "Error registering power setting callback (1) - 0x%08lX",
            status);

        goto exit;
    }

    status = PoRegisterPowerSettingCallback(
        NULL,
        &GUID_CONSOLE_DISPLAY_STATE,
        TchPowerSettingCallback,
        devContext,
        &devContext->PoFxPowerSettingCallbackHandle2
    );
    FtBreadcrumbSetDeviceStage(FxDevice, 18, L"PrepareHardware:PowerCallback2", status);

    if (!NT_SUCCESS(status))
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_INIT,
            "Error registering power setting callback (2) - 0x%08lX",
            status);

        goto exit;
    }

    FtBreadcrumbSetDeviceStage(FxDevice, 19, L"PrepareHardware:Done", STATUS_SUCCESS);

exit:

    if (!NT_SUCCESS(status))
    {
        // PrepareHardware failed: stop the heartbeat thread and wait for
        // it to exit (idempotent; ReleaseHardware may also call this).
        FtHeartbeatStop();
    }

    if (NT_SUCCESS(status))
    {
        KIRQL previousIrql;

        KeAcquireSpinLock(&devContext->InterruptServiceLock, &previousIrql);
        devContext->InterruptServiceStopping = FALSE;
        KeReleaseSpinLock(&devContext->InterruptServiceLock, previousIrql);
    }

    return status;
}

NTSTATUS
OnReleaseHardware(
    IN WDFDEVICE FxDevice,
    IN WDFCMRESLIST FxResourcesTranslated
)
/*++

  Routine Description:

    This routine cleans up any resources provided.

  Arguments:

    FxDevice - a handle to the framework device object
    FxResourcesRaw - list of translated hardware resources that
        the PnP manager has assigned to the device
    FxResourcesTranslated - list of raw hardware resources that
        the PnP manager has assigned to the device

  Return Value:

    NTSTATUS indicating sucesss or failure

--*/
{
    NTSTATUS status;
    PDEVICE_EXTENSION devContext;
    KIRQL previousIrql;

    UNREFERENCED_PARAMETER(FxResourcesTranslated);

    devContext = GetDeviceContext(FxDevice);

    //
    // 1.0.10.0: idempotent teardown. KMDF also calls this after a failed
    // PrepareHardware, so every handle may be NULL/partial. Each wait is
    // bounded or waits only on bounded work; RAM-only markers 43..49.
    // Interrupt is already disconnected (after D0Exit).
    //
    FtBreadcrumbRamUpdate(43, "Release:Enter", 0, STATUS_SUCCESS, NULL, 0);

    FtHeartbeatStop();  // bounded wait, see breadcrumbs.c
    FtBreadcrumbRamUpdate(44, "Release:HbStop", 0, STATUS_SUCCESS, NULL, 0);

    KeAcquireSpinLock(&devContext->InterruptServiceLock, &previousIrql);
    devContext->InterruptServiceStopping = TRUE;
    KeReleaseSpinLock(&devContext->InterruptServiceLock, previousIrql);
    InterlockedExchange(&devContext->TeardownStopping, 1);
    KeSetEvent(&devContext->StormCooldownAbort, IO_NO_INCREMENT, FALSE);

    // Unregister waits for in-flight power callbacks (which take
    // ControllerLock + bounded SPI); must precede TchFreeContext.
    if (devContext->PoFxPowerSettingCallbackHandle1 != NULL)
    {
        status = PoUnregisterPowerSettingCallback(devContext->PoFxPowerSettingCallbackHandle1);
        devContext->PoFxPowerSettingCallbackHandle1 = NULL;
        if (!NT_SUCCESS(status))
        {
            Trace(TRACE_LEVEL_ERROR, TRACE_INIT,
                "Error unregistering power setting callback - 0x%08lX", status);
        }
    }

    if (devContext->PoFxPowerSettingCallbackHandle2 != NULL)
    {
        status = PoUnregisterPowerSettingCallback(devContext->PoFxPowerSettingCallbackHandle2);
        devContext->PoFxPowerSettingCallbackHandle2 = NULL;
        if (!NT_SUCCESS(status))
        {
            Trace(TRACE_LEVEL_ERROR, TRACE_INIT,
                "Error unregistering power setting callback - 0x%08lX", status);
        }
    }
    FtBreadcrumbRamUpdate(45, "Release:PoUnreg", 0, STATUS_SUCCESS, NULL, 0);

    // Work items: enqueue is gated by InterruptServiceStopping (set above);
    // callbacks run bounded SPI only, never wait on this thread.
    if (devContext->InterruptServiceWorkItem != NULL)
    {
        WdfWorkItemFlush(devContext->InterruptServiceWorkItem);
    }
    if (devContext->StormWorkItem != NULL)
    {
        WdfWorkItemFlush(devContext->StormWorkItem);
    }
    if (devContext->RecoveryWorkItem != NULL)
    {
        WdfWorkItemFlush(devContext->RecoveryWorkItem);
    }
    ReportStopContinuousSimulationTimer(FxDevice, TRUE);
    FtBreadcrumbRamUpdate(46, "Release:WiFlush", 0, STATUS_SUCCESS, NULL, 0);

    status = STATUS_SUCCESS;
    if (devContext->TouchContext != NULL)
    {
        VOID* touchContext = devContext->TouchContext;

        // Clear first: HID IOCTLs (hid.c caps) check NULL.
        devContext->TouchContext = NULL;
        (VOID)TchStopDevice(touchContext, &devContext->SpbContext);
        (VOID)TchFreeContext(touchContext);
    }
    devContext->InterruptReady = FALSE;
    FtBreadcrumbRamUpdate(47, "Release:CtxFree", 0, STATUS_SUCCESS, NULL, 0);

    //
    // DeInitialize Touch Power
    //
    status = PowerDeInitialize(FxDevice);

    if (!NT_SUCCESS(status))
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_INIT,
            "Error in touch power deinitialization - 0x%08lX",
            status);
    }

    // Close exclusive targets now (not at device delete) so a restart or
    // a live driver swap can re-open them.
    SpbTargetDeinitialize(FxDevice, &devContext->SpbContext);
    if (devContext->ResetGpio != NULL)
    {
        WdfIoTargetClose(devContext->ResetGpio);
        WdfObjectDelete(devContext->ResetGpio);
        devContext->ResetGpio = NULL;
    }
    devContext->HasResetGpio = FALSE;
    FtBreadcrumbRamUpdate(48, "Release:Exit", 0, status, NULL, 0);

    // Never fail ReleaseHardware: failure leaves PnP state inconsistent.
    return STATUS_SUCCESS;
}
