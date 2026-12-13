/*++
    Copyright (c) Microsoft Corporation. All Rights Reserved.
    Copyright (c) Bingxing Wang. All Rights Reserved.
    Copyright (c) LumiaWoA authors. All Rights Reserved.

    Module Name:

        power.c

    Abstract:

        Contains FocalTech power-on and power-off functionality

    Environment:

        Kernel mode

    Revision History:

--*/

#include <controller.h>
#include <spb.h>
#include <chip/ftinternal.h>
#include <internal.h>
#include <device.h>
#include <touch_power/touch_power.h>

NTSTATUS
TchPowerSettingCallback(
    _In_ LPCGUID SettingGuid,
    _In_ PVOID Value,
    _In_ ULONG ValueLength,
    _Inout_opt_ PVOID Context
)
{
    NTSTATUS status = STATUS_SUCCESS;
    PDEVICE_EXTENSION devContext = NULL;
    FT3683_CONTROLLER_CONTEXT* ControllerContext = NULL;
    SPB_CONTEXT* SpbContext = NULL;

    if (Context == NULL)
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_POWER,
            "TchPowerSettingCallback: Context is NULL"
        );

        status = STATUS_INVALID_DEVICE_REQUEST;
        goto exit;
    }

    devContext = (PDEVICE_EXTENSION)Context;
    ControllerContext = (FT3683_CONTROLLER_CONTEXT*)devContext->TouchContext;
    SpbContext = &(devContext->SpbContext);

    //
    // Power Source change
    //
    if (IsEqualGUID(&GUID_ACDC_POWER_SOURCE, SettingGuid))
    {
        Trace(
            TRACE_LEVEL_INFORMATION,
            TRACE_POWER,
            "Power State Change Notification");

        if (ValueLength != sizeof(DWORD))
        {
            Trace(
                TRACE_LEVEL_ERROR,
                TRACE_POWER,
                "TchPowerSettingCallback: Unexpected value size."
            );

            status = STATUS_INVALID_DEVICE_REQUEST;
            goto exit;
        }

        DWORD PowerState = *(DWORD*)Value;
        switch (PowerState)
        {
        // On Battery
        case PoDc:
        case PoHot:
            Trace(
                TRACE_LEVEL_INFORMATION,
                TRACE_POWER,
                "On Battery Power");

            status = Ft3683ChangeChargerConnectedState(
                ControllerContext,
                SpbContext,
                0
            );

            if (!NT_SUCCESS(status))
            {
                Trace(
                    TRACE_LEVEL_ERROR,
                    TRACE_POWER,
                    "Error Changing Charger Connected state - 0x%08lX",
                    status);
                goto exit;
            }
            break;
        // Plugged In
        case PoAc:
            Trace(
                TRACE_LEVEL_INFORMATION,
                TRACE_POWER,
                "On External Power");

            status = Ft3683ChangeChargerConnectedState(
                ControllerContext,
                SpbContext,
                1
            );

            if (!NT_SUCCESS(status))
            {
                Trace(
                    TRACE_LEVEL_ERROR,
                    TRACE_POWER,
                    "Error Changing Charger Connected state - 0x%08lX",
                    status);
                goto exit;
            }
            break;
        default:
            Trace(
                TRACE_LEVEL_ERROR,
                TRACE_POWER,
                "Unknown power state - 0x%02X",
                PowerState);
        }
    }
    else if (IsEqualGUID(&GUID_CONSOLE_DISPLAY_STATE, SettingGuid))
    {
        Trace(
            TRACE_LEVEL_INFORMATION,
            TRACE_POWER,
            "Monitor State Change Notification");

        if (ValueLength != sizeof(DWORD))
        {
            Trace(
                TRACE_LEVEL_ERROR,
                TRACE_POWER,
                "TchPowerSettingCallback: Unexpected value size."
            );

            status = STATUS_INVALID_DEVICE_REQUEST;
            goto exit;
        }

        DWORD DisplayState = *(DWORD*)Value;
        DETECTED_OBJECTS released = { 0 };

        // Po setting callbacks can overlap and ControllerLock is deliberately
        // dropped around WdfInterruptDisable. Serialize the entire transition
        // so Off/On cannot complete in the inverse order.
        WdfWaitLockAcquire(devContext->DisplayPowerLock, NULL);

        // ReleaseHardware/D0ExitPreInterruptsDisabled owns teardown. Callback
        // unregistration waits for us, so do not begin a new display sequence.
        if (InterlockedCompareExchange(&devContext->TeardownStopping, 0, 0) != 0)
        {
            goto display_exit;
        }

        switch (DisplayState)
        {
        case 0:
            Trace(
                TRACE_LEVEL_INFORMATION,
                TRACE_POWER,
                "The Display is Off");

            WdfWaitLockAcquire(ControllerContext->ControllerLock, NULL);
            if (ControllerContext->DisplayOff)
            {
                WdfWaitLockRelease(ControllerContext->ControllerLock);
                break;
            }
            WdfWaitLockRelease(ControllerContext->ControllerLock);

            // PASSIVE callback: gate the ISR before storm accounting, then
            // disable from here (never from an ISR or ControllerLock holder).
            InterlockedExchange(&devContext->DisplayIrqMasked, 1);
            devContext->InterruptReady = FALSE;
            WdfInterruptDisable(devContext->InterruptObject);
            TchQuiesceDisplayWork(devContext->FxDevice);

            WdfWaitLockAcquire(ControllerContext->ControllerLock, NULL);
            if (!ControllerContext->DisplayOff && ControllerContext->DevicePowerState == PowerDeviceD0)
            {
                ReportObjects(&devContext->ReportContext, released);
                // Keep the software gate asserted even if either operation
                // fails: the display-on reset/reprobe path is the recovery.
                ControllerContext->DisplayOff = TRUE;
                status = Ft3683ChangeSleepState(
                    ControllerContext,
                    SpbContext,
                    FT3683_SLEEP_MODE_SLEEPING);
                if (NT_SUCCESS(status))
                {
                    status = PowerToggle(&devContext->TouchPowerContext, 0);
                }
            }
            else
            {
                ControllerContext->DisplayOff = TRUE;
            }
            WdfWaitLockRelease(ControllerContext->ControllerLock);
            break;
        case 1:
            Trace(
                TRACE_LEVEL_INFORMATION,
                TRACE_POWER,
                "The Display is On");

            {
                NTSTATUS powerStatus;
                NTSTATUS wakeStatus = STATUS_SUCCESS;
                BOOLEAN chipReady = FALSE;
                BOOLEAN wasMasked;

                // Do not clear DisplayIrqMasked until reset/probe has
                // confirmed the chip and the framework IRQ is enabled.
                wasMasked = InterlockedCompareExchange(
                    &devContext->DisplayIrqMasked, 0, 0) != 0;
                if (!wasMasked)
                {
                    break;
                }
                powerStatus = PowerToggle(&devContext->TouchPowerContext, 1);
                WdfWaitLockAcquire(ControllerContext->ControllerLock, NULL);
                if ((ControllerContext->DisplayOff ||
                     InterlockedCompareExchange(&devContext->DisplayIrqMasked, 0, 0) != 0) &&
                    ControllerContext->DevicePowerState == PowerDeviceD0)
                {
                    // A failed rail-on is not conclusive (provider may have
                    // completed the change); always try the bounded
                    // reset-based resume/probe before declaring touch dead.
                    wakeStatus = Ft3683ChangeSleepState(
                        ControllerContext,
                        SpbContext,
                        FT3683_SLEEP_MODE_OPERATING);
                    chipReady = NT_SUCCESS(wakeStatus) &&
                        !ControllerContext->SpiDisabled;
                    if (chipReady)
                    {
                        TchResetRecoveryAndStormState(devContext->FxDevice);
                        ControllerContext->DisplayOff = FALSE;
                        devContext->ServiceInterruptsAfterD0Entry = TRUE;
                    }
                    else
                    {
                        devContext->InterruptReady = FALSE;
                    }
                }
                WdfWaitLockRelease(ControllerContext->ControllerLock);

                if (chipReady &&
                    !devContext->InterruptServiceStopping &&
                    InterlockedCompareExchange(&devContext->TeardownStopping, 0, 0) == 0)
                {
                    WdfInterruptEnable(devContext->InterruptObject);
                    InterlockedExchange(&devContext->DisplayIrqMasked, 0);
                    status = STATUS_SUCCESS;
                }
                else if (!NT_SUCCESS(wakeStatus))
                {
                    status = wakeStatus;
                }
                else if (!NT_SUCCESS(powerStatus))
                {
                    status = powerStatus;
                }
                else
                {
                    status = STATUS_DEVICE_NOT_READY;
                }
            }
            break;
        case 2:
            Trace(
                TRACE_LEVEL_INFORMATION,
                TRACE_POWER,
                "The Display is Dimmed");

            break;
        default:
            Trace(
                TRACE_LEVEL_ERROR,
                TRACE_POWER,
                "Unknown display state - 0x%02X",
                DisplayState);
        }

display_exit:
        WdfWaitLockRelease(devContext->DisplayPowerLock);
    }

    exit:
    return status;
}

NTSTATUS 
TchWakeDevice(
   IN VOID *ControllerContext,
   IN SPB_CONTEXT *SpbContext
   )
/*++

Routine Description:

   Enables multi-touch scanning

Arguments:

   ControllerContext - Touch controller context
   
   SpbContext - SPI (SPB) target context

Return Value:

   NTSTATUS indicating success or failure

--*/
{    
    FT3683_CONTROLLER_CONTEXT* controller;
    NTSTATUS status;

    controller = (FT3683_CONTROLLER_CONTEXT*) ControllerContext;

    //
    // Check if we were already on
    //
    WdfWaitLockAcquire(controller->ControllerLock, NULL);

    status = STATUS_SUCCESS;
    if (controller->DevicePowerState == PowerDeviceD0)
    {
        goto exit;
    }

    //
    // Attempt to put the controller into operating mode 
    //
    status = Ft3683ChangeSleepState(
        controller,
        SpbContext,
        FT3683_SLEEP_MODE_OPERATING);

    if (!NT_SUCCESS(status))
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_POWER,
            "Error waking touch controller - 0x%08lX",
            status);
        goto exit;
    }

    if (controller->DisplayOff)
    {
        status = Ft3683ChangeSleepState(
            controller, SpbContext, FT3683_SLEEP_MODE_SLEEPING);
        if (!NT_SUCCESS(status))
        {
            goto exit;
        }
    }
    controller->DevicePowerState = PowerDeviceD0;

exit:

    WdfWaitLockRelease(controller->ControllerLock);
    return status;
}

NTSTATUS
TchStandbyDevice(
   IN VOID *ControllerContext,
   IN SPB_CONTEXT *SpbContext,
   IN VOID* ReportContext
   )
/*++

Routine Description:

   Disables multi-touch scanning to conserve power

Arguments:

   ControllerContext - Touch controller context
   
   SpbContext - SPI (SPB) target context

Return Value:

   NTSTATUS indicating success or failure

--*/
{
    FT3683_CONTROLLER_CONTEXT* controller;
    NTSTATUS status;

    controller = (FT3683_CONTROLLER_CONTEXT*) ControllerContext;

    //
    // Interrupts are now disabled but the ISR may still be
    // executing, so grab the controller lock to ensure ISR
    // is finished touching HW and controller state.
    //
    WdfWaitLockAcquire(controller->ControllerLock, NULL);

    // D0Exit may follow a held contact without a display-state notification.
    // Report an idempotent all-up before cache invalidation/power loss.
    {
        DETECTED_OBJECTS released = { 0 };
        (VOID)ReportObjects((PREPORT_CONTEXT)ReportContext, released);
    }

    //
    // Put the chip in sleep mode
    //
    status = STATUS_SUCCESS;
    if (!controller->DisplayOff)
    {
        status = Ft3683ChangeSleepState(
            ControllerContext,
            SpbContext,
            FT3683_SLEEP_MODE_SLEEPING);
    }

    if (!NT_SUCCESS(status))
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_POWER,
            "Error sleeping touch controller - 0x%08lX",
            status);
    }

    controller->DevicePowerState = PowerDeviceD3;

    //
    // Invalidate state
    //
    ((PREPORT_CONTEXT)ReportContext)->Cache.SlotValid = 0;
    ((PREPORT_CONTEXT)ReportContext)->Cache.SlotDirty = 0;
    ((PREPORT_CONTEXT)ReportContext)->Cache.DownCount = 0;
    ((PREPORT_CONTEXT)ReportContext)->ButtonCache.ButtonSlots[0] = 0;
    ((PREPORT_CONTEXT)ReportContext)->ButtonCache.ButtonSlots[1] = 0;
    ((PREPORT_CONTEXT)ReportContext)->ButtonCache.ButtonSlots[2] = 0;


    WdfWaitLockRelease(controller->ControllerLock);

    return status;
}
