// Diagnostic breadcrumbs. See include/breadcrumbs.h.
#include <internal.h>
#include <controller.h>
#include <breadcrumbs.h>
#include <ntstrsafe.h>
#include <intrin.h>

// Both builds: FtDisableSpi runtime gate (behaviour, not diagnostics).
BOOLEAN FtBreadcrumbIsSpiDisabled(IN WDFDEVICE FxDevice)
{
    WDFDRIVER driver = WdfDeviceGetDriver(FxDevice);
    WDFKEY key;
    NTSTATUS status;
    ULONG value = 0;
    DECLARE_UNICODE_STRING_SIZE(valueName, 32);
    status = WdfDriverOpenParametersRegistryKey(driver, KEY_QUERY_VALUE, WDF_NO_OBJECT_ATTRIBUTES, &key);
    if (!NT_SUCCESS(status)) return FALSE;
    RtlInitUnicodeString(&valueName, L"FtDisableSpi");
    status = WdfRegistryQueryULong(key, &valueName, &value);
    WdfRegistryClose(key);
    return NT_SUCCESS(status) && value != 0;
}

#if FT_DIAG

// ARM64 Generic Timer counter register (ksarm64.h's ARM64_CNTVCT), not
// re-included here to avoid pulling in the whole kernel-mode ARM64
// assembler header for one constant.
#define FT_ARM64_CNTVCT 0x5f02

__declspec(align(64)) static volatile FT_BREADCRUMB_RAM g_FtBreadcrumbRam;
// Zero is the initialized (unlocked) KSPIN_LOCK representation; this lock is
// deliberately image-static with the dump anchor and serializes all writers.
static KSPIN_LOCK g_FtBreadcrumbRamLock;

// G30 diagnostic heartbeat. Separate 64-B-aligned line so its cache clean
// cannot be confused with the breadcrumb line; both live in nonpaged static
// storage, so a RAM dump retains them.
__declspec(align(64)) static volatile FT_HEARTBEAT_RAM g_FtHeartbeatRam;

static KEVENT g_FtHeartbeatStopEvent;
static WDFKEY g_FtHeartbeatKey = NULL;  // opened once at start (PASSIVE, PrepareHardware); closed after thread exit
static KSPIN_LOCK g_FtHeartbeatLock;
static PVOID g_FtHeartbeatThread;
static WDFDEVICE g_FtHeartbeatDevice;
// 1.0.10.0: driver-object ref held by the thread so the image cannot unload
// under it if FtHeartbeatStop's bounded wait times out.
static PDRIVER_OBJECT g_FtHeartbeatDriverObject;
#define FT_HEARTBEAT_STOP_TIMEOUT_MS 2000
static BOOLEAN g_FtHeartbeatLeaked = FALSE;  // stop timed out: never restart
static BOOLEAN g_FtHeartbeatRunning = FALSE;
static BOOLEAN g_FtHeartbeatInitialized = FALSE;

// P6 frame capture ring: snapshot buffer used only by heartbeat thread (single caller).
static FT_FRAME_ENTRY s_FtFrameRingSnapshot[FT_FRAME_RING_COUNT];

static VOID
FtBreadcrumbWriteULong(
    IN WDFKEY Key,
    IN PCWSTR Name,
    IN ULONG Value
    )
{
    DECLARE_UNICODE_STRING_SIZE(valueName, 64);
    RtlInitUnicodeString(&valueName, Name);
    (VOID)WdfRegistryAssignULong(Key, &valueName, Value);
}

static VOID
FtBreadcrumbUpdateDeviceState(
    IN WDFDEVICE FxDevice,
    IN ULONG Stage,
    IN PCWSTR Name,
    IN NTSTATUS Status,
    IN PUCHAR RxBytes,
    IN ULONG RxLen
    )
{
    PDEVICE_EXTENSION devContext = GetDeviceContext(FxDevice);
    KIRQL previousIrql;
    CHAR asciiName[16];
    SIZE_T i;

    RtlZeroMemory(asciiName, sizeof(asciiName));
    KeAcquireSpinLock(&devContext->FtBreadcrumbLock, &previousIrql);
    devContext->FtStage = (LONG)Stage;
    devContext->FtLastStatus = (LONG)Status;
    RtlZeroMemory(devContext->FtStageName, sizeof(devContext->FtStageName));
    for (i = 0; i < RTL_NUMBER_OF(devContext->FtStageName) - 1 && Name[i] != L'\0'; i++)
    {
        devContext->FtStageName[i] = Name[i];
    }
    if (RxBytes != NULL)
    {
        devContext->FtSpiRxLength = RxLen > sizeof(devContext->FtSpiRx) ? sizeof(devContext->FtSpiRx) : RxLen;
        RtlZeroMemory(devContext->FtSpiRx, sizeof(devContext->FtSpiRx));
        RtlCopyMemory(devContext->FtSpiRx, RxBytes, devContext->FtSpiRxLength);
    }
    KeReleaseSpinLock(&devContext->FtBreadcrumbLock, previousIrql);

    for (i = 0; i < sizeof(asciiName) - 1 && Name[i] != L'\0'; i++)
    {
        asciiName[i] = (CHAR)Name[i];
    }
    FtBreadcrumbRamUpdate(Stage, asciiName, 0, Status, RxBytes, RxLen);
}

VOID FtBreadcrumbSetChipId(IN WDFDEVICE FxDevice, IN UCHAR High, IN UCHAR Low)
{
    WDFKEY key;
    if (NT_SUCCESS(WdfDeviceOpenRegistryKey(FxDevice, PLUGPLAY_REGKEY_DEVICE, KEY_SET_VALUE,
                                            WDF_NO_OBJECT_ATTRIBUTES, &key)))
    {
        FtBreadcrumbWriteULong(key, L"FtChipId", ((ULONG)High << 8) | Low);
        WdfRegistryClose(key);
    }
}

VOID FtBreadcrumbSetChipMode(IN WDFDEVICE FxDevice, IN ULONG Mode)
{
    WDFKEY key;
    if (NT_SUCCESS(WdfDeviceOpenRegistryKey(FxDevice, PLUGPLAY_REGKEY_DEVICE, KEY_SET_VALUE,
                                            WDF_NO_OBJECT_ATTRIBUTES, &key)))
    {
        FtBreadcrumbWriteULong(key, L"FtChipMode", Mode);
        WdfRegistryClose(key);
    }
}

VOID FtBreadcrumbSetChipTries(IN WDFDEVICE FxDevice, IN ULONG Tries)
{
    WDFKEY key;
    if (NT_SUCCESS(WdfDeviceOpenRegistryKey(FxDevice, PLUGPLAY_REGKEY_DEVICE, KEY_SET_VALUE,
                                            WDF_NO_OBJECT_ATTRIBUTES, &key)))
    {
        FtBreadcrumbWriteULong(key, L"FtChipTries", Tries);
        WdfRegistryClose(key);
    }
}

VOID FtBreadcrumbSetLastStatus(IN WDFDEVICE FxDevice, IN NTSTATUS Status)
{
    GetDeviceContext(FxDevice)->FtLastStatus = (LONG)Status;
}

VOID FtBreadcrumbSetSpiStatus(IN WDFDEVICE FxDevice, IN NTSTATUS Status)
{
    GetDeviceContext(FxDevice)->FtSpiStatus = (LONG)Status;
}

VOID FtBreadcrumbIncrementIrqCount(IN WDFDEVICE FxDevice)
{
    InterlockedIncrement(&GetDeviceContext(FxDevice)->FtIrqCount);
}

VOID FtBreadcrumbIncrementReportCount(IN WDFDEVICE FxDevice)
{
    InterlockedIncrement(&GetDeviceContext(FxDevice)->FtReportCount);
}

static VOID FtBreadcrumbWriteDriverStage(IN WDFKEY Key, IN ULONG Stage, IN PCWSTR Name, IN NTSTATUS Status)
{
    DECLARE_UNICODE_STRING_SIZE(valueName, 64);
    UNICODE_STRING nameValue;
    FtBreadcrumbRamUpdate(Stage, "DriverStage", 0, Status, NULL, 0);
    FtBreadcrumbWriteULong(Key, L"FtStage", Stage);
    RtlInitUnicodeString(&valueName, L"FtStageName");
    RtlInitUnicodeString(&nameValue, Name);
    (VOID)WdfRegistryAssignUnicodeString(Key, &valueName, &nameValue);
    FtBreadcrumbWriteULong(Key, L"FtStatus", (ULONG)Status);
}

VOID FtBreadcrumbSetDriverStage(IN WDFDRIVER Driver, IN ULONG Stage, IN PCWSTR Name, IN NTSTATUS Status)
{
    WDFKEY key;
    if (NT_SUCCESS(WdfDriverOpenParametersRegistryKey(Driver, KEY_SET_VALUE,
                                                      WDF_NO_OBJECT_ATTRIBUTES, &key)))
    {
        FtBreadcrumbWriteDriverStage(key, Stage, Name, Status);
        WdfRegistryClose(key);
    }
}

VOID FtBreadcrumbSetDeviceStage(IN WDFDEVICE FxDevice, IN ULONG Stage, IN PCWSTR Name, IN NTSTATUS Status)
{
    FtBreadcrumbUpdateDeviceState(FxDevice, Stage, Name, Status, NULL, 0);
}

ULONG FtBreadcrumbNextSpiOrdinal(IN WDFDEVICE FxDevice)
{
    return (ULONG)InterlockedIncrement(&GetDeviceContext(FxDevice)->FtSpiOrdinal);
}

VOID FtBreadcrumbSetSpiStage(IN WDFDEVICE FxDevice, IN BOOLEAN Submit, IN ULONG Ordinal,
                             IN NTSTATUS Status, IN PUCHAR RxBytes, IN ULONG RxLen)
{
    CHAR name[16];
    (VOID)RtlStringCchPrintfA(name, RTL_NUMBER_OF(name), Submit ? "SpiSubmit:%lu" : "SpiDone:%lu", Ordinal);
    FtBreadcrumbUpdateDeviceState(FxDevice, 24, Submit ? L"SpiSubmit" : L"SpiDone", Status, RxBytes, RxLen);
    FtBreadcrumbRamUpdate(24, name, Ordinal, Status, RxBytes, RxLen);
}

VOID FtBreadcrumbSetSpiTransferLengths(IN WDFDEVICE FxDevice, IN ULONG BytesTransferred, IN ULONG TxLen)
{
    PDEVICE_EXTENSION devContext = GetDeviceContext(FxDevice);
    devContext->FtSpiBytes = (LONG)BytesTransferred;
    devContext->FtSpiTxLen = (LONG)TxLen;
}

VOID FtFrameRingAppend(IN WDFDEVICE FxDevice, IN ULONG PointCount, IN PUCHAR RawData, IN ULONG DataLen)
{
    PDEVICE_EXTENSION devContext = GetDeviceContext(FxDevice);
    KIRQL previousIrql;
    ULONG idx;
    PFT_FRAME_ENTRY entry;
    ULONG copyLen;

    KeAcquireSpinLock(&devContext->FtFrameRingLock, &previousIrql);
    idx = devContext->FtFrameRingIdx % FT_FRAME_RING_COUNT;
    entry = &devContext->FtFrameRing[idx];
    entry->Timestamp = (ULONG64)_ReadStatusReg(FT_ARM64_CNTVCT);
    entry->PointCount = PointCount;
    RtlZeroMemory(entry->Data, FT_FRAME_DATA_SIZE);
    if (RawData != NULL) {
        copyLen = DataLen > FT_FRAME_DATA_SIZE ? FT_FRAME_DATA_SIZE : DataLen;
        RtlCopyMemory(entry->Data, RawData, copyLen);
    }
    devContext->FtFrameRingIdx = (idx + 1) % FT_FRAME_RING_COUNT;
    KeReleaseSpinLock(&devContext->FtFrameRingLock, previousIrql);
}

static VOID FtFrameRingPublishIfChanged(IN PDEVICE_EXTENSION devContext, IN OUT PULONG LastRingIdx)
{
    ULONG ringIdx;
    KIRQL previousIrql;
    WDFKEY key;
    DECLARE_UNICODE_STRING_SIZE(valueName, 32);

    KeAcquireSpinLock(&devContext->FtFrameRingLock, &previousIrql);
    ringIdx = devContext->FtFrameRingIdx;
    RtlCopyMemory(s_FtFrameRingSnapshot, (PVOID)devContext->FtFrameRing,
                  sizeof(s_FtFrameRingSnapshot));
    KeReleaseSpinLock(&devContext->FtFrameRingLock, previousIrql);

    if (ringIdx == *LastRingIdx) return;
    key = g_FtHeartbeatKey;
    if (key == NULL) { *LastRingIdx = ringIdx; return; }

    RtlInitUnicodeString(&valueName, L"FtFrameRing");
    (VOID)WdfRegistryAssignValue(key, &valueName, REG_BINARY,
                                 sizeof(s_FtFrameRingSnapshot), s_FtFrameRingSnapshot);
    FtBreadcrumbWriteULong(key, L"FtFrameRingIdx", ringIdx);
    *LastRingIdx = ringIdx;
}

VOID
FtBreadcrumbRamUpdate(
    IN ULONG Stage,
    IN PCSTR StageNameAscii,
    IN ULONG Ordinal,
    IN NTSTATUS Status,
    IN PUCHAR RxBytes,
    IN ULONG RxLen
)
{
    PFT_BREADCRUMB_RAM r = (PFT_BREADCRUMB_RAM)&g_FtBreadcrumbRam;
    SIZE_T i;
    KIRQL previousIrql;

    KeAcquireSpinLock(&g_FtBreadcrumbRamLock, &previousIrql);
    RtlCopyMemory((PVOID)r->Magic, FT_BREADCRUMB_RAM_MAGIC, sizeof(r->Magic));
    r->Stage = Stage;
    r->Ordinal = Ordinal;
    r->LastStatus = Status;
    r->Cntvct = (ULONG64)_ReadStatusReg(FT_ARM64_CNTVCT);

    RtlZeroMemory((PVOID)r->StageName, sizeof(r->StageName));
    for (i = 0; i < sizeof(r->StageName) - 1 && StageNameAscii[i] != '\0'; i++)
    {
        r->StageName[i] = StageNameAscii[i];
    }

    if (RxBytes != NULL)
    {
        ULONG copyLen = RxLen > sizeof(r->Rx) ? (ULONG)sizeof(r->Rx) : RxLen;
        RtlZeroMemory((PVOID)r->Rx, sizeof(r->Rx));
        RtlCopyMemory((PVOID)r->Rx, RxBytes, copyLen);
    }

    //
    // Make the update visible to a RAM dump even without OS cooperation:
    // barrier so the stores above complete, clean (not invalidate - keep
    // our own copy) the cache line(s) covering the struct back to DRAM,
    // then a second barrier so the clean itself is complete before any
    // caller proceeds (e.g. into a hang). sizeof(FT_BREADCRUMB_RAM) is 44
    // and the struct is 64-byte aligned, so one cache line covers it on
    // any ARM64 core with a line size >= 44B (true for every known
    // SM7435-class core; not re-derived from CTR_EL0 here).
    //
    __dsb(_ARM64_BARRIER_SY);
    __asm__ __volatile__("dc civac, %0" :: "r"(r) : "memory");
    __dsb(_ARM64_BARRIER_SY);
    KeReleaseSpinLock(&g_FtBreadcrumbRamLock, previousIrql);
}

static VOID
FtHeartbeatPublishChanged(IN WDFDEVICE FxDevice, IN PDEVICE_EXTENSION devContext,
                           IN PBOOLEAN HavePublished, IN OUT PLONG LastIrq,
                           IN OUT PLONG LastReports, IN OUT PLONG LastStage,
                           IN OUT PLONG LastStatus, IN OUT PLONG LastSpiStatus,
                           IN OUT PLONG LastSpiBytes, IN OUT PLONG LastSpiTxLen,
                           IN OUT PWCHAR LastStageName, IN OUT PUCHAR LastSpiRx,
                           IN OUT PULONG LastSpiRxLength)
{
    LONG irq = devContext->FtIrqCount, reports = devContext->FtReportCount;
    LONG stage, status, spiStatus, spiBytes, spiTxLen;
    WCHAR stageName[24]; UCHAR spiRx[16]; ULONG spiRxLength;
    KIRQL previousIrql; WDFKEY key;
    DECLARE_UNICODE_STRING_SIZE(valueName, 32); UNICODE_STRING stringValue;
    BOOLEAN changed;

    KeAcquireSpinLock(&devContext->FtBreadcrumbLock, &previousIrql);
    stage = devContext->FtStage; status = devContext->FtLastStatus;
    spiStatus = devContext->FtSpiStatus; spiBytes = devContext->FtSpiBytes;
    spiTxLen = devContext->FtSpiTxLen; spiRxLength = devContext->FtSpiRxLength;
    RtlCopyMemory(stageName, devContext->FtStageName, sizeof(stageName));
    RtlCopyMemory(spiRx, devContext->FtSpiRx, sizeof(spiRx));
    KeReleaseSpinLock(&devContext->FtBreadcrumbLock, previousIrql);

    changed = !*HavePublished || irq != *LastIrq || reports != *LastReports ||
              stage != *LastStage || status != *LastStatus || spiStatus != *LastSpiStatus ||
              spiBytes != *LastSpiBytes || spiTxLen != *LastSpiTxLen ||
              spiRxLength != *LastSpiRxLength ||
              RtlCompareMemory(stageName, LastStageName, sizeof(stageName)) != sizeof(stageName) ||
              RtlCompareMemory(spiRx, LastSpiRx, sizeof(spiRx)) != sizeof(spiRx);
    UNREFERENCED_PARAMETER(FxDevice);
    // Never open the PnP device key from this thread: IoOpenDeviceRegistryKey can wait on
    // PnP locks held by a stopping device while FtHeartbeatStop waits for this thread.
    key = g_FtHeartbeatKey;
    if (!changed || key == NULL)
        return;

    FtBreadcrumbWriteULong(key, L"FtIrqCount", (ULONG)irq);
    FtBreadcrumbWriteULong(key, L"FtReports", (ULONG)reports);
    FtBreadcrumbWriteULong(key, L"FtStage", (ULONG)stage);
    RtlInitUnicodeString(&valueName, L"FtStageName");
    RtlInitUnicodeString(&stringValue, stageName);
    (VOID)WdfRegistryAssignUnicodeString(key, &valueName, &stringValue);
    FtBreadcrumbWriteULong(key, L"FtLastStatus", (ULONG)status);
    FtBreadcrumbWriteULong(key, L"FtSpiStatus", (ULONG)spiStatus);
    FtBreadcrumbWriteULong(key, L"FtSpiBytes", (ULONG)spiBytes);
    FtBreadcrumbWriteULong(key, L"FtSpiTxLen", (ULONG)spiTxLen);
    RtlInitUnicodeString(&valueName, L"FtSpiRx");
    (VOID)WdfRegistryAssignValue(key, &valueName, REG_BINARY, spiRxLength, spiRx);

    *HavePublished = TRUE; *LastIrq = irq; *LastReports = reports; *LastStage = stage;
    *LastStatus = status; *LastSpiStatus = spiStatus; *LastSpiBytes = spiBytes;
    *LastSpiTxLen = spiTxLen; *LastSpiRxLength = spiRxLength;
    RtlCopyMemory(LastStageName, stageName, sizeof(stageName));
    RtlCopyMemory(LastSpiRx, spiRx, sizeof(spiRx));
}

static VOID FtHeartbeatThreadRoutine(IN PVOID Context)
{
    WDFDEVICE fxDevice = (WDFDEVICE)Context;
    PDEVICE_EXTENSION devContext = GetDeviceContext(fxDevice);
    PFT_HEARTBEAT_RAM h = (PFT_HEARTBEAT_RAM)&g_FtHeartbeatRam;
    LARGE_INTEGER interval; ULONG spiRxLength = 0;
    ULONG64 lastPublish = (ULONG64)_ReadStatusReg(FT_ARM64_CNTVCT);
    LONG lastIrq = 0, lastReports = 0, lastStage = 0, lastStatus = 0;
    LONG lastSpiStatus = 0, lastSpiBytes = 0, lastSpiTxLen = 0;
    WCHAR lastStageName[24] = { 0 }; UCHAR lastSpiRx[16] = { 0 };
    BOOLEAN havePublished = FALSE;
    ULONG lastRingIdx = (ULONG)-1;  // sentinel: force first ring publish
    interval.QuadPart = -10000;
    for (;;)
    {
        KeDelayExecutionThread(KernelMode, FALSE, &interval);
        if (KeReadStateEvent(&g_FtHeartbeatStopEvent) != 0) break;
        RtlCopyMemory((PVOID)h->Magic, FT_HEARTBEAT_RAM_MAGIC, sizeof(h->Magic));
        h->Counter++; h->LastStage = ((PFT_BREADCRUMB_RAM)&g_FtBreadcrumbRam)->Stage;
        h->Cntvct = (ULONG64)_ReadStatusReg(FT_ARM64_CNTVCT);
        h->CpuNumber = KeGetCurrentProcessorNumberEx(NULL);
        __dsb(_ARM64_BARRIER_SY); __asm__ __volatile__("dc civac, %0" :: "r"(h) : "memory"); __dsb(_ARM64_BARRIER_SY);
        if ((ULONG64)_ReadStatusReg(FT_ARM64_CNTVCT) - lastPublish >= 19200000ULL) {  // 1 s @19.2 MHz
            lastPublish = (ULONG64)_ReadStatusReg(FT_ARM64_CNTVCT);
            FtHeartbeatPublishChanged(fxDevice, devContext, &havePublished, &lastIrq,
                &lastReports, &lastStage, &lastStatus, &lastSpiStatus, &lastSpiBytes,
                &lastSpiTxLen, lastStageName, lastSpiRx, &spiRxLength);
            FtFrameRingPublishIfChanged(devContext, &lastRingIdx);
        }
    }
    // 1.0.10.0: release the image ref (deferred delete: the actual
    // unload, if last ref, runs on a worker after we return).
    if (g_FtHeartbeatDriverObject != NULL)
    {
        ObDereferenceObjectDeferDelete(g_FtHeartbeatDriverObject);
    }
    PsTerminateSystemThread(STATUS_SUCCESS);
}

VOID FtHeartbeatStart(IN WDFDEVICE FxDevice)
{
    HANDLE threadHandle; PVOID threadObject = NULL; KIRQL previousIrql; NTSTATUS status;
    if (!g_FtHeartbeatInitialized) {
        KeInitializeSpinLock(&g_FtHeartbeatLock);
        KeInitializeEvent(&g_FtHeartbeatStopEvent, NotificationEvent, FALSE);
        g_FtHeartbeatInitialized = TRUE;
    }
    if (g_FtHeartbeatRunning || g_FtHeartbeatLeaked) return;
    KeClearEvent(&g_FtHeartbeatStopEvent);
    if (g_FtHeartbeatKey == NULL &&
        !NT_SUCCESS(WdfDeviceOpenRegistryKey(FxDevice, PLUGPLAY_REGKEY_DEVICE, KEY_SET_VALUE,
                                             WDF_NO_OBJECT_ATTRIBUTES, &g_FtHeartbeatKey)))
        g_FtHeartbeatKey = NULL;  // heartbeat still runs (RAM only)
    if (g_FtHeartbeatKey != NULL) {
        DECLARE_CONST_UNICODE_STRING(verName, L"FtDriverVersion");
        DECLARE_CONST_UNICODE_STRING(verValue, FT_DRIVER_VERSION_DIAG_W);
        (VOID)WdfRegistryAssignUnicodeString(g_FtHeartbeatKey, &verName, &verValue);
    }
    WdfObjectReference(FxDevice);
    g_FtHeartbeatDriverObject = WdfDriverWdmGetDriverObject(WdfDeviceGetDriver(FxDevice));
    ObReferenceObject(g_FtHeartbeatDriverObject);
    status = PsCreateSystemThread(&threadHandle, THREAD_ALL_ACCESS, NULL, NULL, NULL,
                                  FtHeartbeatThreadRoutine, FxDevice);
    if (!NT_SUCCESS(status)) {
        ObDereferenceObject(g_FtHeartbeatDriverObject); g_FtHeartbeatDriverObject = NULL;
        WdfObjectDereference(FxDevice); return;
    }
    status = ObReferenceObjectByHandle(threadHandle, THREAD_ALL_ACCESS, NULL, KernelMode, &threadObject, NULL);
    if (!NT_SUCCESS(status)) {
        KeSetEvent(&g_FtHeartbeatStopEvent, IO_NO_INCREMENT, FALSE);
        ZwClose(threadHandle);
        // Keep the reference rather than risk device teardown while the
        // unreferenced thread still executes. This path is not expected for
        // a kernel-created thread handle.
        return;
    }
    ZwClose(threadHandle);
    KeAcquireSpinLock(&g_FtHeartbeatLock, &previousIrql);
    g_FtHeartbeatThread = threadObject; g_FtHeartbeatDevice = FxDevice; g_FtHeartbeatRunning = TRUE;
    KeReleaseSpinLock(&g_FtHeartbeatLock, previousIrql);
}

VOID FtHeartbeatStop(VOID)
{
    PVOID threadObject; WDFDEVICE fxDevice; KIRQL previousIrql;
    if (!g_FtHeartbeatInitialized) return;
    KeSetEvent(&g_FtHeartbeatStopEvent, IO_NO_INCREMENT, FALSE);
    KeAcquireSpinLock(&g_FtHeartbeatLock, &previousIrql);
    threadObject = g_FtHeartbeatThread; fxDevice = g_FtHeartbeatDevice;
    g_FtHeartbeatThread = NULL; g_FtHeartbeatDevice = NULL; g_FtHeartbeatRunning = FALSE;
    KeReleaseSpinLock(&g_FtHeartbeatLock, previousIrql);
    if (threadObject != NULL) {
        // 1.0.10.0: bounded wait (thread polls the event every 1 ms; only a
        // stuck registry write could hold it). On timeout leak key + device
        // ref + driver ref: the thread still uses them, and its driver ref
        // keeps the image mapped. Leak > hang in PnP remove.
        LARGE_INTEGER timeout;
        NTSTATUS waitStatus;
        timeout.QuadPart = -(LONGLONG)FT_HEARTBEAT_STOP_TIMEOUT_MS * 10000;
        FtBreadcrumbRamUpdate(49, "HbStop:Wait", 0, STATUS_SUCCESS, NULL, 0);
        waitStatus = KeWaitForSingleObject(threadObject, Executive, KernelMode, FALSE, &timeout);
        ObDereferenceObject(threadObject);
        if (waitStatus == STATUS_TIMEOUT) {
            FtBreadcrumbRamUpdate(49, "HbStop:Timeout", 0, STATUS_TIMEOUT, NULL, 0);
            g_FtHeartbeatKey = NULL;
            g_FtHeartbeatLeaked = TRUE;
            return;
        }
        FtBreadcrumbRamUpdate(49, "HbStop:Done", 0, waitStatus, NULL, 0);
    }
    if (g_FtHeartbeatKey != NULL) { WdfRegistryClose(g_FtHeartbeatKey); g_FtHeartbeatKey = NULL; }  // thread gone
    if (fxDevice != NULL) WdfObjectDereference(fxDevice);
}

#else  // !FT_DIAG

// 1.0.11.0 release: one-time init telemetry; see breadcrumbs.h.
VOID FtTelemetryPublishInit(IN WDFDEVICE FxDevice, IN USHORT ChipId,
                            IN BOOLEAN HaveFw, IN UCHAR FwVersion)
{
    WDFKEY key;
    DECLARE_CONST_UNICODE_STRING(chipName, L"FtChipId");
    DECLARE_CONST_UNICODE_STRING(fwName, L"FtFwVersion");
    DECLARE_CONST_UNICODE_STRING(verName, L"FtDriverVersion");
    DECLARE_CONST_UNICODE_STRING(verValue, FT_DRIVER_VERSION_W);

    PAGED_CODE();
    if (!NT_SUCCESS(WdfDeviceOpenRegistryKey(FxDevice, PLUGPLAY_REGKEY_DEVICE, KEY_SET_VALUE,
                                            WDF_NO_OBJECT_ATTRIBUTES, &key)))
        return;
    (VOID)WdfRegistryAssignULong(key, &chipName, ChipId);
    if (HaveFw)
        (VOID)WdfRegistryAssignULong(key, &fwName, FwVersion);
    (VOID)WdfRegistryAssignUnicodeString(key, &verName, &verValue);
    WdfRegistryClose(key);
}

#endif  // FT_DIAG
