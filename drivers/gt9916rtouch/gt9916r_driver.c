/*++
 * Gt9916rTouch - KMDF 1.15 HID Minidriver Entry, PnP, IRQ, and HID Stack
 * Target: Xiaomi garnet (SM7435) CSOT/Goodix GT9916R SPI touchscreen
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 garnet-woa contributors
 --*/
#include "gt9916r.h"

/* Windows 11 10-finger Multi-Touch HID Report Descriptor (1220 x 2712 px) */
#define GT_FINGER_CONTACT_DESC \
    0xA1, 0x02,             /* Collection (Logical) */ \
        0x09, 0x42,         /*   Usage (Tip Switch) */ \
        0x15, 0x00,         /*   Logical Minimum (0) */ \
        0x25, 0x01,         /*   Logical Maximum (1) */ \
        0x75, 0x01,         /*   Report Size (1) */ \
        0x95, 0x01,         /*   Report Count (1) */ \
        0x81, 0x02,         /*   Input (Data, Var, Abs) */ \
        0x09, 0x32,         /*   Usage (In Range) */ \
        0x81, 0x02,         /*   Input (Data, Var, Abs) */ \
        0x09, 0x47,         /*   Usage (Confidence) */ \
        0x81, 0x02,         /*   Input (Data, Var, Abs) */ \
        0x95, 0x05,         /*   Report Count (5) */ \
        0x81, 0x03,         /*   Input (Const, Var, Abs) */ \
        0x75, 0x08,         /*   Report Size (8) */ \
        0x09, 0x51,         /*   Usage (Contact Identifier) */ \
        0x25, 0x09,         /*   Logical Maximum (9) */ \
        0x95, 0x01,         /*   Report Count (1) */ \
        0x81, 0x02,         /*   Input (Data, Var, Abs) */ \
        0x05, 0x01,         /*   Usage Page (Generic Desktop) */ \
        0x26, 0xC3, 0x04,   /*   Logical Maximum (1219 = 1220 - 1) */ \
        0x75, 0x10,         /*   Report Size (16) */ \
        0x09, 0x30,         /*   Usage (X) */ \
        0x81, 0x02,         /*   Input (Data, Var, Abs) */ \
        0x26, 0x97, 0x0A,   /*   Logical Maximum (2711 = 2712 - 1) */ \
        0x09, 0x31,         /*   Usage (Y) */ \
        0x81, 0x02,         /*   Input (Data, Var, Abs) */ \
    0xC0                    /* End Collection */

static const UCHAR g_GtReportDescriptor[] = {
    0x05, 0x0D,                         /* Usage Page (Digitizers) */
    0x09, 0x04,                         /* Usage (Touch Screen) */
    0xA1, 0x01,                         /* Collection (Application) */
        0x85, GT_REPORTID_FINGER,       /*   Report ID (1) */
        0x09, 0x22, GT_FINGER_CONTACT_DESC,
        0x05, 0x0D, 0x09, 0x22, GT_FINGER_CONTACT_DESC,
        0x05, 0x0D, 0x09, 0x22, GT_FINGER_CONTACT_DESC,
        0x05, 0x0D, 0x09, 0x22, GT_FINGER_CONTACT_DESC,
        0x05, 0x0D, 0x09, 0x22, GT_FINGER_CONTACT_DESC,
        0x05, 0x0D, 0x09, 0x22, GT_FINGER_CONTACT_DESC,
        0x05, 0x0D, 0x09, 0x22, GT_FINGER_CONTACT_DESC,
        0x05, 0x0D, 0x09, 0x22, GT_FINGER_CONTACT_DESC,
        0x05, 0x0D, 0x09, 0x22, GT_FINGER_CONTACT_DESC,
        0x05, 0x0D, 0x09, 0x22, GT_FINGER_CONTACT_DESC,
        0x05, 0x0D,                     /*   Usage Page (Digitizers) */
        0x09, 0x54,                     /*   Usage (Contact Count) */
        0x25, 0x0A,                     /*   Logical Maximum (10) */
        0x75, 0x08,                     /*   Report Size (8) */
        0x95, 0x01,                     /*   Report Count (1) */
        0x81, 0x02,                     /*   Input (Data, Var, Abs) */
        0x85, GT_REPORTID_DEVICE_CAPS,  /*   Report ID (8) */
        0x09, 0x55,                     /*   Usage (Contact Count Maximum) */
        0x25, 0x0A,                     /*   Logical Maximum (10) */
        0xB1, 0x02,                     /*   Feature (Data, Var, Abs) */
        0x06, 0x00, 0xFF,               /*   Usage Page (Vendor Defined 0xFF00) */
        0x85, GT_REPORTID_PTPHQA,       /*   Report ID (14) */
        0x09, 0xC5,                     /*   Usage (0xC5) */
        0x15, 0x00,
        0x26, 0xFF, 0x00,
        0x75, 0x08,
        0x96, 0x00, 0x01,               /*   Report Count (256) */
        0xB1, 0x02,                     /*   Feature (Data, Var, Abs) */
    0xC0,                               /* End Collection */

    0x05, 0x0D,                         /* Usage Page (Digitizers) */
    0x09, 0x0E,                         /* Usage (Device Configuration) */
    0xA1, 0x01,                         /* Collection (Application) */
        0x85, GT_REPORTID_REPORTMODE,   /*   Report ID (7) */
        0x09, 0x22,                     /*   Usage (Finger) */
        0xA1, 0x00,                     /*   Collection (Physical) */
            0x09, 0x52,                 /*     Usage (Device Mode) */
            0x15, 0x00,
            0x25, 0x0A,
            0x75, 0x08,
            0x95, 0x01,
            0xB1, 0x02,                 /*     Feature (Data, Var, Abs) */
            0x09, 0x53,                 /*     Usage (Device Identifier) */
            0xB1, 0x02,                 /*     Feature (Data, Var, Abs) */
        0xC0,
    0xC0
};

static const HID_DESCRIPTOR g_GtHidDescriptor = {
    sizeof(HID_DESCRIPTOR),
    HID_HID_DESCRIPTOR_TYPE,
    HID_REVISION,
    0,
    1,
    {
        HID_REPORT_DESCRIPTOR_TYPE,
        sizeof(g_GtReportDescriptor)
    }
};

static const UCHAR g_GtHqaBlob[256] = {
    0xfc, 0x28, 0xfe, 0x84, 0x40, 0xcb, 0x9a, 0x87,
    0x0d, 0xbe, 0x57, 0x3c, 0xb6, 0x70, 0x09, 0x88,
    0x07, 0x97, 0x2d, 0x2b, 0xe3, 0x38, 0x34, 0xb6,
    0x6c, 0xed, 0xb0, 0xf7, 0xe5, 0x9c, 0xf6, 0xc2,
    0x2e, 0x84, 0x1b, 0xe8, 0xb4, 0x51, 0x78, 0x43,
    0x1f, 0x28, 0x4b, 0x7c, 0x2d, 0x53, 0xaf, 0xfc,
    0x47, 0x70, 0x1b, 0x59, 0x6f, 0x74, 0x43, 0xc4,
    0xf3, 0x47, 0x18, 0x53, 0x1a, 0xa2, 0xa1, 0x71,
    0xc7, 0x95, 0x0e, 0x31, 0x55, 0x21, 0xd3, 0xb5,
    0x1e, 0xe9, 0x0c, 0xba, 0xec, 0xb8, 0x89, 0x19,
    0x3e, 0xb3, 0xaf, 0x75, 0x81, 0x9d, 0x53, 0xb9,
    0x41, 0x57, 0xf4, 0x6d, 0x39, 0x25, 0x29, 0x7c,
    0x87, 0xd9, 0xb4, 0x98, 0x45, 0x7d, 0xa7, 0x26,
    0x9c, 0x65, 0x3b, 0x85, 0x68, 0x89, 0xd7, 0x3b,
    0xbd, 0xff, 0x14, 0x67, 0xf2, 0x2b, 0xf0, 0x2a,
    0x41, 0x54, 0xf0, 0xfd, 0x2c, 0x66, 0x7c, 0xf8,
    0xc0, 0x8f, 0x33, 0x13, 0x03, 0xf1, 0xd3, 0xc1,
    0x0b, 0x89, 0xd9, 0x1b, 0x62, 0xcd, 0x51, 0xb7,
    0x80, 0xb8, 0xaf, 0x3a, 0x10, 0xc1, 0x8a, 0x5b,
    0xe8, 0x8a, 0x56, 0xf0, 0x8c, 0xaa, 0xfa, 0x35,
    0xe9, 0x42, 0xc4, 0xd8, 0x55, 0xc3, 0x38, 0xcc,
    0x2b, 0x53, 0x5c, 0x69, 0x52, 0xd5, 0xc8, 0x73,
    0x02, 0x38, 0x7c, 0x73, 0xb6, 0x41, 0xe7, 0xff,
    0x05, 0xd8, 0x2b, 0x79, 0x9a, 0xe2, 0x34, 0x60,
    0x8f, 0xa3, 0x32, 0x1f, 0x09, 0x78, 0x62, 0xbc,
    0x80, 0xe3, 0x0f, 0xbd, 0x65, 0x20, 0x08, 0x13,
    0xc1, 0xe2, 0xee, 0x53, 0x2d, 0x86, 0x7e, 0xa7,
    0x5a, 0xc5, 0xd3, 0x7d, 0x98, 0xbe, 0x31, 0x48,
    0x1f, 0xfb, 0xda, 0xaf, 0xa2, 0xa8, 0x6a, 0x89,
    0xd6, 0xbf, 0xf2, 0xd3, 0x32, 0x2a, 0x9a, 0xe4,
    0xcf, 0x17, 0xb7, 0xb8, 0xf4, 0xe1, 0x33, 0x08,
    0x24, 0x8b, 0xc4, 0x43, 0xa5, 0xe5, 0x24, 0xc2
};

static VOID
GtLoadRegistryConfig(_In_ PGT_DEVICE_CONTEXT Ctx)
{
    WDFKEY key = NULL;
    ULONG val = 0;

    Ctx->SpiDummyLen   = GT_SPI_DEFAULT_DUMMY_LEN;
    Ctx->TouchDataAddr = 0;
    Ctx->MaxX          = GT_DEFAULT_MAX_X;
    Ctx->MaxY          = GT_DEFAULT_MAX_Y;
    Ctx->SwapXY        = 0;
    Ctx->InvertX       = 0;
    Ctx->InvertY       = 0;
    Ctx->SpiDisabled   = FALSE;

    if (!NT_SUCCESS(WdfDriverOpenParametersRegistryKey(
            WdfGetDriver(), KEY_READ, WDF_NO_OBJECT_ATTRIBUTES, &key))) {
        return;
    }

    DECLARE_CONST_UNICODE_STRING(uDummy,   L"SpiDummyBytes");
    DECLARE_CONST_UNICODE_STRING(uAddr,    L"TouchDataAddr");
    DECLARE_CONST_UNICODE_STRING(uMaxX,    L"MaxX");
    DECLARE_CONST_UNICODE_STRING(uMaxY,    L"MaxY");
    DECLARE_CONST_UNICODE_STRING(uSwap,    L"SwapXY");
    DECLARE_CONST_UNICODE_STRING(uInvX,    L"InvertX");
    DECLARE_CONST_UNICODE_STRING(uInvY,    L"InvertY");
    DECLARE_CONST_UNICODE_STRING(uDisable, L"DisableSpi");

    if (NT_SUCCESS(WdfRegistryQueryULong(key, &uDummy, &val)) &&
        val >= 1 && val <= GT_SPI_MAX_DUMMY_LEN) {
        Ctx->SpiDummyLen = val;
    }
    if (NT_SUCCESS(WdfRegistryQueryULong(key, &uAddr, &val)) && val >= 0x10000u) {
        Ctx->TouchDataAddr = val;
    }
    if (NT_SUCCESS(WdfRegistryQueryULong(key, &uMaxX, &val)) && val >= 100 && val <= 8192) {
        Ctx->MaxX = val;
    }
    if (NT_SUCCESS(WdfRegistryQueryULong(key, &uMaxY, &val)) && val >= 100 && val <= 8192) {
        Ctx->MaxY = val;
    }
    if (NT_SUCCESS(WdfRegistryQueryULong(key, &uSwap, &val))) Ctx->SwapXY = (val != 0);
    if (NT_SUCCESS(WdfRegistryQueryULong(key, &uInvX, &val))) Ctx->InvertX = (val != 0);
    if (NT_SUCCESS(WdfRegistryQueryULong(key, &uInvY, &val))) Ctx->InvertY = (val != 0);
    if (NT_SUCCESS(WdfRegistryQueryULong(key, &uDisable, &val))) Ctx->SpiDisabled = (val != 0);

    WdfRegistryClose(key);
}

static VOID
GtSubmitHidContacts(
    _In_ PGT_DEVICE_CONTEXT Ctx,
    _In_ const GT_CONTACT_STATE NewSlots[GT_MAX_CONTACTS]
)
{
    GT_HID_TOUCH_REPORT report;
    ULONG slot;
    UCHAR outIdx = 0;
    WDFREQUEST req = NULL;
    PVOID outBuf = NULL;
    size_t outLen = 0;
    NTSTATUS status;

    RtlZeroMemory(&report, sizeof(report));
    report.ReportID = GT_REPORTID_FINGER;

    WdfWaitLockAcquire(Ctx->TouchLock, NULL);

    /* Emit active contacts + explicit lift transitions (TipSwitch=0) */
    for (slot = 0; slot < GT_MAX_CONTACTS && outIdx < GT_MAX_CONTACTS; slot++) {
        if (NewSlots[slot].Active) {
            report.Contacts[outIdx].TipSwitch  = 1;
            report.Contacts[outIdx].InRange    = 1;
            report.Contacts[outIdx].Confidence = 1;
            report.Contacts[outIdx].ContactID  = (UCHAR)slot;
            report.Contacts[outIdx].X          = NewSlots[slot].X;
            report.Contacts[outIdx].Y          = NewSlots[slot].Y;
            Ctx->Slots[slot] = NewSlots[slot];
            outIdx++;
        } else if (Ctx->Slots[slot].Active) {
            report.Contacts[outIdx].TipSwitch  = 0;
            report.Contacts[outIdx].InRange    = 0;
            report.Contacts[outIdx].Confidence = 1;
            report.Contacts[outIdx].ContactID  = (UCHAR)slot;
            report.Contacts[outIdx].X          = Ctx->Slots[slot].X;
            report.Contacts[outIdx].Y          = Ctx->Slots[slot].Y;
            Ctx->Slots[slot].Active = FALSE;
            outIdx++;
        }
    }

    WdfWaitLockRelease(Ctx->TouchLock);

    if (outIdx == 0) {
        return;
    }

    report.ContactCount = outIdx;

    status = WdfIoQueueRetrieveNextRequest(Ctx->PingPongQueue, &req);
    if (!NT_SUCCESS(status)) {
        return;
    }

    status = WdfRequestRetrieveOutputBuffer(req, sizeof(report), &outBuf, &outLen);
    if (NT_SUCCESS(status) && outLen >= sizeof(report)) {
        RtlCopyMemory(outBuf, &report, sizeof(report));
        WdfRequestSetInformation(req, sizeof(report));
        Ctx->ReportCount++;
    } else if (NT_SUCCESS(status)) {
        status = STATUS_BUFFER_TOO_SMALL;
    }

    WdfRequestComplete(req, status);
}

static VOID
GtStormWorkItem(_In_ WDFWORKITEM WorkItem)
{
    PGT_DEVICE_CONTEXT ctx = GtGetDeviceContext(WdfWorkItemGetParentObject(WorkItem));
    LARGE_INTEGER cooldown;

    if (InterlockedCompareExchange(&ctx->TeardownStopping, 0, 0) != 0) {
        return;
    }

    WdfInterruptDisable(ctx->Interrupt);
    ctx->StormTripCount++;
    if (ctx->StormTripCount >= GT_STORM_MAX_TRIPS) {
        ctx->StormDisabled = TRUE;
        return;
    }

    cooldown.QuadPart = -(LONGLONG)GT_STORM_COOLDOWN_MS * 10000LL;
    (VOID)KeWaitForSingleObject(&ctx->StormAbortEvent, Executive, KernelMode, FALSE, &cooldown);

    if (InterlockedCompareExchange(&ctx->TeardownStopping, 0, 0) == 0 && !ctx->StormDisabled) {
        ctx->StormWindowStart.QuadPart = 0;
        ctx->StormWindowCount = 0;
        InterlockedExchange(&ctx->StormTripped, 0);
        WdfInterruptEnable(ctx->Interrupt);
    }
}

static BOOLEAN
GtOnInterruptIsr(_In_ WDFINTERRUPT Interrupt, _In_ ULONG MessageID)
{
    PGT_DEVICE_CONTEXT ctx = GtGetDeviceContext(WdfInterruptGetDevice(Interrupt));
    GT_CONTACT_STATE frame[GT_MAX_CONTACTS];
    BOOLEAN hasEvent = FALSE;
    LARGE_INTEGER now;

    UNREFERENCED_PARAMETER(MessageID);
    ctx->IrqCount++;

    if (ctx->StormTripped != 0 || InterlockedCompareExchange(&ctx->TeardownStopping, 0, 0) != 0) {
        return TRUE;
    }

    now.QuadPart = (LONGLONG)KeQueryInterruptTime();
    if (ctx->StormWindowStart.QuadPart == 0 ||
        (now.QuadPart - ctx->StormWindowStart.QuadPart) > GT_STORM_WINDOW_100NS) {
        ctx->StormWindowStart = now;
        ctx->StormWindowCount = 0;
    }
    ctx->StormWindowCount++;
    if (ctx->StormWindowCount > GT_STORM_THRESHOLD &&
        InterlockedCompareExchange(&ctx->StormTripped, 1, 0) == 0) {
        WdfWorkItemEnqueue(ctx->StormWorkItem);
        return TRUE;
    }

    if (!ctx->InterruptReady || ctx->SpiDisabled) {
        return TRUE;
    }

    if (NT_SUCCESS(GtReadTouchFrame(ctx, frame, &hasEvent)) && hasEvent) {
        GtSubmitHidContacts(ctx, frame);
    }

    return TRUE;
}

static VOID
GtOnInternalDeviceControl(
    _In_ WDFQUEUE Queue,
    _In_ WDFREQUEST Request,
    _In_ size_t OutputBufferLength,
    _In_ size_t InputBufferLength,
    _In_ ULONG IoControlCode
)
{
    WDFDEVICE device = WdfIoQueueGetDevice(Queue);
    PGT_DEVICE_CONTEXT ctx = GtGetDeviceContext(device);
    NTSTATUS status = STATUS_SUCCESS;
    BOOLEAN complete = TRUE;

    UNREFERENCED_PARAMETER(OutputBufferLength);
    UNREFERENCED_PARAMETER(InputBufferLength);

    switch (IoControlCode) {
    case IOCTL_HID_GET_DEVICE_DESCRIPTOR: {
        WDFMEMORY mem;
        status = WdfRequestRetrieveOutputMemory(Request, &mem);
        if (NT_SUCCESS(status)) {
            status = WdfMemoryCopyFromBuffer(mem, 0, (PVOID)&g_GtHidDescriptor, sizeof(g_GtHidDescriptor));
            if (NT_SUCCESS(status)) {
                WdfRequestSetInformation(Request, sizeof(g_GtHidDescriptor));
            }
        }
        break;
    }
    case IOCTL_HID_GET_REPORT_DESCRIPTOR: {
        WDFMEMORY mem;
        status = WdfRequestRetrieveOutputMemory(Request, &mem);
        if (NT_SUCCESS(status)) {
            status = WdfMemoryCopyFromBuffer(mem, 0, (PVOID)g_GtReportDescriptor, sizeof(g_GtReportDescriptor));
            if (NT_SUCCESS(status)) {
                WdfRequestSetInformation(Request, sizeof(g_GtReportDescriptor));
            }
        }
        break;
    }
    case IOCTL_HID_GET_DEVICE_ATTRIBUTES: {
        PVOID outBuf = NULL;
        status = WdfRequestRetrieveOutputBuffer(Request, sizeof(HID_DEVICE_ATTRIBUTES), &outBuf, NULL);
        if (NT_SUCCESS(status)) {
            PHID_DEVICE_ATTRIBUTES attr = (PHID_DEVICE_ATTRIBUTES)outBuf;
            attr->Size = sizeof(HID_DEVICE_ATTRIBUTES);
            attr->VendorID = GT_VID;
            attr->ProductID = GT_PID;
            attr->VersionNumber = GT_VER;
            WdfRequestSetInformation(Request, sizeof(HID_DEVICE_ATTRIBUTES));
        }
        break;
    }
    case IOCTL_HID_GET_STRING: {
        PIRP irp = WdfRequestWdmGetIrp(Request);
        PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(irp);
        PCWSTR str = NULL;
        SIZE_T len;
        switch ((ULONG_PTR)sp->Parameters.DeviceIoControl.Type3InputBuffer & 0xFFFFu) {
        case HID_STRING_ID_IMANUFACTURER: str = L"Goodix"; break;
        case HID_STRING_ID_IPRODUCT:      str = L"GT9916R SPI Touch (garnet)"; break;
        case HID_STRING_ID_ISERIALNUMBER: str = L"GT9916R"; break;
        default: break;
        }
        if (str == NULL) {
            status = STATUS_INVALID_PARAMETER;
        } else {
            len = (wcslen(str) + 1) * sizeof(WCHAR);
            if (sp->Parameters.DeviceIoControl.OutputBufferLength < len) {
                status = STATUS_BUFFER_TOO_SMALL;
            } else {
                RtlCopyMemory(irp->UserBuffer, str, len);
                WdfRequestSetInformation(Request, len);
            }
        }
        break;
    }
    case IOCTL_HID_READ_REPORT: {
        status = WdfRequestForwardToIoQueue(Request, ctx->PingPongQueue);
        if (NT_SUCCESS(status)) {
            complete = FALSE;
        }
        break;
    }
    case IOCTL_HID_GET_FEATURE: {
        PIRP irp = WdfRequestWdmGetIrp(Request);
        PHID_XFER_PACKET pkt = (PHID_XFER_PACKET)irp->UserBuffer;
        if (pkt == NULL || pkt->reportBuffer == NULL) {
            status = STATUS_INVALID_PARAMETER;
        } else if (pkt->reportId == GT_REPORTID_DEVICE_CAPS &&
                   pkt->reportBufferLen >= sizeof(GT_HID_CAPS_REPORT)) {
            PGT_HID_CAPS_REPORT caps = (PGT_HID_CAPS_REPORT)pkt->reportBuffer;
            caps->ReportID = GT_REPORTID_DEVICE_CAPS;
            caps->MaximumContactPoints = GT_MAX_CONTACTS;
            WdfRequestSetInformation(Request, sizeof(GT_HID_CAPS_REPORT));
        } else if (pkt->reportId == GT_REPORTID_PTPHQA &&
                   pkt->reportBufferLen >= sizeof(GT_HID_HQA_REPORT)) {
            PGT_HID_HQA_REPORT hqa = (PGT_HID_HQA_REPORT)pkt->reportBuffer;
            hqa->ReportID = GT_REPORTID_PTPHQA;
            RtlCopyMemory(hqa->Blob, g_GtHqaBlob, sizeof(g_GtHqaBlob));
            WdfRequestSetInformation(Request, sizeof(GT_HID_HQA_REPORT));
        } else {
            status = STATUS_NOT_SUPPORTED;
        }
        break;
    }
    case IOCTL_HID_SET_FEATURE: {
        PIRP irp = WdfRequestWdmGetIrp(Request);
        PHID_XFER_PACKET pkt = (PHID_XFER_PACKET)irp->UserBuffer;
        if (pkt != NULL && pkt->reportBuffer != NULL &&
            pkt->reportId == GT_REPORTID_REPORTMODE) {
            status = STATUS_SUCCESS;
        } else {
            status = STATUS_NOT_SUPPORTED;
        }
        break;
    }
    default:
        status = STATUS_NOT_SUPPORTED;
        break;
    }

    if (complete) {
        WdfRequestComplete(Request, status);
    }
}

static NTSTATUS
GtOnPrepareHardware(
    _In_ WDFDEVICE Device,
    _In_ WDFCMRESLIST ResourcesRaw,
    _In_ WDFCMRESLIST ResourcesTranslated
)
{
    PGT_DEVICE_CONTEXT ctx = GtGetDeviceContext(Device);
    ULONG count = WdfCmResourceListGetCount(ResourcesTranslated);
    ULONG i;
    NTSTATUS status;

    UNREFERENCED_PARAMETER(ResourcesRaw);
    ctx->HasSpb = FALSE;
    ctx->HasResetGpio = FALSE;

    for (i = 0; i < count; i++) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR res = WdfCmResourceListGetDescriptor(ResourcesTranslated, i);
        if (res->Type == CmResourceTypeConnection &&
            res->u.Connection.Class == CM_RESOURCE_CONNECTION_CLASS_SERIAL &&
            res->u.Connection.Type == CM_RESOURCE_CONNECTION_TYPE_SERIAL_SPI) {
            ctx->SpbResHubId.LowPart  = res->u.Connection.IdLowPart;
            ctx->SpbResHubId.HighPart = res->u.Connection.IdHighPart;
            ctx->HasSpb = TRUE;
        } else if (res->Type == CmResourceTypeConnection &&
                   res->u.Connection.Class == CM_RESOURCE_CONNECTION_CLASS_GPIO &&
                   res->u.Connection.Type == CM_RESOURCE_CONNECTION_TYPE_GPIO_IO &&
                   !ctx->HasResetGpio) {
            ctx->ResetGpioId.LowPart  = res->u.Connection.IdLowPart;
            ctx->ResetGpioId.HighPart = res->u.Connection.IdHighPart;
            ctx->HasResetGpio = TRUE;
        }
    }

    if (!ctx->HasSpb) {
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }

    status = GtSpbInitialize(ctx);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    (VOID)GtResetGpioInitialize(ctx);
    return STATUS_SUCCESS;
}

static NTSTATUS
GtOnReleaseHardware(_In_ WDFDEVICE Device, _In_ WDFCMRESLIST ResourcesTranslated)
{
    PGT_DEVICE_CONTEXT ctx = GtGetDeviceContext(Device);
    UNREFERENCED_PARAMETER(ResourcesTranslated);
    GtWriteTelemetry(ctx);
    GtResetGpioDeinitialize(ctx);
    GtSpbDeinitialize(ctx);
    return STATUS_SUCCESS;
}

static NTSTATUS
GtOnD0Entry(_In_ WDFDEVICE Device, _In_ WDF_POWER_DEVICE_STATE PreviousState)
{
    PGT_DEVICE_CONTEXT ctx = GtGetDeviceContext(Device);
    UNREFERENCED_PARAMETER(PreviousState);

    KeClearEvent(&ctx->StormAbortEvent);
    InterlockedExchange(&ctx->TeardownStopping, 0);
    InterlockedExchange(&ctx->StormTripped, 0);
    ctx->StormWindowStart.QuadPart = 0;
    ctx->StormWindowCount = 0;
    ctx->StormTripCount = 0;
    ctx->StormDisabled = FALSE;
    RtlZeroMemory(ctx->Slots, sizeof(ctx->Slots));

    (VOID)GtResetController(ctx);
    return GtProbeChip(ctx);
}

static NTSTATUS
GtOnD0ExitPreInterruptsDisabled(_In_ WDFDEVICE Device, _In_ WDF_POWER_DEVICE_STATE TargetState)
{
    PGT_DEVICE_CONTEXT ctx = GtGetDeviceContext(Device);
    UNREFERENCED_PARAMETER(TargetState);

    InterlockedExchange(&ctx->TeardownStopping, 1);
    KeSetEvent(&ctx->StormAbortEvent, IO_NO_INCREMENT, FALSE);
    if (ctx->StormWorkItem != NULL) {
        WdfWorkItemFlush(ctx->StormWorkItem);
    }
    return STATUS_SUCCESS;
}

static NTSTATUS
GtOnD0Exit(_In_ WDFDEVICE Device, _In_ WDF_POWER_DEVICE_STATE TargetState)
{
    PGT_DEVICE_CONTEXT ctx = GtGetDeviceContext(Device);
    GT_CONTACT_STATE empty[GT_MAX_CONTACTS];
    UNREFERENCED_PARAMETER(TargetState);

    ctx->InterruptReady = FALSE;
    RtlZeroMemory(empty, sizeof(empty));
    GtSubmitHidContacts(ctx, empty);
    GtWriteTelemetry(ctx);
    return STATUS_SUCCESS;
}

static NTSTATUS
GtOnDeviceAdd(_In_ WDFDRIVER Driver, _Inout_ PWDFDEVICE_INIT DeviceInit)
{
    NTSTATUS status;
    WDF_PNPPOWER_EVENT_CALLBACKS pnp;
    WDF_OBJECT_ATTRIBUTES attr;
    WDF_IO_QUEUE_CONFIG qCfg;
    WDF_INTERRUPT_CONFIG irqCfg;
    WDF_WORKITEM_CONFIG wiCfg;
    WDFDEVICE device;
    PGT_DEVICE_CONTEXT ctx;

    UNREFERENCED_PARAMETER(Driver);

    WdfFdoInitSetFilter(DeviceInit);

    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnp);
    pnp.EvtDevicePrepareHardware = GtOnPrepareHardware;
    pnp.EvtDeviceReleaseHardware = GtOnReleaseHardware;
    pnp.EvtDeviceD0Entry = GtOnD0Entry;
    pnp.EvtDeviceD0ExitPreInterruptsDisabled = GtOnD0ExitPreInterruptsDisabled;
    pnp.EvtDeviceD0Exit = GtOnD0Exit;
    WdfDeviceInitSetPnpPowerEventCallbacks(DeviceInit, &pnp);

    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attr, GT_DEVICE_CONTEXT);
    status = WdfDeviceCreate(&DeviceInit, &attr, &device);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    ctx = GtGetDeviceContext(device);
    RtlZeroMemory(ctx, sizeof(*ctx));
    ctx->FxDevice = device;
    KeInitializeEvent(&ctx->StormAbortEvent, NotificationEvent, FALSE);
    GtLoadRegistryConfig(ctx);

    status = WdfWaitLockCreate(WDF_NO_OBJECT_ATTRIBUTES, &ctx->TouchLock);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&qCfg, WdfIoQueueDispatchParallel);
    qCfg.EvtIoInternalDeviceControl = GtOnInternalDeviceControl;
    status = WdfIoQueueCreate(device, &qCfg, WDF_NO_OBJECT_ATTRIBUTES, &ctx->IoQueue);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    WDF_IO_QUEUE_CONFIG_INIT(&qCfg, WdfIoQueueDispatchManual);
    status = WdfIoQueueCreate(device, &qCfg, WDF_NO_OBJECT_ATTRIBUTES, &ctx->PingPongQueue);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    WDF_WORKITEM_CONFIG_INIT(&wiCfg, GtStormWorkItem);
    WDF_OBJECT_ATTRIBUTES_INIT(&attr);
    attr.ParentObject = device;
    status = WdfWorkItemCreate(&wiCfg, &attr, &ctx->StormWorkItem);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    WDF_INTERRUPT_CONFIG_INIT(&irqCfg, GtOnInterruptIsr, NULL);
    irqCfg.PassiveHandling = TRUE;
    status = WdfInterruptCreate(device, &irqCfg, WDF_NO_OBJECT_ATTRIBUTES, &ctx->Interrupt);
    return status;
}

NTSTATUS
DriverEntry(_In_ PDRIVER_OBJECT DriverObject, _In_ PUNICODE_STRING RegistryPath)
{
    WDF_DRIVER_CONFIG cfg;
    WDF_DRIVER_CONFIG_INIT(&cfg, GtOnDeviceAdd);
    return WdfDriverCreate(DriverObject, RegistryPath, WDF_NO_OBJECT_ATTRIBUTES, &cfg, WDF_NO_HANDLE);
}
