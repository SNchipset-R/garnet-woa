/*++
    Copyright (c) Microsoft Corporation. All Rights Reserved.
    Copyright (c) Bingxing Wang. All Rights Reserved.
    Copyright (c) LumiaWoA authors. All Rights Reserved.

    Module Name:

        spb.c

    Abstract:

        SPB (SPI) transfer helpers for the FT3683G

    Environment:

        Kernel mode

    Revision History:

--*/

#include <internal.h>
#include <controller.h>
#include "_spb.h"
#include <spb.h>
#define RESHUB_USE_HELPER_ROUTINES
#include <reshub.h>
#include <breadcrumbs.h>

#define FTS_SPI_RETRY_COUNT 3
#define FTS_SPI_CS_HIGH_DELAY_US 150
// G29: IOCTL_SPB_FULL_DUPLEX bounded to 100 ms instead of an unbounded
// WdfIoTargetSendIoctlSynchronously - the first post-reset transfer
// hanging (no bugcheck/WHEA, FtStage stuck at 22/ResetPulse) is the
// working theory for the watchdog crashdump; this turns a hang into an
// observable STATUS_IO_TIMEOUT instead of wedging the boot.
#define FTS_SPB_TIMEOUT_MS 100

//
// Sends one IOCTL_SPB_FULL_DUPLEX (or any SPB ioctl) request with a
// bounded timeout instead of WdfIoTargetSendIoctlSynchronously's
// unbounded wait. On timeout, WdfRequestSend itself cancels the sent
// request and returns FALSE; we report STATUS_IO_TIMEOUT regardless of
// what status the cancel race leaves on the request object.
//
static NTSTATUS
FtsSendIoctlWithTimeout(
    IN SPB_CONTEXT* SpbContext,
    IN ULONG IoctlCode,
    IN PVOID Buffer,
    IN size_t BufferLength,
    OUT ULONG_PTR* BytesTransferred
)
{
    NTSTATUS status;
    WDFREQUEST request = NULL;
    WDFMEMORY memory = NULL;
    WDF_OBJECT_ATTRIBUTES memAttributes;
    WDF_REQUEST_SEND_OPTIONS sendOptions;
    BOOLEAN sent;

    if (BytesTransferred != NULL)
    {
        *BytesTransferred = 0;
    }

    status = WdfRequestCreate(WDF_NO_OBJECT_ATTRIBUTES, SpbContext->SpbIoTarget, &request);
    if (!NT_SUCCESS(status))
    {
        return status;
    }

    WDF_OBJECT_ATTRIBUTES_INIT(&memAttributes);
    memAttributes.ParentObject = request;

    status = WdfMemoryCreatePreallocated(&memAttributes, Buffer, BufferLength, &memory);
    if (!NT_SUCCESS(status))
    {
        WdfObjectDelete(request);
        return status;
    }

    status = WdfIoTargetFormatRequestForIoctl(
        SpbContext->SpbIoTarget, request, IoctlCode, memory, NULL, NULL, NULL);
    if (!NT_SUCCESS(status))
    {
        WdfObjectDelete(request);
        return status;
    }

    // 1.0.6.0: SYNCHRONOUS is required. Without it WdfRequestSend is async:
    // status was read before completion and the request was deleted while
    // qcspi/GPI still used it (stack transfer list + buffers) - G29/G30 hang.
    // Synchronous + timeout: WdfRequestSend returns after completion or
    // cancel; WdfRequestGetStatus then gives the real status (incl. timeout).
    WDF_REQUEST_SEND_OPTIONS_INIT(&sendOptions,
        WDF_REQUEST_SEND_OPTION_SYNCHRONOUS | WDF_REQUEST_SEND_OPTION_TIMEOUT);
    WDF_REQUEST_SEND_OPTIONS_SET_TIMEOUT(&sendOptions, WDF_REL_TIMEOUT_IN_MS(FTS_SPB_TIMEOUT_MS));

    sent = WdfRequestSend(request, SpbContext->SpbIoTarget, &sendOptions);
    if (!sent)
    {
        status = STATUS_IO_TIMEOUT;
    }
    else
    {
        status = WdfRequestGetStatus(request);
    }

    if (BytesTransferred != NULL)
    {
        *BytesTransferred = (ULONG_PTR)WdfRequestGetInformation(request);
    }

    WdfObjectDelete(request);
    return status;
}

static VOID FtsDelayAfterTransfer(IN ULONG Ordinal)
{
    LARGE_INTEGER interval;

    interval.QuadPart = -(LONGLONG)FTS_SPI_CS_HIGH_DELAY_US * 10;
    KeDelayExecutionThread(KernelMode, FALSE, &interval);

    // G30: prove the 150-us delay actually returned. Stage 36 is the next
    // free number (25-35 are taken); ordinal identifies the transfer.
    FtBreadcrumbRamUpdate(36, "DelayRet", Ordinal, STATUS_SUCCESS, NULL, 0);
}

static void crckermit(UINT8* data, UINT32 len, UINT16* crc_out)
{
    UINT32 i = 0;
    UINT16 j = 0;
    UINT16 crc = 0xFFFF;

    for (i = 0; i < len; i++) {
        crc ^= data[i];
        for (j = 0; j < 8; j++) {
            if (crc & 0x01)
                crc = (crc >> 1) ^ 0x8408;
            else
                crc = (crc >> 1);
        }
    }

    *crc_out = crc;
}

static int rdata_check(UINT8* rdata, UINT32 rlen)
{
    UINT16 crc_calc = 0;
    UINT16 crc_read = 0;

    crckermit(rdata, rlen - 2, &crc_calc);
    crc_read = (UINT16)(rdata[rlen - 1] << 8) + rdata[rlen - 2];
    if (crc_calc != crc_read) {
        return -1;
    }

    return 0;
}

NTSTATUS FTS_Read(IN SPB_CONTEXT* SpbContext, IN UINT8* cmd, OUT UINT8* data, IN UINT32 datalen) {
    NTSTATUS status = STATUS_IO_DEVICE_ERROR;
    WDFMEMORY memoryRead = NULL, memoryWrite = NULL;
    PUCHAR bufferRead, bufferWrite;
    UINT32 txlen = 0;
    UINT32 txlen_need = datalen + 9;
    UINT8 ctrl = (0x80 | 0x20);
    UINT32 dp = 0;
    ULONG_PTR bytesTransferred = 0;

    if (cmd == NULL || data == NULL || datalen == 0 || datalen > MAXUSHORT)
    {
        return STATUS_INVALID_PARAMETER;
    }

    WdfWaitLockAcquire(SpbContext->SpbLock, NULL);
    if (txlen_need > DEFAULT_SPB_BUFFER_SIZE)
    {
        status = WdfMemoryCreate(
            WDF_NO_OBJECT_ATTRIBUTES,
            NonPagedPoolNx,
            TOUCH_POOL_TAG,
            txlen_need,
            &memoryWrite,
            &bufferWrite);

        if (!NT_SUCCESS(status))
        {
            Trace(TRACE_LEVEL_ERROR, TRACE_SPB, "Error allocating memory for Spb write - 0x%08lX", status);
            goto exit;
        }

        status = WdfMemoryCreate(
            WDF_NO_OBJECT_ATTRIBUTES,
            NonPagedPoolNx,
            TOUCH_POOL_TAG,
            txlen_need,
            &memoryRead,
            &bufferRead);

        if (!NT_SUCCESS(status))
        {
            Trace(TRACE_LEVEL_ERROR, TRACE_SPB, "Error allocating memory for Spb read - 0x%08lX", status);
            goto exit;
        }
    }
    else {
        bufferWrite = (PUCHAR)WdfMemoryGetBuffer(SpbContext->WriteMemory, NULL);
        bufferRead = (PUCHAR)WdfMemoryGetBuffer(SpbContext->ReadMemory, NULL);
    }

    RtlZeroMemory(bufferWrite, txlen_need);
    bufferWrite[txlen++] = cmd[0];
    bufferWrite[txlen++] = ctrl;
    bufferWrite[txlen++] = (datalen >> 8) & 0xFF;
    bufferWrite[txlen++] = datalen & 0xFF;
    dp = txlen + 3;
    txlen = dp + datalen;
    if (ctrl & 0x20) {
        txlen = txlen + 2;
    }

    SPB_TRANSFER_LIST_AND_ENTRIES(2) seq;
    SPB_TRANSFER_LIST_INIT(&(seq.List), 2);

    {
        ULONG index = 0;
        seq.List.Transfers[index] = SPB_TRANSFER_LIST_ENTRY_INIT_SIMPLE(
            SpbTransferDirectionToDevice,
            0,
            bufferWrite,
            (ULONG)txlen
        );
        seq.List.Transfers[index + 1] = SPB_TRANSFER_LIST_ENTRY_INIT_SIMPLE(
            SpbTransferDirectionFromDevice,
            0,
            bufferRead,
            (ULONG)txlen
        );
    }

    for (UINT32 attempt = 0; attempt < FTS_SPI_RETRY_COUNT; attempt++) {
        ULONG spiOrdinal = FtBreadcrumbNextSpiOrdinal(SpbContext->FxDevice);

        // 1.0.7.0 diagnostic: mark only the requested RX extent (txlen) with
        // 0xA5 so controller-written bytes are distinguishable from untouched
        // storage. Previously 0xFF was written over txlen_need bytes, which
        // made a sampled-high MISO indistinguishable from prefill.
        RtlFillMemory(bufferRead, txlen, 0xA5);
        bytesTransferred = 0;
        FtBreadcrumbSetSpiStage(SpbContext->FxDevice, TRUE, spiOrdinal, STATUS_PENDING, NULL, 0);
        status = FtsSendIoctlWithTimeout(
            SpbContext,
            IOCTL_SPB_FULL_DUPLEX,
            &seq,
            sizeof(seq),
            &bytesTransferred
        );
        // FtSpiRx is a REG_BINARY capped at 16 bytes; passing the actual
        // transfer length makes its VALUE LENGTH record bytesTransferred.
        FtBreadcrumbSetSpiStage(SpbContext->FxDevice, FALSE, spiOrdinal, status,
                                bufferRead, (ULONG)bytesTransferred);
        FtBreadcrumbSetSpiTransferLengths(SpbContext->FxDevice,
                                          (ULONG)bytesTransferred, txlen);
        FtsDelayAfterTransfer(spiOrdinal);

        if (!NT_SUCCESS(status)) {
            FtBreadcrumbRamUpdate(28, "SpbRead:XferFail", spiOrdinal, status, NULL, 0);
            continue;
        }

        FtBreadcrumbRamUpdate(25, "SpbRead:XferOk", spiOrdinal, status, bufferRead,
                              (ULONG)bytesTransferred);

        if ((bufferRead[3] & 0xA0) == 0) {
            int ret = rdata_check(&bufferRead[dp], txlen - dp);
            if (ret < 0) {
                // G29c: this Trace()/DbgPrintEx pair used to run on every
                // CRC-fail retry; dropped - not proven safe in this exact
                // window (SpiDone:1 -> never SpiSubmit:2), replaced by the
                // RAM-only breadcrumb below (no registry/DbgPrint call).
                status = STATUS_DATA_ERROR;
                FtBreadcrumbRamUpdate(28, "SpbRead:CrcFail", spiOrdinal, status, bufferRead, 16);
                continue;
            }
            RtlCopyMemory(data, &bufferRead[dp], datalen);
            status = STATUS_SUCCESS;
            break;
        }
        else {
            // G29c: same removal as the CRC-fail branch above, same reason.
            status = STATUS_IO_DEVICE_ERROR;
            FtBreadcrumbRamUpdate(26, "SpbRead:BadResp", spiOrdinal, status, bufferRead,
                                  (ULONG)bytesTransferred);
        }

        FtBreadcrumbRamUpdate(27, "SpbRead:LoopEnd", spiOrdinal, status, NULL, 0);
    }
exit:
    if (NULL != memoryRead)
    {
        WdfObjectDelete(memoryRead);
    }

    if (NULL != memoryWrite)
    {
        WdfObjectDelete(memoryWrite);
    }
    WdfWaitLockRelease(SpbContext->SpbLock);
    return status;
}

NTSTATUS FTS_Write(IN SPB_CONTEXT* SpbContext, IN UINT8* cmd, IN UINT32 writelen) {
    NTSTATUS status = STATUS_IO_DEVICE_ERROR;
    WDFMEMORY memoryRead = NULL, memoryWrite = NULL;
    PUCHAR bufferRead, bufferWrite;
    UINT32 txlen = 0;
    UINT32 txlen_need = writelen + 9;
    UINT32 datalen = writelen - 1;
    ULONG_PTR bytesTransferred = 0;

    if (cmd == NULL || writelen == 0 || writelen > (UINT32)MAXUSHORT + 1)
    {
        return STATUS_INVALID_PARAMETER;
    }

    WdfWaitLockAcquire(SpbContext->SpbLock, NULL);
    if (txlen_need > DEFAULT_SPB_BUFFER_SIZE)
    {
        status = WdfMemoryCreate(
            WDF_NO_OBJECT_ATTRIBUTES,
            NonPagedPoolNx,
            TOUCH_POOL_TAG,
            txlen_need,
            &memoryWrite,
            &bufferWrite);

        if (!NT_SUCCESS(status))
        {
            Trace(TRACE_LEVEL_ERROR, TRACE_SPB, "Error allocating memory for Spb write - 0x%08lX", status);
            goto exit;
        }

        status = WdfMemoryCreate(
            WDF_NO_OBJECT_ATTRIBUTES,
            NonPagedPoolNx,
            TOUCH_POOL_TAG,
            txlen_need,
            &memoryRead,
            &bufferRead);

        if (!NT_SUCCESS(status))
        {
            Trace(TRACE_LEVEL_ERROR, TRACE_SPB, "Error allocating memory for Spb read - 0x%08lX", status);
            goto exit;
        }
    }
    else
    {
        bufferWrite = (PUCHAR)WdfMemoryGetBuffer(SpbContext->WriteMemory, NULL);
        bufferRead = (PUCHAR)WdfMemoryGetBuffer(SpbContext->ReadMemory, NULL);
    }

    RtlZeroMemory(bufferWrite, txlen_need);
    bufferWrite[txlen++] = cmd[0];
    bufferWrite[txlen++] = 0x00;
    bufferWrite[txlen++] = (datalen >> 8) & 0xFF;
    bufferWrite[txlen++] = datalen & 0xFF;
    if (datalen > 0) {
        txlen = txlen + 3;
        RtlCopyMemory(&bufferWrite[txlen], &cmd[1], datalen);
        txlen = txlen + datalen;
    }

    SPB_TRANSFER_LIST_AND_ENTRIES(2) seq;
    SPB_TRANSFER_LIST_INIT(&(seq.List), 2);

    {
        ULONG index = 0;
        seq.List.Transfers[index] = SPB_TRANSFER_LIST_ENTRY_INIT_SIMPLE(
            SpbTransferDirectionToDevice,
            0,
            bufferWrite,
            (ULONG)txlen
        );
        seq.List.Transfers[index + 1] = SPB_TRANSFER_LIST_ENTRY_INIT_SIMPLE(
            SpbTransferDirectionFromDevice,
            0,
            bufferRead,
            (ULONG)txlen
        );
    }

    for (UINT32 attempt = 0; attempt < FTS_SPI_RETRY_COUNT; attempt++) {
        ULONG spiOrdinal = FtBreadcrumbNextSpiOrdinal(SpbContext->FxDevice);

        RtlFillMemory(bufferRead, txlen_need, 0xFF);
        bytesTransferred = 0;
        FtBreadcrumbSetSpiStage(SpbContext->FxDevice, TRUE, spiOrdinal, STATUS_PENDING, NULL, 0);
        status = FtsSendIoctlWithTimeout(
            SpbContext,
            IOCTL_SPB_FULL_DUPLEX,
            &seq,
            sizeof(seq),
            &bytesTransferred
        );
        FtBreadcrumbSetSpiStage(SpbContext->FxDevice, FALSE, spiOrdinal, status, bufferRead, 16);
        FtsDelayAfterTransfer(spiOrdinal);
        if (!NT_SUCCESS(status)) {
            FtBreadcrumbRamUpdate(28, "SpbWrite:XferFail", spiOrdinal, status, NULL, 0);
            continue;
        }
        if ((bufferRead[3] & 0xA0) == 0) {
            status = STATUS_SUCCESS;
            FtBreadcrumbRamUpdate(25, "SpbWrite:XferOk", spiOrdinal, status, bufferRead, 16);
            break;
        }
        // G29c: Trace()/DbgPrintEx removed here, same reasoning as FTS_Read.
        status = STATUS_IO_DEVICE_ERROR;
        FtBreadcrumbRamUpdate(26, "SpbWrite:BadResp", spiOrdinal, status, bufferRead, 16);
        FtBreadcrumbRamUpdate(27, "SpbWrite:LoopEnd", spiOrdinal, status, NULL, 0);
    }

exit:
    if (NULL != memoryRead)
    {
        WdfObjectDelete(memoryRead);
    }

    if (NULL != memoryWrite)
    {
        WdfObjectDelete(memoryWrite);
    }
    WdfWaitLockRelease(SpbContext->SpbLock);
    return status;
}

VOID
SpbTargetDeinitialize(
    IN WDFDEVICE FxDevice,
    IN SPB_CONTEXT* SpbContext
)
/*++

  Routine Description:

    This helper routine is used to free any members added to the SPB_CONTEXT,
    note the SPB I/O target is parented to the device and will be
    closed and free'd when the device is removed.

  Arguments:

    FxDevice   - Handle to the framework device object
    SpbContext - Pointer to the current device context

  Return Value:

    NTSTATUS Status indicating success or failure

--*/
{
    UNREFERENCED_PARAMETER(FxDevice);

    //
    // 1.0.10.0: idempotent (called from SpbTargetInitialize failure AND
    // OnReleaseHardware -> was a double WdfObjectDelete). Target is closed
    // and deleted here, not left open until device delete: it is opened
    // exclusive (ShareAccess=0), so a stop/start or a live driver swap
    // re-open would hit STATUS_SHARING_VIOLATION. WdfIoTargetClose waits
    // for sent I/O; every send is bounded (FTS_SPB_TIMEOUT_MS).
    //
    if (SpbContext->SpbIoTarget != NULL)
    {
        WdfIoTargetClose(SpbContext->SpbIoTarget);
        WdfObjectDelete(SpbContext->SpbIoTarget);
        SpbContext->SpbIoTarget = NULL;
    }

    if (SpbContext->SpbLock != NULL)
    {
        WdfObjectDelete(SpbContext->SpbLock);
        SpbContext->SpbLock = NULL;
    }

    if (SpbContext->ReadMemory != NULL)
    {
        WdfObjectDelete(SpbContext->ReadMemory);
        SpbContext->ReadMemory = NULL;
    }

    if (SpbContext->WriteMemory != NULL)
    {
        WdfObjectDelete(SpbContext->WriteMemory);
        SpbContext->WriteMemory = NULL;
    }
}

NTSTATUS
SpbTargetInitialize(
    IN WDFDEVICE FxDevice,
    IN SPB_CONTEXT* SpbContext
)
/*++

  Routine Description:

    This helper routine opens the Spb I/O target and
    initializes a request object used for the lifetime
    of communication between this driver and Spb.

  Arguments:

    FxDevice   - Handle to the framework device object
    SpbContext - Pointer to the current device context

  Return Value:

    NTSTATUS Status indicating success or failure

--*/
{
    WDF_OBJECT_ATTRIBUTES objectAttributes;
    WDF_IO_TARGET_OPEN_PARAMS openParams;
    UNICODE_STRING spbDeviceName;
    WCHAR spbDeviceNameBuffer[RESOURCE_HUB_PATH_SIZE];
    NTSTATUS status;

    SpbContext->FxDevice = FxDevice;

    WDF_OBJECT_ATTRIBUTES_INIT(&objectAttributes);
    objectAttributes.ParentObject = FxDevice;

    status = WdfIoTargetCreate(
        FxDevice,
        &objectAttributes,
        &SpbContext->SpbIoTarget);

    if (!NT_SUCCESS(status))
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_SPB,
            "Error creating IoTarget object - 0x%08lX",
            status);

        SpbContext->SpbIoTarget = NULL; // 1.0.10.0: create failed -> no handle to delete
        goto exit;
    }

    RtlInitEmptyUnicodeString(
        &spbDeviceName,
        spbDeviceNameBuffer,
        sizeof(spbDeviceNameBuffer));

    status = RESOURCE_HUB_CREATE_PATH_FROM_ID(
        &spbDeviceName,
        SpbContext->ResHubId.LowPart,
        SpbContext->ResHubId.HighPart);

    if (!NT_SUCCESS(status))
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_SPB,
            "Error creating Spb resource hub path string - 0x%08lX",
            status);
        goto exit;
    }

    WDF_IO_TARGET_OPEN_PARAMS_INIT_OPEN_BY_NAME(
        &openParams,
        &spbDeviceName,
        (GENERIC_READ | GENERIC_WRITE));

    openParams.ShareAccess = 0;
    openParams.CreateDisposition = FILE_OPEN;
    openParams.FileAttributes = FILE_ATTRIBUTE_NORMAL;

    status = WdfIoTargetOpen(SpbContext->SpbIoTarget, &openParams);

    if (!NT_SUCCESS(status))
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_SPB,
            "Error opening Spb target for communication - 0x%08lX",
            status);
        goto exit;
    }

    //
    // Allocate some fixed-size buffers from NonPagedPoolNx for typical
    // Spb transaction sizes to avoid pool fragmentation in most cases
    //
    status = WdfMemoryCreate(
        WDF_NO_OBJECT_ATTRIBUTES,
        NonPagedPoolNx,
        TOUCH_POOL_TAG,
        DEFAULT_SPB_BUFFER_SIZE,
        &SpbContext->WriteMemory,
        NULL);

    if (!NT_SUCCESS(status))
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_SPB,
            "Error allocating default memory for Spb write - 0x%08lX",
            status);
        goto exit;
    }

    status = WdfMemoryCreate(
        WDF_NO_OBJECT_ATTRIBUTES,
        NonPagedPoolNx,
        TOUCH_POOL_TAG,
        DEFAULT_SPB_BUFFER_SIZE,
        &SpbContext->ReadMemory,
        NULL);

    if (!NT_SUCCESS(status))
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_SPB,
            "Error allocating default memory for Spb read - 0x%08lX",
            status);
        goto exit;
    }

    //
    // Allocate a waitlock to guard access to the default buffers
    //
    status = WdfWaitLockCreate(
        WDF_NO_OBJECT_ATTRIBUTES,
        &SpbContext->SpbLock);

    if (!NT_SUCCESS(status))
    {
        Trace(
            TRACE_LEVEL_ERROR,
            TRACE_SPB,
            "Error creating Spb Waitlock - 0x%08lX",
            status);
        goto exit;
    }

exit:

    if (!NT_SUCCESS(status))
    {
        SpbTargetDeinitialize(FxDevice, SpbContext);
    }

    return status;
}
