#include <controller.h>
#include <_spb.h>
#include <internal.h>
#include <touch_power/public.h>
#include <touch_power/touch_power.h>

#ifdef ALLOC_PRAGMA
#pragma alloc_text (PAGE, PowerIoRegPnPNotification)
#endif

NTSTATUS
PowerToggle(
    TOUCH_POWER_CONTEXT* deviceContext,
    DWORD State
)
{
    NTSTATUS status = STATUS_SUCCESS;
    PUCHAR buffer;
    WDFMEMORY memory;
    WDF_MEMORY_DESCRIPTOR memoryDescriptor;
    ULONG_PTR bytesReturned = 0;

    memory = NULL;

    Trace(
        TRACE_LEVEL_INFORMATION,
        TRACE_POWER,
        "PowerToggle: Entry"
    );

    if (!deviceContext->TouchPowerOpen)
    {
        Trace(
            TRACE_LEVEL_INFORMATION,
            TRACE_POWER,
            "PowerToggle: Touch power is not open"
        );

        goto exit;
    }

    status = WdfMemoryCreate(
        WDF_NO_OBJECT_ATTRIBUTES,
        NonPagedPoolNx,
        TOUCH_POWER_POOL_TAG,
        sizeof(DWORD),
        &memory,
        &buffer);

    if (!NT_SUCCESS(status))
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_POWER,
            "Error allocating memory for touch power ioctl send - 0x%08lX",
            status);
        goto exit;
    }

    WDF_MEMORY_DESCRIPTOR_INIT_HANDLE(
        &memoryDescriptor,
        memory,
        NULL);

    //
    // Copy desired state into the buffer
    //
    RtlCopyMemory(buffer, &State, sizeof(DWORD));

    // 1.0.10.0: bounded (was infinite) - runs under ControllerLock, which
    // D0Exit waits on.
    {
        WDF_REQUEST_SEND_OPTIONS sendOptions;
        WDF_REQUEST_SEND_OPTIONS_INIT(&sendOptions, WDF_REQUEST_SEND_OPTION_TIMEOUT);
        WDF_REQUEST_SEND_OPTIONS_SET_TIMEOUT(&sendOptions, WDF_REL_TIMEOUT_IN_MS(500));

        status = WdfIoTargetSendIoctlSynchronously(
            deviceContext->TouchPowerIOTarget,
            WDF_NO_HANDLE,
            (ULONG)IOCTL_TOUCH_POWER_TOGGLE,
            &memoryDescriptor,
            NULL,
            &sendOptions,
            &bytesReturned);
    }

    if (!NT_SUCCESS(status))
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_SPB,
            "Error sending ioctl to touch power - 0x%08lX",
            status);
        goto exit;
    }

exit:
    Trace(
        TRACE_LEVEL_INFORMATION,
        TRACE_POWER,
        "PowerToggle: Exit"
    );

    if (NULL != memory)
    {
        WdfObjectDelete(memory);
    }

    return status;
}

NTSTATUS
PowerIoRegPnPNotification(
    IN  PVOID NotificationStructure,
    IN  PVOID Context)
{
    NTSTATUS status = STATUS_SUCCESS;
    PDEVICE_EXTENSION deviceContext = (PDEVICE_EXTENSION)Context;
    PDEVICE_INTERFACE_CHANGE_NOTIFICATION NotificationStruct = (PDEVICE_INTERFACE_CHANGE_NOTIFICATION)NotificationStructure;

    WDF_IO_TARGET_OPEN_PARAMS openParams;

    PAGED_CODE();

    Trace(
        TRACE_LEVEL_INFORMATION,
        TRACE_POWER,
        "PowerIoRegPnPNotification: Entry"
    );

    if (NULL == deviceContext)
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_POWER,
            "PowerIoRegPnPNotification: Context is NULL"
        );

        return STATUS_UNSUCCESSFUL;
    }

    // 1.0.10.0: test the event, not the class GUID (always ours): removal
    // events used to re-create/open a target and leak it.
    // GUID_DEVICE_INTERFACE_ARRIVAL (wdmguid.h), local copy: no INITGUID lib.
    static const GUID ftInterfaceArrival =
        { 0xcb3a4004, 0x46f0, 0x11d0, { 0xb0, 0x8f, 0x00, 0x60, 0x97, 0x13, 0x05, 0x3f } };

    if (IsEqualGUID(&NotificationStruct->Event, &ftInterfaceArrival))
    {
        if (deviceContext->TouchPowerContext.TouchPowerIOTarget != NULL)
        {
            goto exit;  // already have one
        }

        status = WdfIoTargetCreate(
            deviceContext->FxDevice,
            WDF_NO_OBJECT_ATTRIBUTES,
            &deviceContext->TouchPowerContext.TouchPowerIOTarget
        );

        if (!NT_SUCCESS(status))
        {
            Trace(
                TRACE_LEVEL_ERROR,
                TRACE_POWER,
                "PowerIoRegPnPNotification: Creating IO Target to Touch Power driver failed"
            );

            deviceContext->TouchPowerContext.TouchPowerIOTarget = NULL;
            deviceContext->TouchPowerContext.TouchPowerOpen = FALSE;
            goto exit;
        }

        WDF_IO_TARGET_OPEN_PARAMS_INIT_OPEN_BY_NAME(&openParams, NotificationStruct->SymbolicLinkName, STANDARD_RIGHTS_ALL);

        status = WdfIoTargetOpen(deviceContext->TouchPowerContext.TouchPowerIOTarget, &openParams);
        if (!NT_SUCCESS(status))
        {
            WdfObjectDelete(deviceContext->TouchPowerContext.TouchPowerIOTarget);
            deviceContext->TouchPowerContext.TouchPowerIOTarget = NULL;
            Trace(
                TRACE_LEVEL_ERROR,
                TRACE_POWER,
                "PowerIoRegPnPNotification: Opening IO Target to Touch Power driver failed"
            );

            deviceContext->TouchPowerContext.TouchPowerOpen = FALSE;
            goto exit;
        }

        deviceContext->TouchPowerContext.TouchPowerOpen = TRUE;
    }
    else if (deviceContext->TouchPowerContext.TouchPowerIOTarget != NULL)
    {
        // Removal: close only (delete in PowerDeInitialize); was a NULL
        // WdfIoTargetClose when no interface ever arrived.
        deviceContext->TouchPowerContext.TouchPowerOpen = FALSE;
        WdfIoTargetClose(deviceContext->TouchPowerContext.TouchPowerIOTarget);
    }

exit:
    Trace(
        TRACE_LEVEL_INFORMATION,
        TRACE_POWER,
        "PowerIoRegPnPNotification: Exit"
    );

    return status;
}

NTSTATUS
PowerInitialize(
    WDFDEVICE Device
)
{
    NTSTATUS status = STATUS_SUCCESS;
    PDEVICE_EXTENSION deviceContext = (PDEVICE_EXTENSION)GetDeviceContext(Device);

    Trace(
        TRACE_LEVEL_INFORMATION,
        TRACE_POWER,
        "PowerInitialize: Entry"
    );

    status = IoRegisterPlugPlayNotification(
        EventCategoryDeviceInterfaceChange,
        PNPNOTIFY_DEVICE_INTERFACE_INCLUDE_EXISTING_INTERFACES,
        (PVOID)&GUID_TOUCH_POWER_INTERFACE,
        WdfDriverWdmGetDriverObject(WdfDeviceGetDriver(Device)),
        PowerIoRegPnPNotification,
        deviceContext,
        &deviceContext->TouchPowerContext.TouchPowerNotify);

    if (!NT_SUCCESS(status))
    {
        goto exit;
    }

exit:
    Trace(
        TRACE_LEVEL_INFORMATION,
        TRACE_POWER,
        "PowerInitialize: Exit"
    );

    return status;
}

NTSTATUS
PowerDeInitialize(
    WDFDEVICE Device
)
{
    NTSTATUS status = STATUS_SUCCESS;
    PDEVICE_EXTENSION deviceContext = (PDEVICE_EXTENSION)GetDeviceContext(Device);

    Trace(
        TRACE_LEVEL_INFORMATION,
        TRACE_POWER,
        "PowerDeInitialize: Entry"
    );

    // 1.0.10.0: unregister first (Ex waits for a running callback, which
    // only creates/opens a target), then close+delete; idempotent.
    if (deviceContext->TouchPowerContext.TouchPowerNotify)
    {
        status = IoUnregisterPlugPlayNotificationEx(deviceContext->TouchPowerContext.TouchPowerNotify);
        deviceContext->TouchPowerContext.TouchPowerNotify = NULL;
    }

    deviceContext->TouchPowerContext.TouchPowerOpen = FALSE;
    if (deviceContext->TouchPowerContext.TouchPowerIOTarget != NULL)
    {
        WdfIoTargetClose(deviceContext->TouchPowerContext.TouchPowerIOTarget);
        WdfObjectDelete(deviceContext->TouchPowerContext.TouchPowerIOTarget);
        deviceContext->TouchPowerContext.TouchPowerIOTarget = NULL;
    }
    goto exit;

exit:
    Trace(
        TRACE_LEVEL_INFORMATION,
        TRACE_POWER,
        "PowerDeInitialize: Exit"
    );

    return status;
}
