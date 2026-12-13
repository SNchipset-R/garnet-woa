/*
 * garnetminipep - KMDF 1.15 ARM64 diagnostic stub.
 *
 * Publishes {55BECA03-...} and answers IRP_MN_QUERY_INTERFACE for
 * {A0E1DD36-...} with the recovered 0x28-byte v1 interface. The custom
 * callback is a no-op returning STATUS_SUCCESS. Breadcrumbs are counters in
 * nonpaged memory flushed to the device hardware registry key by a WDF work
 * item (PASSIVE_LEVEL); no MMIO or other hardware access exists.
 *
 * This is an independent implementation from the protocol facts in
 * docs/informes/{BSRC_PROVIDER_PROTOCOL,MINIPEP_DESIGN}.md, not a copy of
 * qcfakepep (that tree has no license grant and contains SM8250 MMIO code).
 *
 * v1 adds a DPM-only PoFx PEP plugin in the same binary. No MMIO, no clock,
 * rail, GPIO or ICB access: resources were enabled by UEFI. A perf-state
 * request is reported successful only for the UEFI-configured 14.7456 MHz
 * state; other rates are failed explicitly instead of being faked.
 */

#include <initguid.h>
#include "minipep.h"

/* Nonpaged diagnostic state. Counters are interlocked; snapshot is lock-guarded. */
static volatile LONG g_AddDeviceCount;
static volatile LONG g_IfCreateStatus;
static volatile LONG g_QiAddStatus;
static volatile LONG g_QiCount;
static volatile LONG g_CbCount;
static volatile LONG g_SnapshotLock;
static UCHAR g_CbInput[MINIPEP_SNAPSHOT_BYTES];
static volatile LONG g_CbInputLen;
static WDFWORKITEM g_FlushWorkItem;

/* v1 PEP state is defined below; declare it here for the PASSIVE-level flush. */
static volatile LONG g_PepRegisterStatus;
static PVOID volatile g_PepPluginSeen;
static volatile LONG g_PepLastIdLock;
static WCHAR g_PepLastId[128];
static volatile LONG g_PepCurrentState;
static volatile LONG g_PepRegCount, g_PepPerfQueries, g_PepPowerReq, g_PepDStateReq;
static volatile LONG g_PepLastNotif, g_PepUnhandledMask;
static volatile LONG g_PepNotifCount[0x29];  /* per-notification-type counts */
static volatile PUCHAR g_GccS5;               /* v0.2.6 SE5 RCG, defined below */
static volatile LONG g_GccInit[6];
static volatile LONG g_GccLastIdx, g_GccLastStatus, g_GccSets;
#define PEP_TRACE_CAPACITY 256
typedef struct _PEP_TRACE_ENTRY {
    ULONG Sequence, Notification, Device, Component, Irql, Handled;
    GUID Control;
    ULONG InputSize, OutputSize, Returned, Status;
    UCHAR Input[16], Output[16];
} PEP_TRACE_ENTRY;
static KSPIN_LOCK g_TraceLock;
static PEP_TRACE_ENTRY g_Trace[PEP_TRACE_CAPACITY], g_TraceSnapshot[PEP_TRACE_CAPACITY];
static ULONG g_TraceCount, g_TraceDropped;
static volatile LONG g_TraceFlushLock;
static VOID MinipepFlush(_In_ WDFWORKITEM WorkItem);

static VOID
MinipepRef(_In_ PVOID Context)
{
    UNREFERENCED_PARAMETER(Context);
}

static VOID
MinipepDeref(_In_ PVOID Context)
{
    UNREFERENCED_PARAMETER(Context);
}

static NTSTATUS
MinipepSubmit(_In_ PVOID Input)
{
    LONG seq = InterlockedIncrement(&g_CbCount);

    UNREFERENCED_PARAMETER(seq);

    /* The caller owns Input and frees it on return: never retain it.
     * Only sample at PASSIVE_LEVEL to avoid a paged-in fault at DISPATCH. */
    if (KeGetCurrentIrql() == PASSIVE_LEVEL && Input != NULL &&
        InterlockedCompareExchange(&g_SnapshotLock, 1, 0) == 0) {
        __try {
            RtlCopyMemory(g_CbInput, Input, MINIPEP_SNAPSHOT_BYTES);
            g_CbInputLen = MINIPEP_SNAPSHOT_BYTES;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            RtlZeroMemory(g_CbInput, MINIPEP_SNAPSHOT_BYTES);
            g_CbInputLen = 0;
        }
        InterlockedExchange(&g_SnapshotLock, 0);
    }

    if (g_FlushWorkItem != NULL) {
        WdfWorkItemEnqueue(g_FlushWorkItem);
    }
    return STATUS_SUCCESS;
}

static const MINIPEP_INTERFACE_V1 g_ExposedInterface = {
    sizeof(MINIPEP_INTERFACE_V1),
    1,
    NULL,
    MinipepRef,
    MinipepDeref,
    MinipepSubmit
};

static NTSTATUS
MinipepQueryInterface(
    _In_ WDFDEVICE Device,
    _In_ LPGUID InterfaceType,
    _Inout_ PINTERFACE ExposedInterface,
    _Inout_opt_ PVOID ExposedInterfaceSpecificData
    )
{
    UNREFERENCED_PARAMETER(Device);
    UNREFERENCED_PARAMETER(InterfaceType);
    UNREFERENCED_PARAMETER(ExposedInterface);
    UNREFERENCED_PARAMETER(ExposedInterfaceSpecificData);

    /* WDF already copied the 0x28 template before calling us. */
    InterlockedIncrement(&g_QiCount);
    if (g_FlushWorkItem != NULL) {
        WdfWorkItemEnqueue(g_FlushWorkItem);
    }
    return STATUS_SUCCESS;
}

NTSTATUS
MinipepEvtDeviceAdd(
    _In_ WDFDRIVER Driver,
    _Inout_ PWDFDEVICE_INIT DeviceInit
    )
{
    WDFDEVICE device = NULL;
    WDF_WORKITEM_CONFIG workItemConfig;
    WDF_OBJECT_ATTRIBUTES attributes;
    WDF_QUERY_INTERFACE_CONFIG qiConfig;
    WDFWORKITEM workItem = NULL;
    NTSTATUS status;

    UNREFERENCED_PARAMETER(Driver);

    InterlockedIncrement(&g_AddDeviceCount);

    status = WdfDeviceCreate(&DeviceInit, WDF_NO_OBJECT_ATTRIBUTES, &device);
    if (!NT_SUCCESS(status)) {
        InterlockedExchange(&g_IfCreateStatus, status);
        return status;
    }

    WDF_WORKITEM_CONFIG_INIT(&workItemConfig, MinipepFlush);
    WDF_OBJECT_ATTRIBUTES_INIT(&attributes);
    attributes.ParentObject = device;
    status = WdfWorkItemCreate(&workItemConfig, &attributes, &workItem);
    if (!NT_SUCCESS(status)) {
        InterlockedExchange(&g_IfCreateStatus, status);
        return status;
    }
    g_FlushWorkItem = workItem;

    status = WdfDeviceCreateDeviceInterface(device, &GUID_MINIPEP_DEVIF, NULL);
    InterlockedExchange(&g_IfCreateStatus, status);

    WDF_QUERY_INTERFACE_CONFIG_INIT(&qiConfig,
                                    (PINTERFACE)&g_ExposedInterface,
                                    &GUID_MINIPEP_QUERY,
                                    MinipepQueryInterface);
    status = WdfDeviceAddQueryInterface(device, &qiConfig);
    InterlockedExchange(&g_QiAddStatus, status);

    WdfWorkItemEnqueue(workItem);
    return STATUS_SUCCESS;
}

static VOID
MinipepWriteULong(
    _In_ WDFKEY Key,
    _In_ PCWSTR Name,
    _In_ ULONG Value
    )
{
    DECLARE_UNICODE_STRING_SIZE(valueName, 64);

    RtlInitUnicodeString(&valueName, Name);
    (VOID)WdfRegistryAssignULong(Key, &valueName, Value);
}

static VOID
MinipepFlush(_In_ WDFWORKITEM WorkItem)
{
    WDFDEVICE device = (WDFDEVICE)WdfWorkItemGetParentObject(WorkItem);
    WDFKEY key = NULL;
    HANDLE keyHandle;
    UNICODE_STRING snapName, lenName, valueName;
    UCHAR snapshot[MINIPEP_SNAPSHOT_BYTES];
    LONG len;
    NTSTATUS status;

    if (device == NULL) {
        return;
    }
    status = WdfDeviceOpenRegistryKey(device, PLUGPLAY_REGKEY_DEVICE,
                                      KEY_SET_VALUE, WDF_NO_OBJECT_ATTRIBUTES,
                                      &key);
    if (!NT_SUCCESS(status)) {
        return;
    }

    MinipepWriteULong(key, L"MinipepAddDevice",
                      (ULONG)InterlockedCompareExchange(&g_AddDeviceCount, 0, 0));
    MinipepWriteULong(key, L"MinipepIfStatus",
                      (ULONG)InterlockedCompareExchange(&g_IfCreateStatus, 0, 0));
    MinipepWriteULong(key, L"MinipepQiStatus",
                      (ULONG)InterlockedCompareExchange(&g_QiAddStatus, 0, 0));
    MinipepWriteULong(key, L"MinipepQiCount",
                      (ULONG)InterlockedCompareExchange(&g_QiCount, 0, 0));
    MinipepWriteULong(key, L"MinipepCbCount",
                      (ULONG)InterlockedCompareExchange(&g_CbCount, 0, 0));

    /* v1 PEP breadcrumbs. Written by this PASSIVE_LEVEL work item only. */
    MinipepWriteULong(key, L"PepRegisterStatus",
                      (ULONG)InterlockedCompareExchange(&g_PepRegisterStatus, 0, 0));
    MinipepWriteULong(key, L"PepPluginSeen",
                      (ULONG)(ULONG_PTR)InterlockedCompareExchangePointer(
                          &g_PepPluginSeen, NULL, NULL));
    MinipepWriteULong(key, L"PepRegCount",
                      (ULONG)InterlockedCompareExchange(&g_PepRegCount, 0, 0));
    MinipepWriteULong(key, L"PepPerfQueries",
                      (ULONG)InterlockedCompareExchange(&g_PepPerfQueries, 0, 0));
    MinipepWriteULong(key, L"PepPowerReq",
                      (ULONG)InterlockedCompareExchange(&g_PepPowerReq, 0, 0));
    MinipepWriteULong(key, L"PepDStateReq",
                      (ULONG)InterlockedCompareExchange(&g_PepDStateReq, 0, 0));
    MinipepWriteULong(key, L"PepLastNotif",
                      (ULONG)InterlockedCompareExchange(&g_PepLastNotif, 0, 0));
    MinipepWriteULong(key, L"PepUnhandledMask",
                      (ULONG)InterlockedCompareExchange(&g_PepUnhandledMask, 0, 0));
    MinipepWriteULong(key, L"PepCurrentState",
                      (ULONG)InterlockedCompareExchange(&g_PepCurrentState, 0, 0));
    {
        ULONG i;
        static const PCWSTR n[6] = { L"GccS5Cmd0", L"GccS5Cfg0", L"GccS5M0",
                                     L"GccS5N0", L"GccS5D0", L"GccS5Dfsr0" };
        for (i = 0; i < 6; i++) MinipepWriteULong(key, n[i], (ULONG)g_GccInit[i]);
        MinipepWriteULong(key, L"GccS5Mapped", g_GccS5 != NULL);
        MinipepWriteULong(key, L"GccS5LastIdx", (ULONG)g_GccLastIdx);
        MinipepWriteULong(key, L"GccS5LastStatus", (ULONG)g_GccLastStatus);
        MinipepWriteULong(key, L"GccS5Sets", (ULONG)g_GccSets);
    }

    {
        ULONG notifCounts[ARRAYSIZE(g_PepNotifCount)];
        ULONG i;

        for (i = 0; i < ARRAYSIZE(notifCounts); i++) {
            notifCounts[i] = (ULONG)InterlockedCompareExchange(&g_PepNotifCount[i], 0, 0);
        }
        keyHandle = WdfRegistryWdmGetHandle(key);
        RtlInitUnicodeString(&snapName, L"PepNotifCounts");
        (VOID)ZwSetValueKey(keyHandle, &snapName, 0, REG_BINARY,
                            notifCounts, sizeof(notifCounts));
    }

    if (InterlockedCompareExchange(&g_TraceFlushLock, 1, 0) == 0) {
        KIRQL oldIrql;
        ULONG count, dropped;
        KeAcquireSpinLock(&g_TraceLock, &oldIrql);
        count = g_TraceCount;
        dropped = g_TraceDropped;
        RtlCopyMemory(g_TraceSnapshot, g_Trace, count * sizeof(PEP_TRACE_ENTRY));
        KeReleaseSpinLock(&g_TraceLock, oldIrql);
        keyHandle = WdfRegistryWdmGetHandle(key);
        RtlInitUnicodeString(&snapName, L"PepTraceV1");
        (VOID)ZwSetValueKey(keyHandle, &snapName, 0, REG_BINARY,
                            g_TraceSnapshot, count * sizeof(PEP_TRACE_ENTRY));
        MinipepWriteULong(key, L"PepTraceCount", count);
        MinipepWriteULong(key, L"PepTraceDropped", dropped);
        MinipepWriteULong(key, L"PepTraceEntrySize", sizeof(PEP_TRACE_ENTRY));
        InterlockedExchange(&g_TraceFlushLock, 0);
    }

    if (InterlockedCompareExchange(&g_PepLastIdLock, 1, 0) == 0) {
        UNICODE_STRING id;

        RtlInitUnicodeString(&id, g_PepLastId);
        RtlInitUnicodeString(&valueName, L"PepIdMatchSeen");
        (VOID)WdfRegistryAssignUnicodeString(key, &valueName, &id);
        InterlockedExchange(&g_PepLastIdLock, 0);
    }

    if (InterlockedCompareExchange(&g_SnapshotLock, 1, 0) == 0) {
        RtlCopyMemory(snapshot, g_CbInput, sizeof(snapshot));
        len = g_CbInputLen;
        InterlockedExchange(&g_SnapshotLock, 0);

        keyHandle = WdfRegistryWdmGetHandle(key);
        RtlInitUnicodeString(&snapName, L"MinipepCbInput64");
        RtlInitUnicodeString(&lenName, L"MinipepCbInputLen");
        (VOID)ZwSetValueKey(keyHandle, &snapName, 0, REG_BINARY,
                            snapshot, sizeof(snapshot));
        MinipepWriteULong(key, L"MinipepCbInputLen", (ULONG)len);
    }

    WdfRegistryClose(key);
}

/* ------------------------------------------------------------------ *
 * v1: DPM-only PoFx PEP plugin
 * ------------------------------------------------------------------ */

/* PEP_DPM_DEVICE_ID_MATCH is NOT a public WDK DPM notification: MS uses
 * PEP_DEVICE_ID_MATCH as a device-table match mode, and real ID-based
 * ownership is decided through DeviceAccepted in PREPARE/REGISTER_DEVICE.
 * A private sentinel is handled defensively; it is not an MS-defined ID.
 * 0x07 is PEP_DPM_COMPONENT_ACTIVE, deprecated in pep_x.h but absent in
 * pepfx.h; it is recognized here without work. */
#define PEP_DPM_DEVICE_ID_MATCH        0xFF
#define MINIPEP_DPM_COMPONENT_ACTIVE   0x07
#define MINIPEP_PEP_MAX_DEVICES        8
#define MINIPEP_PEP_ID_CHARS           128
#define MINIPEP_PEP_STATE_COUNT        1

/* v1.2: single real state. UEFI ClockDxe set gcc_qupv3_wrap1_s3_clk to 19.2 MHz
 * (G27 "got=19200000"); qcspi8380 maps any target speed to a perf index and
 * derives its divider from this rate, then verifies current == requested. */
static const ULONGLONG g_PepFreqHz[MINIPEP_PEP_STATE_COUNT] = {
    19200000ULL
};
/* PoFx passes the ACPI namespace path (observed: "\_SB.SP12"), not the PnP ID. */
static const WCHAR g_PepTargetId[] = L"_SB.SP12";
static const WCHAR g_PepUartId[] = L"_SB.UAR9";
static const WCHAR g_PepBtId[] = L"_SB.BTH0";
static const GUID g_PepUartControl =
    {0x3404daac, 0x8e2c, 0x41e4, {0x84, 0x58, 0x31, 0x58, 0xe5, 0xad, 0x44, 0x2b}};
static const WCHAR g_PepSetName[] = L"SPI clock";

/* v0.2.6: real SE5 (gcc_qupv3_wrap1_s5_clk_src) rate switch for qcuart perf
 * indexes. RCG at GCC 0x128618 (MiCode gcc-parrot.c cmd_rcgr 0x28618, mnd 16,
 * hid 5); entries from ftbl_gcc_qupv3_wrap0_s5_clk_src, src GPLL0_OUT_EVEN
 * (sel 6), pre_div field 1 (h=1). Index -> MHz from qcuart7180 table:
 * 2:7.3728 3:14.7456 4:29.4912 5:32 6:48 7:64 8:80 9:96 10:102.4 11:112
 * 12:117.9648; 13 (128 MHz) has no GCC entry and is rejected. */
#define GCC_S5_RCG_PA   0x128618ULL
#define GCC_S5_DFSR_OFF 0x14
typedef struct { USHORT M, N; } GCC_MN;
static const GCC_MN g_S5Mn[14] = {
    {0, 0}, {0, 0}, {384, 15625}, {768, 15625}, {1536, 15625}, {8, 75},
    {4, 25}, {16, 75}, {4, 15}, {8, 25}, {128, 375}, {28, 75},
    {6144, 15625}, {0, 0}
};
static volatile PUCHAR g_GccS5;               /* mapped CMD_RCGR, 0x20 bytes */
static volatile LONG g_GccInit[6];            /* CMD CFG M N D DFSR at map */
static volatile LONG g_GccLastIdx = -1, g_GccLastStatus = -1, g_GccSets;

/* Status: 0 ok/no-op, 1 not mapped, 2 DFS on, 3 init not 7.3728, 4 bad idx,
 * 5 update timeout. */
static LONG
GccS5Set(_In_ ULONG Index)
{
    ULONG m, n, d, cfg, i;
    PUCHAR b = g_GccS5;

    if (b == NULL) return 1;
    if (READ_REGISTER_ULONG((PULONG)(b + GCC_S5_DFSR_OFF)) & 1) return 2;
    if (Index < 2 || Index >= ARRAYSIZE(g_S5Mn) || g_S5Mn[Index].N == 0) return 4;
    m = g_S5Mn[Index].M;
    n = g_S5Mn[Index].N;
    d = n;                                    /* clamp(n, m, 2*(n-m)) */
    if (d < m) d = m;
    if (d > 2 * (n - m)) d = 2 * (n - m);
    WRITE_REGISTER_ULONG((PULONG)(b + 0x8), (READ_REGISTER_ULONG((PULONG)(b + 0x8)) & ~0xFFFFu) | m);
    WRITE_REGISTER_ULONG((PULONG)(b + 0xC), (READ_REGISTER_ULONG((PULONG)(b + 0xC)) & ~0xFFFFu) | (~(n - m) & 0xFFFF));
    WRITE_REGISTER_ULONG((PULONG)(b + 0x10), (READ_REGISTER_ULONG((PULONG)(b + 0x10)) & ~0xFFFFu) | (~d & 0xFFFF));
    cfg = READ_REGISTER_ULONG((PULONG)(b + 0x4));
    cfg &= ~(0x1Fu | 0x700u | 0x3000u | (1u << 20));
    cfg |= 1u | (6u << 8) | (2u << 12);
    WRITE_REGISTER_ULONG((PULONG)(b + 0x4), cfg);
    WRITE_REGISTER_ULONG((PULONG)b, READ_REGISTER_ULONG((PULONG)b) | 1u);
    for (i = 0; i < 500; i++) {
        if ((READ_REGISTER_ULONG((PULONG)b) & 1u) == 0) return 0;
        KeStallExecutionProcessor(1);
    }
    return 5;
}

static VOID
GccS5Map(VOID)
{
    PHYSICAL_ADDRESS pa;
    PUCHAR b;
    ULONG i;

    pa.QuadPart = GCC_S5_RCG_PA;
    b = (PUCHAR)MmMapIoSpaceEx(pa, 0x20, PAGE_READWRITE | PAGE_NOCACHE);
    if (b == NULL) return;
    for (i = 0; i < 5; i++) g_GccInit[i] = (LONG)READ_REGISTER_ULONG((PULONG)(b + 4 * i));
    g_GccInit[5] = (LONG)READ_REGISTER_ULONG((PULONG)(b + GCC_S5_DFSR_OFF));
    /* Only take ownership if UEFI left the known 7.3728 MHz MND config. */
    if ((g_GccInit[2] & 0xFFFF) == 384 && (g_GccInit[3] & 0xFFFF) == (~(15625 - 384) & 0xFFFF) &&
        ((g_GccInit[1] >> 8) & 7) == 6 && (g_GccInit[5] & 1) == 0) {
        g_GccS5 = b;
    } else {
        InterlockedExchange(&g_GccLastStatus, 3);
        MmUnmapIoSpace(b, 0x20);
    }
}

typedef struct _MINIPEP_PEP_DEVICE {
    volatile LONG InUse;
    POHANDLE KernelHandle;
    ULONG ComponentCount;
    BOOLEAN IsUart;
    BOOLEAN IsBt;
    WCHAR Id[64];
} MINIPEP_PEP_DEVICE, *PMINIPEP_PEP_DEVICE;

static MINIPEP_PEP_DEVICE g_PepDevices[MINIPEP_PEP_MAX_DEVICES];
static volatile LONG g_PepRegisterStatus;
static PVOID volatile g_PepPluginSeen;
static volatile LONG g_PepLastIdLock;
static WCHAR g_PepLastId[MINIPEP_PEP_ID_CHARS];
static volatile LONG g_PepCurrentState = 0;  /* index into g_PepFreqHz */
static volatile LONG g_PepRegCount;
static volatile LONG g_PepPerfQueries;
static volatile LONG g_PepPowerReq;
static volatile LONG g_PepDStateReq;
static volatile LONG g_PepLastNotif;
static volatile LONG g_PepUnhandledMask;
static volatile LONG g_PepNotifCount[0x29];

static VOID
PepNote(
    _In_ ULONG Notification,
    _In_ BOOLEAN Handled
    )
{
    if (Notification < ARRAYSIZE(g_PepNotifCount)) {
        InterlockedIncrement(&g_PepNotifCount[Notification]);
    }
    InterlockedExchange(&g_PepLastNotif, (LONG)Notification);
    if (!Handled) {
        InterlockedOr(&g_PepUnhandledMask, (LONG)(1u << (Notification & 0x1F)));
    }
    if (g_FlushWorkItem != NULL) {
        WdfWorkItemEnqueue(g_FlushWorkItem);
    }
}

static BOOLEAN
PepIdCopyAndMatch(
    _In_opt_ PCUNICODE_STRING Id
    )
{
    USHORT i, j, n, targetLen = (USHORT)(sizeof(g_PepTargetId) / sizeof(WCHAR) - 1);
    BOOLEAN match = FALSE;
    USHORT copyLen;

    if (Id == NULL || Id->Buffer == NULL) {
        return FALSE;
    }
    n = (USHORT)(Id->Length / sizeof(WCHAR));
    for (i = 0; (ULONG)i + targetLen <= n; i++) {
        for (j = 0; j < targetLen; j++) {
            if (RtlUpcaseUnicodeChar(Id->Buffer[i + j]) != g_PepTargetId[j]) {
                break;
            }
        }
        if (j == targetLen) {
            match = TRUE;
            break;
        }
        for (j = 0; j < targetLen; j++) {
            if (RtlUpcaseUnicodeChar(Id->Buffer[i + j]) != g_PepBtId[j]) {
                break;
            }
        }
        if (j == targetLen) {
            match = TRUE;
            break;
        }
        for (j = 0; j < targetLen; j++) {
            if (RtlUpcaseUnicodeChar(Id->Buffer[i + j]) != g_PepUartId[j]) {
                break;
            }
        }
        if (j == targetLen) {
            match = TRUE;
            break;
        }
    }

    /* Registry breadcrumb: last device ID seen by an ID-bearing notification.
     * Only called at PASSIVE_LEVEL; no allocation and no hardware access. */
    copyLen = n;
    if (copyLen >= MINIPEP_PEP_ID_CHARS) {
        copyLen = MINIPEP_PEP_ID_CHARS - 1;
    }
    if (InterlockedCompareExchange(&g_PepLastIdLock, 1, 0) == 0) {
        for (i = 0; i < copyLen; i++) {
            g_PepLastId[i] = Id->Buffer[i];
        }
        g_PepLastId[copyLen] = 0;
        InterlockedExchange(&g_PepLastIdLock, 0);
    }
    return match;
}

static PMINIPEP_PEP_DEVICE
PepFindDevice(
    _In_ PEPHANDLE Handle
    )
{
    ULONG i;

    if (Handle == NULL) {
        return NULL;
    }
    for (i = 0; i < MINIPEP_PEP_MAX_DEVICES; i++) {
        if (InterlockedCompareExchange(&g_PepDevices[i].InUse, 0, 0) != 0 &&
            Handle == (PEPHANDLE)&g_PepDevices[i]) {
            return &g_PepDevices[i];
        }
    }
    return NULL;
}

/* Device codes: 0 unknown/system, 1 SP12, 2 UAR9, 3 BTH0.
 * The bounded log retains earliest events; dropped count exposes overflow. */
static VOID
PepTrace(_In_ ULONG Notification, _In_ PVOID Data, _In_ BOOLEAN Handled)
{
    PEP_TRACE_ENTRY e;
    PMINIPEP_PEP_DEVICE dev = NULL;
    PEPHANDLE handle = NULL;
    KIRQL oldIrql;
    ULONG component = MAXULONG;
    RtlZeroMemory(&e, sizeof(e));
    e.Notification = Notification;
    e.Irql = KeGetCurrentIrql();
    e.Handled = Handled;
    if (Data != NULL) {
        switch (Notification) {
        case PEP_DPM_PREPARE_DEVICE:
        case PEP_DPM_ABANDON_DEVICE:
        case PEP_DPM_REGISTER_DEVICE:
        case PEP_DPM_DEVICE_ID_MATCH: {
            PCUNICODE_STRING id = ((PPEP_PREPARE_DEVICE)Data)->DeviceId;
            UNICODE_STRING target;
            if (e.Irql == PASSIVE_LEVEL && id != NULL && id->Buffer != NULL) {
                RtlInitUnicodeString(&target, L"\\_SB.SP12");
                if (RtlEqualUnicodeString(id, &target, TRUE)) e.Device = 1;
                RtlInitUnicodeString(&target, L"\\_SB.UAR9");
                if (RtlEqualUnicodeString(id, &target, TRUE)) e.Device = 2;
                RtlInitUnicodeString(&target, L"\\_SB.BTH0");
                if (RtlEqualUnicodeString(id, &target, TRUE)) e.Device = 3;
            }
            break;
        }
        case PEP_DPM_UNREGISTER_DEVICE:
        case PEP_DPM_DEVICE_POWER_STATE:
        case PEP_DPM_POWER_CONTROL_REQUEST:
        case PEP_DPM_POWER_CONTROL_COMPLETE:
        case PEP_DPM_DEVICE_STARTED:
        case PEP_DPM_REGISTER_DEBUGGER:
        case PEP_DPM_DEVICE_IDLE_CONSTRAINTS:
        case PEP_DPM_QUERY_DEBUGGER_TRANSITION_REQUIREMENTS:
            handle = *(PEPHANDLE *)Data;
            break;
        case MINIPEP_DPM_COMPONENT_ACTIVE:
        case PEP_DPM_NOTIFY_COMPONENT_IDLE_STATE:
        case PEP_DPM_COMPONENT_IDLE_CONSTRAINTS:
        case PEP_DPM_REGISTER_COMPONENT_PERF_STATES:
        case PEP_DPM_QUERY_COMPONENT_PERF_CAPABILTIES:
        case PEP_DPM_QUERY_COMPONENT_PERF_SET:
        case PEP_DPM_QUERY_COMPONENT_PERF_SET_NAME:
        case PEP_DPM_QUERY_COMPONENT_PERF_STATES:
        case PEP_DPM_REQUEST_COMPONENT_PERF_STATE:
        case PEP_DPM_QUERY_CURRENT_COMPONENT_PERF_STATE:
            handle = *(PEPHANDLE *)Data;
            component = ((PPEP_NOTIFY_COMPONENT_IDLE_STATE)Data)->Component;
            break;
        default:
            break;
        }
        dev = PepFindDevice(handle);
        if (dev != NULL) {
            e.Device = dev->IsUart ? 2 : (dev->IsBt ? 3 : 1);
        }
        if (Notification == PEP_DPM_POWER_CONTROL_REQUEST) {
            PPEP_POWER_CONTROL_REQUEST p = (PPEP_POWER_CONTROL_REQUEST)Data;
            e.InputSize = (ULONG)min(p->InBufferSize, MAXULONG);
            e.OutputSize = (ULONG)min(p->OutBufferSize, MAXULONG);
            e.Returned = (ULONG)min(p->BytesReturned, MAXULONG);
            e.Status = (ULONG)p->Status;
            /* Caller buffers are sampled only at PASSIVE_LEVEL. */
            if (e.Irql == PASSIVE_LEVEL) {
                __try {
                    if (p->PowerControlCode != NULL) e.Control = *p->PowerControlCode;
                    if (p->InBuffer != NULL)
                        RtlCopyMemory(e.Input, p->InBuffer, min(p->InBufferSize, sizeof(e.Input)));
                    if (p->OutBuffer != NULL && p->BytesReturned != 0)
                        RtlCopyMemory(e.Output, p->OutBuffer, min(p->BytesReturned, sizeof(e.Output)));
                } __except (EXCEPTION_EXECUTE_HANDLER) { }
            }
        }
    }
    e.Component = component;
    if (e.Device == 0 && Notification != PEP_DPM_POWER_CONTROL_REQUEST) return;
    KeAcquireSpinLock(&g_TraceLock, &oldIrql);
    if (g_TraceCount < PEP_TRACE_CAPACITY) {
        e.Sequence = g_TraceCount;
        g_Trace[g_TraceCount++] = e;
    } else {
        g_TraceDropped++;
    }
    KeReleaseSpinLock(&g_TraceLock, oldIrql);
}

static BOOLEAN
PepDpmNotify(
    _In_ ULONG Notification,
    _In_ PVOID Data
    )
{
    PMINIPEP_PEP_DEVICE dev;
    BOOLEAN handled = TRUE;

    if (Data == NULL) {
        PepNote(Notification, FALSE);
        return FALSE;
    }

    switch (Notification) {
    case PEP_DPM_PREPARE_DEVICE: {
        PPEP_PREPARE_DEVICE d = (PPEP_PREPARE_DEVICE)Data;
        BOOLEAN match = FALSE;

        if (KeGetCurrentIrql() == PASSIVE_LEVEL) {
            match = PepIdCopyAndMatch(d->DeviceId);
        }
        d->DeviceAccepted = (BOOLEAN)match;
        break;
    }

    case PEP_DPM_ABANDON_DEVICE: {
        PPEP_ABANDON_DEVICE d = (PPEP_ABANDON_DEVICE)Data;
        BOOLEAN match = FALSE;

        if (KeGetCurrentIrql() == PASSIVE_LEVEL) {
            match = PepIdCopyAndMatch(d->DeviceId);
        }
        d->DeviceAccepted = (BOOLEAN)match;
        break;
    }

    case PEP_DPM_REGISTER_DEVICE: {
        PPEP_REGISTER_DEVICE d = (PPEP_REGISTER_DEVICE)Data;
        BOOLEAN match = FALSE;
        ULONG i;

        d->DeviceAccepted = PepDeviceNotAccepted;
        if (KeGetCurrentIrql() == PASSIVE_LEVEL) {
            match = PepIdCopyAndMatch(d->DeviceId);
        }
        if (match) {
            for (i = 0; i < MINIPEP_PEP_MAX_DEVICES; i++) {
                if (InterlockedCompareExchange(&g_PepDevices[i].InUse, 1, 0) == 0) {
                    USHORT n = (USHORT)(d->DeviceId->Length / sizeof(WCHAR));

                    if (n >= 64) {
                        n = 63;
                    }
                    RtlCopyMemory(g_PepDevices[i].Id, d->DeviceId->Buffer,
                                  n * sizeof(WCHAR));
                    g_PepDevices[i].Id[n] = 0;
                    {
                        UNICODE_STRING id, uart;
                        RtlInitUnicodeString(&id, g_PepDevices[i].Id);
                        RtlInitUnicodeString(&uart, L"\\_SB.UAR9");
                        g_PepDevices[i].IsUart = RtlEqualUnicodeString(&id, &uart, TRUE);
                        RtlInitUnicodeString(&uart, L"\\_SB.BTH0");
                        g_PepDevices[i].IsBt = RtlEqualUnicodeString(&id, &uart, TRUE);
                    }
                    g_PepDevices[i].KernelHandle = d->KernelHandle;
                    g_PepDevices[i].ComponentCount =
                        (d->Register != NULL) ? d->Register->ComponentCount : 0;
                    d->DeviceHandle = (PEPHANDLE)&g_PepDevices[i];
                    d->DeviceAccepted = PepDeviceAccepted;
                    InterlockedIncrement(&g_PepRegCount);
                    break;
                }
            }
        }
        break;
    }

    case PEP_DPM_UNREGISTER_DEVICE: {
        PPEP_UNREGISTER_DEVICE d = (PPEP_UNREGISTER_DEVICE)Data;

        PepTrace(Notification, Data, TRUE);
        for (;;) {
            ULONG i;

            dev = PepFindDevice(d->DeviceHandle);
            if (dev == NULL) {
                break;
            }
            i = (ULONG)(dev - g_PepDevices);
            if (InterlockedCompareExchange(&g_PepDevices[i].InUse, 0, 1) == 1) {
                g_PepDevices[i].KernelHandle = NULL;
                g_PepDevices[i].ComponentCount = 0;
            }
            break;
        }
        break;
    }

    case PEP_DPM_DEVICE_POWER_STATE: {
        PPEP_DEVICE_POWER_STATE d = (PPEP_DEVICE_POWER_STATE)Data;

        /* All fields are input-only per MS docs: do not write Complete. */
        UNREFERENCED_PARAMETER(d);
        InterlockedIncrement(&g_PepDStateReq);
        break;
    }

    case PEP_DPM_WORK: {
        PPEP_WORK d = (PPEP_WORK)Data;

        /* We never call RequestWorker; acknowledge with no work. */
        d->WorkInformation = NULL;
        d->NeedWork = FALSE;
        break;
    }

    case PEP_DPM_POWER_CONTROL_REQUEST: {
        PPEP_POWER_CONTROL_REQUEST d = (PPEP_POWER_CONTROL_REQUEST)Data;

        InterlockedIncrement(&g_PepPowerReq);
        d->BytesReturned = 0;
        d->Status = STATUS_NOT_SUPPORTED;  /* no custom control codes implemented */
        dev = PepFindDevice(d->DeviceHandle);
        if (dev != NULL && dev->IsUart && d->PowerControlCode != NULL &&
            RtlCompareMemory(d->PowerControlCode, &g_PepUartControl, sizeof(GUID)) == sizeof(GUID) &&
            d->InBuffer != NULL && d->InBufferSize == 8 &&
            d->OutBuffer != NULL && d->OutBufferSize >= 12) {
            ULONG input[2], output[3];
            RtlCopyMemory(input, d->InBuffer, sizeof(input));
            LONG gs = 0;
            if (input[0] == 0 && input[1] >= 2 && input[1] < 14) {
                /* Index 2 is also the UEFI rate: a failed map leaves it valid. */
                gs = GccS5Set(input[1]);
                if (input[1] == 2 && gs == 1) gs = 0;
                InterlockedExchange(&g_GccLastIdx, (LONG)input[1]);
                InterlockedExchange(&g_GccLastStatus, gs);
                InterlockedIncrement(&g_GccSets);
            }
            if (input[0] == 0 && input[1] < 14 && gs == 0) {
                output[0] = 3;
                output[1] = 0;
                output[2] = input[1];
                RtlCopyMemory(d->OutBuffer, output, sizeof(output));
                d->BytesReturned = sizeof(output);
                d->Status = STATUS_SUCCESS;
            }
        }
        break;
    }

    case PEP_DPM_POWER_CONTROL_COMPLETE:
    case PEP_DPM_SYSTEM_LATENCY_UPDATE:
    case PEP_DPM_DEVICE_STARTED:
    case PEP_DPM_REGISTER_DEBUGGER:
    case MINIPEP_DPM_COMPONENT_ACTIVE:
    case PEP_DPM_DEVICE_IDLE_CONSTRAINTS:
    case PEP_DPM_COMPONENT_IDLE_CONSTRAINTS:
    case PEP_DPM_QUERY_DEBUGGER_TRANSITION_REQUIREMENTS:
    case PEP_DPM_REGISTER_COMPONENT_PERF_STATES:
        break;  /* recognized, no output and no hardware action */

    case PEP_DPM_NOTIFY_COMPONENT_IDLE_STATE: {
        PPEP_NOTIFY_COMPONENT_IDLE_STATE d =
            (PPEP_NOTIFY_COMPONENT_IDLE_STATE)Data;

        /* Clocks stay on: synchronous completion is truthful here. */
        dev = PepFindDevice(d->DeviceHandle);
        if (dev != NULL && (dev->IsUart || dev->IsBt) && d->IdleState != 0) {
            handled = FALSE;
        } else {
            d->Completed = TRUE;
        }
        break;
    }

    case PEP_DPM_QUERY_COMPONENT_PERF_CAPABILTIES: {
        PPEP_QUERY_COMPONENT_PERF_CAPABILITIES d =
            (PPEP_QUERY_COMPONENT_PERF_CAPABILITIES)Data;

        InterlockedIncrement(&g_PepPerfQueries);
        dev = PepFindDevice(d->DeviceHandle);
        if (dev != NULL) {
            d->SetCount = (dev->IsUart || dev->IsBt) ? 0 : 1;
        }
        break;
    }

    case PEP_DPM_QUERY_COMPONENT_PERF_SET: {
        PPEP_QUERY_COMPONENT_PERF_SET d = (PPEP_QUERY_COMPONENT_PERF_SET)Data;

        InterlockedIncrement(&g_PepPerfQueries);
        dev = PepFindDevice(d->DeviceHandle);
        if (dev != NULL && !dev->IsUart && !dev->IsBt && d->Set == 0) {
            d->Unit = PepPerfStateUnitFrequency;
            d->Type = PepPerfStateTypeDiscrete;
            d->Flags = 0;
            d->Discrete.Count = MINIPEP_PEP_STATE_COUNT;
        }
        break;
    }

    case PEP_DPM_QUERY_COMPONENT_PERF_SET_NAME: {
        PPEP_QUERY_COMPONENT_PERF_SET_NAME d =
            (PPEP_QUERY_COMPONENT_PERF_SET_NAME)Data;
        USHORT need = (USHORT)sizeof(g_PepSetName);

        InterlockedIncrement(&g_PepPerfQueries);
        dev = PepFindDevice(d->DeviceHandle);
        if (dev == NULL || dev->IsUart || dev->IsBt || d->Set != 0) {
            break;
        }
        if (d->Name == NULL) {
            d->NameSize = need;
        } else if (d->NameSize >= need) {
            RtlCopyMemory(d->Name, g_PepSetName, need);
            d->NameSize = need;
        } else if (d->NameSize >= sizeof(WCHAR)) {
            RtlCopyMemory(d->Name, g_PepSetName, d->NameSize - sizeof(WCHAR));
            d->Name[d->NameSize / sizeof(WCHAR) - 1] = 0;
        }
        break;
    }

    case PEP_DPM_QUERY_COMPONENT_PERF_STATES: {
        PPEP_QUERY_COMPONENT_PERF_STATES d =
            (PPEP_QUERY_COMPONENT_PERF_STATES)Data;
        ULONG i;

        InterlockedIncrement(&g_PepPerfQueries);
        dev = PepFindDevice(d->DeviceHandle);
        if (dev == NULL || dev->IsUart || dev->IsBt || d->Set != 0 || d->States == NULL) {
            break;
        }
        for (i = 0; i < MINIPEP_PEP_STATE_COUNT; i++) {
            d->States[i].Value = g_PepFreqHz[i];
            d->States[i].Context = NULL;
        }
        break;
    }

    case PEP_DPM_REQUEST_COMPONENT_PERF_STATE: {
        PPEP_REQUEST_COMPONENT_PERF_STATE d =
            (PPEP_REQUEST_COMPONENT_PERF_STATE)Data;
        ULONG i, current = (ULONG)InterlockedCompareExchange(&g_PepCurrentState, 0, 0);
        BOOLEAN ok = (d->PerfRequestsCount != 0);

        InterlockedIncrement(&g_PepPerfQueries);
        dev = PepFindDevice(d->DeviceHandle);
        if (dev == NULL || dev->IsUart || dev->IsBt) {
            ok = FALSE;
        }
        d->Completed = TRUE;  /* synchronous: no hardware operation exists */
        for (i = 0; i < d->PerfRequestsCount; i++) {
            if (d->PerfRequests[i].Set != 0 ||
                d->PerfRequests[i].StateIndex >= MINIPEP_PEP_STATE_COUNT ||
                d->PerfRequests[i].StateIndex != current) {
                ok = FALSE;   /* never claim an unrealizable rate */
            }
        }
        d->Succeeded = (BOOLEAN)ok;
        break;
    }

    case PEP_DPM_QUERY_CURRENT_COMPONENT_PERF_STATE: {
        PPEP_QUERY_CURRENT_COMPONENT_PERF_STATE d =
            (PPEP_QUERY_CURRENT_COMPONENT_PERF_STATE)Data;

        InterlockedIncrement(&g_PepPerfQueries);
        dev = PepFindDevice(d->DeviceHandle);
        if (dev != NULL && !dev->IsBt && d->Set == 0) {
            d->StateIndex = (ULONG)InterlockedCompareExchange(&g_PepCurrentState, 0, 0);
        }
        break;
    }

    case PEP_DPM_DEVICE_ID_MATCH: {
        /* Private sentinel, not an MS DPM ID: same shape as PREPARE_DEVICE. */
        PPEP_PREPARE_DEVICE d = (PPEP_PREPARE_DEVICE)Data;

        d->DeviceAccepted = FALSE;
        if (KeGetCurrentIrql() == PASSIVE_LEVEL) {
            d->DeviceAccepted = (BOOLEAN)PepIdCopyAndMatch(d->DeviceId);
        }
        break;
    }

    default:
        handled = FALSE;
        break;
    }

    if (Notification != PEP_DPM_UNREGISTER_DEVICE) PepTrace(Notification, Data, handled);
    PepNote(Notification, handled);
    return handled;
}

static NTSTATUS
MinipepRegisterPlugin(
    VOID
    )
{
    PEP_INFORMATION pepInfo;
    PEP_KERNEL_INFORMATION kernelInfo;
    NTSTATUS status;

    RtlZeroMemory(&pepInfo, sizeof(pepInfo));
    pepInfo.Version = PEP_INFORMATION_VERSION;
    pepInfo.Size = sizeof(pepInfo);
    pepInfo.AcceptDeviceNotification = PepDpmNotify;
    pepInfo.AcceptProcessorNotification = NULL;
    pepInfo.AcceptAcpiNotification = NULL;

    RtlZeroMemory(&kernelInfo, sizeof(kernelInfo));
    kernelInfo.Version = PEP_KERNEL_INFORMATION_V3;
    kernelInfo.Size = sizeof(kernelInfo);

    status = PoFxRegisterPluginEx(&pepInfo, 0, &kernelInfo);
    InterlockedExchange(&g_PepRegisterStatus, status);
    if (NT_SUCCESS(status) && kernelInfo.Plugin != NULL) {
        InterlockedExchangePointer(&g_PepPluginSeen, (PVOID)kernelInfo.Plugin);
    }
    /* No unregister API: this driver stays resident until reboot. */
    return status;
}

NTSTATUS
DriverEntry(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PUNICODE_STRING RegistryPath
    )
{
    WDF_DRIVER_CONFIG config;
    NTSTATUS status;

    KeInitializeSpinLock(&g_TraceLock);
    WDF_DRIVER_CONFIG_INIT(&config, MinipepEvtDeviceAdd);
    status = WdfDriverCreate(DriverObject, RegistryPath, WDF_NO_OBJECT_ATTRIBUTES,
                             &config, WDF_NO_HANDLE);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    /* Demand-start service: user restarts the SPI device after this driver
     * starts, so its PoFx registration occurs after plugin registration. */
    GccS5Map();
    (VOID)MinipepRegisterPlugin();
    return STATUS_SUCCESS;
}
