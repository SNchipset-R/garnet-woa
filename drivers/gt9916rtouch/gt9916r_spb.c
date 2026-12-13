/*++
 * Gt9916rTouch - Goodix GT9916R (Berlin-D) SPI & Hardware Protocol Layer
 *
 * Implements bounded full-duplex SPB transfers compatible with Qualcomm
 * qcspi8380.sys (SpiSerialBus V1 on \_SB.SP12), Goodix Berlin-D 0xF1/0xF0
 * framing, firmware version / IC info parsing, and 10-point frame decoding.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 garnet-woa contributors
 --*/
#include "gt9916r.h"
#define RESHUB_USE_HELPER_ROUTINES
#include <reshub.h>

static USHORT GtReadLe16(_In_ const UCHAR* p)
{
    return (USHORT)((USHORT)p[0] | ((USHORT)p[1] << 8));
}

static ULONG GtReadLe32(_In_ const UCHAR* p)
{
    return ((ULONG)p[0]) |
           ((ULONG)p[1] << 8) |
           ((ULONG)p[2] << 16) |
           ((ULONG)p[3] << 24);
}

static BOOLEAN GtCheckSum16(_In_ const UCHAR* data, _In_ ULONG len)
{
    ULONG sum = 0;
    ULONG i;
    USHORT expected;

    if (len < 2) {
        return FALSE;
    }
    for (i = 0; i < len - 2; i++) {
        sum += data[i];
    }
    expected = GtReadLe16(&data[len - 2]);
    return ((USHORT)(sum & 0xFFFFu) == expected);
}

static NTSTATUS
GtSendSpbIoctlTimeout(
    _In_ PGT_DEVICE_CONTEXT Ctx,
    _In_ ULONG IoctlCode,
    _In_ PVOID Buffer,
    _In_ size_t BufferLength
)
{
    NTSTATUS status;
    WDFREQUEST request = NULL;
    WDFMEMORY memory = NULL;
    WDF_OBJECT_ATTRIBUTES memAttr;
    WDF_REQUEST_SEND_OPTIONS sendOpts;

    status = WdfRequestCreate(WDF_NO_OBJECT_ATTRIBUTES, Ctx->SpbTarget, &request);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    WDF_OBJECT_ATTRIBUTES_INIT(&memAttr);
    memAttr.ParentObject = request;

    status = WdfMemoryCreatePreallocated(&memAttr, Buffer, BufferLength, &memory);
    if (!NT_SUCCESS(status)) {
        WdfObjectDelete(request);
        return status;
    }

    status = WdfIoTargetFormatRequestForIoctl(
        Ctx->SpbTarget, request, IoctlCode, memory, NULL, NULL, NULL);
    if (!NT_SUCCESS(status)) {
        WdfObjectDelete(request);
        return status;
    }

    WDF_REQUEST_SEND_OPTIONS_INIT(&sendOpts,
        WDF_REQUEST_SEND_OPTION_SYNCHRONOUS | WDF_REQUEST_SEND_OPTION_TIMEOUT);
    WDF_REQUEST_SEND_OPTIONS_SET_TIMEOUT(&sendOpts, WDF_REL_TIMEOUT_IN_MS(GT_SPB_TIMEOUT_MS));

    if (!WdfRequestSend(request, Ctx->SpbTarget, &sendOpts)) {
        status = STATUS_IO_TIMEOUT;
    } else {
        status = WdfRequestGetStatus(request);
    }

    WdfObjectDelete(request);
    return status;
}

NTSTATUS
GtSpbInitialize(_In_ PGT_DEVICE_CONTEXT Ctx)
{
    NTSTATUS status;
    WDF_OBJECT_ATTRIBUTES attr;
    WDF_IO_TARGET_OPEN_PARAMS openParams;
    UNICODE_STRING path;
    WCHAR pathBuf[RESOURCE_HUB_PATH_SIZE];

    WDF_OBJECT_ATTRIBUTES_INIT(&attr);
    attr.ParentObject = Ctx->FxDevice;

    status = WdfIoTargetCreate(Ctx->FxDevice, &attr, &Ctx->SpbTarget);
    if (!NT_SUCCESS(status)) {
        Ctx->SpbTarget = NULL;
        goto fail;
    }

    RtlInitEmptyUnicodeString(&path, pathBuf, sizeof(pathBuf));
    status = RESOURCE_HUB_CREATE_PATH_FROM_ID(&path,
        Ctx->SpbResHubId.LowPart, Ctx->SpbResHubId.HighPart);
    if (!NT_SUCCESS(status)) {
        goto fail;
    }

    WDF_IO_TARGET_OPEN_PARAMS_INIT_OPEN_BY_NAME(
        &openParams, &path, (GENERIC_READ | GENERIC_WRITE));
    openParams.ShareAccess = 0;
    openParams.CreateDisposition = FILE_OPEN;
    openParams.FileAttributes = FILE_ATTRIBUTE_NORMAL;

    status = WdfIoTargetOpen(Ctx->SpbTarget, &openParams);
    if (!NT_SUCCESS(status)) {
        goto fail;
    }

    status = WdfMemoryCreate(WDF_NO_OBJECT_ATTRIBUTES, NonPagedPoolNx, GT_POOL_TAG,
        GT_SPI_MAX_XFER, &Ctx->TxMemory, NULL);
    if (!NT_SUCCESS(status)) {
        goto fail;
    }

    status = WdfMemoryCreate(WDF_NO_OBJECT_ATTRIBUTES, NonPagedPoolNx, GT_POOL_TAG,
        GT_SPI_MAX_XFER, &Ctx->RxMemory, NULL);
    if (!NT_SUCCESS(status)) {
        goto fail;
    }

    status = WdfWaitLockCreate(WDF_NO_OBJECT_ATTRIBUTES, &Ctx->SpbLock);
    if (!NT_SUCCESS(status)) {
        goto fail;
    }

    return STATUS_SUCCESS;

fail:
    GtSpbDeinitialize(Ctx);
    return status;
}

VOID
GtSpbDeinitialize(_In_ PGT_DEVICE_CONTEXT Ctx)
{
    if (Ctx->SpbTarget != NULL) {
        WdfIoTargetClose(Ctx->SpbTarget);
        WdfObjectDelete(Ctx->SpbTarget);
        Ctx->SpbTarget = NULL;
    }
    if (Ctx->SpbLock != NULL) {
        WdfObjectDelete(Ctx->SpbLock);
        Ctx->SpbLock = NULL;
    }
    if (Ctx->TxMemory != NULL) {
        WdfObjectDelete(Ctx->TxMemory);
        Ctx->TxMemory = NULL;
    }
    if (Ctx->RxMemory != NULL) {
        WdfObjectDelete(Ctx->RxMemory);
        Ctx->RxMemory = NULL;
    }
}

NTSTATUS
GtResetGpioInitialize(_In_ PGT_DEVICE_CONTEXT Ctx)
{
    NTSTATUS status;
    WDF_OBJECT_ATTRIBUTES attr;
    WDF_IO_TARGET_OPEN_PARAMS openParams;
    UNICODE_STRING path;
    WCHAR pathBuf[RESOURCE_HUB_PATH_SIZE];

    if (!Ctx->HasResetGpio) {
        return STATUS_SUCCESS;
    }

    WDF_OBJECT_ATTRIBUTES_INIT(&attr);
    attr.ParentObject = Ctx->FxDevice;

    status = WdfIoTargetCreate(Ctx->FxDevice, &attr, &Ctx->ResetGpioTarget);
    if (!NT_SUCCESS(status)) {
        Ctx->ResetGpioTarget = NULL;
        return status;
    }

    RtlInitEmptyUnicodeString(&path, pathBuf, sizeof(pathBuf));
    status = RESOURCE_HUB_CREATE_PATH_FROM_ID(&path,
        Ctx->ResetGpioId.LowPart, Ctx->ResetGpioId.HighPart);
    if (!NT_SUCCESS(status)) {
        WdfObjectDelete(Ctx->ResetGpioTarget);
        Ctx->ResetGpioTarget = NULL;
        return status;
    }

    WDF_IO_TARGET_OPEN_PARAMS_INIT_OPEN_BY_NAME(&openParams, &path, FILE_GENERIC_WRITE);
    status = WdfIoTargetOpen(Ctx->ResetGpioTarget, &openParams);
    if (!NT_SUCCESS(status)) {
        WdfObjectDelete(Ctx->ResetGpioTarget);
        Ctx->ResetGpioTarget = NULL;
        return status;
    }

    return STATUS_SUCCESS;
}

VOID
GtResetGpioDeinitialize(_In_ PGT_DEVICE_CONTEXT Ctx)
{
    if (Ctx->ResetGpioTarget != NULL) {
        WdfIoTargetClose(Ctx->ResetGpioTarget);
        WdfObjectDelete(Ctx->ResetGpioTarget);
        Ctx->ResetGpioTarget = NULL;
    }
}

static NTSTATUS
GtSetResetPin(_In_ WDFIOTARGET Gpio, _In_ UCHAR Level)
{
    WDF_MEMORY_DESCRIPTOR inDesc, outDesc;
    WDF_REQUEST_SEND_OPTIONS sendOpts;
    UCHAR val = Level;

    WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&inDesc, &val, sizeof(val));
    WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&outDesc, &val, sizeof(val));
    WDF_REQUEST_SEND_OPTIONS_INIT(&sendOpts, WDF_REQUEST_SEND_OPTION_TIMEOUT);
    WDF_REQUEST_SEND_OPTIONS_SET_TIMEOUT(&sendOpts, WDF_REL_TIMEOUT_IN_MS(GT_GPIO_TIMEOUT_MS));

    return WdfIoTargetSendIoctlSynchronously(
        Gpio, NULL, IOCTL_GPIO_WRITE_PINS, &inDesc, &outDesc, &sendOpts, NULL);
}

NTSTATUS
GtResetController(_In_ PGT_DEVICE_CONTEXT Ctx)
{
    LARGE_INTEGER delay;
    NTSTATUS status;

    if (!Ctx->HasResetGpio || Ctx->ResetGpioTarget == NULL) {
        return STATUS_SUCCESS;
    }

    status = GtSetResetPin(Ctx->ResetGpioTarget, 0);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    delay.QuadPart = -10LL * 10000LL; /* 10 ms reset low */
    KeDelayExecutionThread(KernelMode, FALSE, &delay);

    status = GtSetResetPin(Ctx->ResetGpioTarget, 1);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    delay.QuadPart = -100LL * 10000LL; /* 100 ms post-reset firmware settle */
    KeDelayExecutionThread(KernelMode, FALSE, &delay);
    return STATUS_SUCCESS;
}

NTSTATUS
GtSpiRead(
    _In_ PGT_DEVICE_CONTEXT Ctx,
    _In_ ULONG RegAddr,
    _Out_writes_bytes_(Len) PUCHAR Buf,
    _In_ ULONG Len
)
{
    NTSTATUS status = STATUS_IO_DEVICE_ERROR;
    ULONG prefixLen;
    ULONG totalLen;
    PUCHAR txBuf;
    PUCHAR rxBuf;
    ULONG attempt;
    LARGE_INTEGER csDelay;

    if (Buf == NULL || Len == 0 || Ctx->SpbTarget == NULL || Ctx->SpbLock == NULL) {
        return STATUS_INVALID_PARAMETER;
    }

    prefixLen = 1u + 4u + Ctx->SpiDummyLen;
    totalLen = prefixLen + Len;
    if (totalLen > GT_SPI_MAX_XFER) {
        return STATUS_BUFFER_OVERFLOW;
    }

    WdfWaitLockAcquire(Ctx->SpbLock, NULL);
    txBuf = (PUCHAR)WdfMemoryGetBuffer(Ctx->TxMemory, NULL);
    rxBuf = (PUCHAR)WdfMemoryGetBuffer(Ctx->RxMemory, NULL);

    RtlFillMemory(txBuf, totalLen, 0xFF);
    txBuf[0] = GT_SPI_FLAG_RD;
    txBuf[1] = (UCHAR)((RegAddr >> 24) & 0xFF);
    txBuf[2] = (UCHAR)((RegAddr >> 16) & 0xFF);
    txBuf[3] = (UCHAR)((RegAddr >> 8) & 0xFF);
    txBuf[4] = (UCHAR)(RegAddr & 0xFF);

    SPB_TRANSFER_LIST_AND_ENTRIES(2) seq;
    SPB_TRANSFER_LIST_INIT(&(seq.List), 2);
    seq.List.Transfers[0] = SPB_TRANSFER_LIST_ENTRY_INIT_SIMPLE(
        SpbTransferDirectionToDevice, 0, txBuf, totalLen);
    seq.List.Transfers[1] = SPB_TRANSFER_LIST_ENTRY_INIT_SIMPLE(
        SpbTransferDirectionFromDevice, 0, rxBuf, totalLen);

    for (attempt = 0; attempt < GT_SPI_RETRY_COUNT; attempt++) {
        RtlFillMemory(rxBuf, totalLen, 0xA5);
        status = GtSendSpbIoctlTimeout(Ctx, IOCTL_SPB_FULL_DUPLEX, &seq, sizeof(seq));
        csDelay.QuadPart = -150LL * 10LL; /* 150 us CS-high inter-frame guard */
        KeDelayExecutionThread(KernelMode, FALSE, &csDelay);
        if (NT_SUCCESS(status)) {
            RtlCopyMemory(Buf, &rxBuf[prefixLen], Len);
            break;
        }
    }

    WdfWaitLockRelease(Ctx->SpbLock);
    return status;
}

NTSTATUS
GtSpiWrite(
    _In_ PGT_DEVICE_CONTEXT Ctx,
    _In_ ULONG RegAddr,
    _In_reads_bytes_(Len) const UCHAR* Buf,
    _In_ ULONG Len
)
{
    NTSTATUS status = STATUS_IO_DEVICE_ERROR;
    ULONG totalLen = GT_SPI_WR_PREFIX_LEN + Len;
    PUCHAR txBuf;
    PUCHAR rxBuf;
    ULONG attempt;
    LARGE_INTEGER csDelay;

    if (Buf == NULL || Len == 0 || Ctx->SpbTarget == NULL || Ctx->SpbLock == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    if (totalLen > GT_SPI_MAX_XFER) {
        return STATUS_BUFFER_OVERFLOW;
    }

    WdfWaitLockAcquire(Ctx->SpbLock, NULL);
    txBuf = (PUCHAR)WdfMemoryGetBuffer(Ctx->TxMemory, NULL);
    rxBuf = (PUCHAR)WdfMemoryGetBuffer(Ctx->RxMemory, NULL);

    txBuf[0] = GT_SPI_FLAG_WR;
    txBuf[1] = (UCHAR)((RegAddr >> 24) & 0xFF);
    txBuf[2] = (UCHAR)((RegAddr >> 16) & 0xFF);
    txBuf[3] = (UCHAR)((RegAddr >> 8) & 0xFF);
    txBuf[4] = (UCHAR)(RegAddr & 0xFF);
    RtlCopyMemory(&txBuf[GT_SPI_WR_PREFIX_LEN], Buf, Len);

    SPB_TRANSFER_LIST_AND_ENTRIES(2) seq;
    SPB_TRANSFER_LIST_INIT(&(seq.List), 2);
    seq.List.Transfers[0] = SPB_TRANSFER_LIST_ENTRY_INIT_SIMPLE(
        SpbTransferDirectionToDevice, 0, txBuf, totalLen);
    seq.List.Transfers[1] = SPB_TRANSFER_LIST_ENTRY_INIT_SIMPLE(
        SpbTransferDirectionFromDevice, 0, rxBuf, totalLen);

    for (attempt = 0; attempt < GT_SPI_RETRY_COUNT; attempt++) {
        status = GtSendSpbIoctlTimeout(Ctx, IOCTL_SPB_FULL_DUPLEX, &seq, sizeof(seq));
        csDelay.QuadPart = -150LL * 10LL;
        KeDelayExecutionThread(KernelMode, FALSE, &csDelay);
        if (NT_SUCCESS(status)) {
            break;
        }
    }

    WdfWaitLockRelease(Ctx->SpbLock);
    return status;
}

static BOOLEAN GtBufAllZeroOrFF(_In_ const UCHAR* b, _In_ ULONG len)
{
    BOOLEAN allZero = TRUE, allFF = TRUE;
    ULONG i;
    for (i = 0; i < len; i++) {
        if (b[i] != 0x00) allZero = FALSE;
        if (b[i] != 0xFF) allFF = FALSE;
    }
    return allZero || allFF;
}

NTSTATUS
GtProbeChip(_In_ PGT_DEVICE_CONTEXT Ctx)
{
    /* Goodix Berlin fw_version struct at 0x10014 is 72 bytes:
     *   [0..5]   rom_pid[6]
     *   [6..8]   rom_vid[3]
     *   [9]      rom_vid_reserved
     *   [10..17] patch_pid[8]   (e.g. "9916\0\0\0\0" or "9916R...")
     *   [18..21] patch_vid[4]
     *   [22]     patch_vid_reserved
     *   [23]     sensor_id
     *   ...
     *   [70..71] checksum (u16 LE sum of bytes 0..69)
     */
    UCHAR fwVer[72];
    UCHAR icHdr[64];
    NTSTATUS status = STATUS_DEVICE_NOT_READY;
    ULONG attempt;
    LARGE_INTEGER delay;

    if (Ctx->SpiDisabled) {
        Ctx->ProbeStatus = STATUS_SUCCESS;
        return STATUS_SUCCESS;
    }

    RtlZeroMemory(Ctx->PatchPid, sizeof(Ctx->PatchPid));

    for (attempt = 0; attempt < 5; attempt++) {
        RtlZeroMemory(fwVer, sizeof(fwVer));
        status = GtSpiRead(Ctx, GT_REG_FW_VERSION_ADDR, fwVer, sizeof(fwVer));
        if (NT_SUCCESS(status) && !GtBufAllZeroOrFF(fwVer, sizeof(fwVer))) {
            /* Validate checksum or ASCII digits in patch_pid[10..13] */
            BOOLEAN csumOk = GtCheckSum16(fwVer, sizeof(fwVer));
            BOOLEAN pidAscii = (fwVer[10] >= '0' && fwVer[10] <= '9' &&
                                fwVer[11] >= '0' && fwVer[11] <= '9');
            if (csumOk || pidAscii) {
                RtlCopyMemory(Ctx->PatchPid, &fwVer[10], 8);
                Ctx->PatchPid[8] = '\0';
                status = STATUS_SUCCESS;
                break;
            }
            status = STATUS_DEVICE_NOT_READY;
        }
        delay.QuadPart = -150LL * 10000LL;
        KeDelayExecutionThread(KernelMode, FALSE, &delay);
    }

    if (!NT_SUCCESS(status)) {
        /* Go inert safely: prevents IRQ storm on FocalTech-panel garnet units */
        Ctx->SpiDisabled = TRUE;
        Ctx->InterruptReady = FALSE;
        Ctx->ProbeStatus = status;
        GtWriteTelemetry(Ctx);
        return STATUS_SUCCESS;
    }

    /* Try to locate dynamic touch_data_addr from Berlin-D ic_info if not overridden */
    if (Ctx->TouchDataAddr == 0) {
        Ctx->TouchDataAddr = GT_REG_TOUCH_DATA_FALLBACK;
        RtlZeroMemory(icHdr, sizeof(icHdr));
        if (NT_SUCCESS(GtSpiRead(Ctx, GT_REG_IC_INFO_ADDR_D, icHdr, sizeof(icHdr)))) {
            /* Berlin-D ic_info misc block typically holds touch_data_addr
             * in the 0x10100..0x10800 SRAM window; scan aligned u32 values
             * only if length header looks sane (64..512 bytes). */
            USHORT infoLen = GtReadLe16(icHdr);
            if (infoLen >= 64 && infoLen <= 512) {
                /* Offset of misc.touch_data_addr varies slightly across FW
                 * builds; validate known candidate range or keep 0x10308. */
                ULONG cand = GtReadLe32(&icHdr[56]);
                if (cand >= 0x10100u && cand <= 0x10900u) {
                    Ctx->TouchDataAddr = cand;
                }
            }
        }
    }

    Ctx->ProbeStatus = STATUS_SUCCESS;
    Ctx->InterruptReady = TRUE;
    GtWriteTelemetry(Ctx);
    return STATUS_SUCCESS;
}

NTSTATUS
GtReadTouchFrame(
    _In_ PGT_DEVICE_CONTEXT Ctx,
    _Out_ GT_CONTACT_STATE Contacts[GT_MAX_CONTACTS],
    _Out_ PBOOLEAN HasEvent
)
{
    UCHAR buf[GT_MAX_FRAME_LEN];
    UCHAR clearByte = 0x00;
    NTSTATUS status;
    UCHAR eventStatus;
    UCHAR touchNum;
    ULONG i;

    RtlZeroMemory(Contacts, sizeof(GT_CONTACT_STATE) * GT_MAX_CONTACTS);
    *HasEvent = FALSE;

    if (Ctx->SpiDisabled || !Ctx->InterruptReady) {
        return STATUS_SUCCESS;
    }

    /* First read header + 2 points (fast path for 0/1/2 fingers = 26 bytes) */
    status = GtSpiRead(Ctx, Ctx->TouchDataAddr, buf,
        GT_EVENT_HEAD_LEN + 2 * GT_BYTES_PER_POINT + GT_CHECKSUM_LEN);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    eventStatus = buf[0];
    if ((eventStatus & GT_EVENT_TOUCH_FLAG) == 0) {
        return STATUS_SUCCESS;
    }

    if (!GtCheckSum16(buf, GT_EVENT_HEAD_LEN)) {
        /* Clear status so INT does not stay asserted */
        (VOID)GtSpiWrite(Ctx, Ctx->TouchDataAddr, &clearByte, 1);
        return STATUS_DATA_ERROR;
    }

    touchNum = buf[2] & 0x0Fu;
    if (touchNum > GT_MAX_CONTACTS) {
        touchNum = GT_MAX_CONTACTS;
    }

    /* If > 2 contacts, read remaining point records + trailing checksum */
    if (touchNum > 2) {
        ULONG extraOffset = GT_EVENT_HEAD_LEN + 2 * GT_BYTES_PER_POINT;
        ULONG extraLen = (touchNum - 2) * GT_BYTES_PER_POINT + GT_CHECKSUM_LEN;
        status = GtSpiRead(Ctx, Ctx->TouchDataAddr + extraOffset,
            &buf[extraOffset], extraLen);
        if (!NT_SUCCESS(status)) {
            (VOID)GtSpiWrite(Ctx, Ctx->TouchDataAddr, &clearByte, 1);
            return status;
        }
    }

    /* Always clear event status register immediately after capture */
    (VOID)GtSpiWrite(Ctx, Ctx->TouchDataAddr, &clearByte, 1);

    /* Verify coordinate payload checksum when touchNum > 0 */
    if (touchNum > 0) {
        ULONG coordLen = touchNum * GT_BYTES_PER_POINT + GT_CHECKSUM_LEN;
        if (!GtCheckSum16(&buf[GT_EVENT_HEAD_LEN], coordLen)) {
            return STATUS_DATA_ERROR;
        }
    }

    for (i = 0; i < touchNum; i++) {
        const UCHAR* rec = &buf[GT_EVENT_HEAD_LEN + i * GT_BYTES_PER_POINT];
        UCHAR trackId = (rec[0] >> 4) & 0x0Fu;
        ULONG rawX = GtReadLe16(&rec[2]);
        ULONG rawY = GtReadLe16(&rec[4]);
        ULONG x = rawX;
        ULONG y = rawY;

        if (trackId >= GT_MAX_CONTACTS) {
            continue;
        }

        if (Ctx->SwapXY) {
            ULONG tmp = x;
            x = y;
            y = tmp;
        }
        if (x >= Ctx->MaxX) x = Ctx->MaxX - 1;
        if (y >= Ctx->MaxY) y = Ctx->MaxY - 1;
        if (Ctx->InvertX) x = (Ctx->MaxX - 1) - x;
        if (Ctx->InvertY) y = (Ctx->MaxY - 1) - y;

        Contacts[trackId].Active = TRUE;
        Contacts[trackId].X = (USHORT)x;
        Contacts[trackId].Y = (USHORT)y;
    }

    *HasEvent = TRUE;
    return STATUS_SUCCESS;
}

VOID
GtWriteTelemetry(_In_ PGT_DEVICE_CONTEXT Ctx)
{
    WDFKEY key = NULL;
    NTSTATUS status;
    DECLARE_CONST_UNICODE_STRING(valProbe, L"ProbeStatus");
    DECLARE_CONST_UNICODE_STRING(valAddr,  L"TouchDataAddrUsed");
    DECLARE_CONST_UNICODE_STRING(valIrq,   L"IrqCount");
    DECLARE_CONST_UNICODE_STRING(valRep,   L"ReportCount");

    status = WdfDeviceOpenRegistryKey(Ctx->FxDevice, PLUGPLAY_REGKEY_DEVICE,
        KEY_SET_VALUE, WDF_NO_OBJECT_ATTRIBUTES, &key);
    if (!NT_SUCCESS(status)) {
        return;
    }

    (VOID)WdfRegistryAssignULong(key, &valProbe, (ULONG)Ctx->ProbeStatus);
    (VOID)WdfRegistryAssignULong(key, &valAddr,  Ctx->TouchDataAddr);
    (VOID)WdfRegistryAssignULong(key, &valIrq,   Ctx->IrqCount);
    (VOID)WdfRegistryAssignULong(key, &valRep,   Ctx->ReportCount);
    WdfRegistryClose(key);
}
