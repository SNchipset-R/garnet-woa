/*++
 * Adreno710 - Full WDDM Kernel-Mode Driver DDI Table & Entry Point (Route R4)
 * Target: SM7435 Adreno 710 (GEN7_3_0, 0x07010000) on Xiaomi garnet
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 garnet-woa contributors
 --*/
#include "a710_hw.h"

/* -------------------------------------------------------------------------
 * PnP / Lifecycle DDIs
 * ------------------------------------------------------------------------- */

static NTSTATUS APIENTRY
A710AddDevice(_In_ PDEVICE_OBJECT PhysicalDeviceObject, _Outptr_ PVOID* MiniportDeviceContext)
{
    PA710_ADAPTER adapter;

    if (PhysicalDeviceObject == NULL || MiniportDeviceContext == NULL) {
        return STATUS_INVALID_PARAMETER;
    }

    adapter = (PA710_ADAPTER)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(A710_ADAPTER), A710_POOL_TAG);
    if (adapter == NULL) {
        return STATUS_NO_MEMORY;
    }

    RtlZeroMemory(adapter, sizeof(*adapter));
    adapter->PhysicalDeviceObject = PhysicalDeviceObject;
    adapter->CurrentRotation = D3DKMDT_VPPR_IDENTITY;
    *MiniportDeviceContext = adapter;
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
A710RemoveDevice(_In_ PVOID MiniportDeviceContext)
{
    PA710_ADAPTER adapter = (PA710_ADAPTER)MiniportDeviceContext;
    if (adapter != NULL) {
        A710ShutdownHardware(adapter);
        A710DispUnmapFramebuffer(adapter);
        ExFreePoolWithTag(adapter, A710_POOL_TAG);
    }
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
A710StartDevice(
    _In_ PVOID MiniportDeviceContext,
    _In_ PDXGK_START_INFO DxgkStartInfo,
    _In_ PDXGKRNL_INTERFACE DxgkInterface,
    _Out_ PULONG NumberOfVideoPresentSources,
    _Out_ PULONG NumberOfChildren
)
{
    PA710_ADAPTER adapter = (PA710_ADAPTER)MiniportDeviceContext;
    NTSTATUS status;

    UNREFERENCED_PARAMETER(DxgkStartInfo);

    if (adapter == NULL || DxgkInterface == NULL ||
        NumberOfVideoPresentSources == NULL || NumberOfChildren == NULL) {
        return STATUS_INVALID_PARAMETER;
    }

    adapter->DxgkInterface = *DxgkInterface;
    RtlZeroMemory(&adapter->DeviceInfo, sizeof(adapter->DeviceInfo));
    (VOID)adapter->DxgkInterface.DxgkCbGetDeviceInformation(
        adapter->DxgkInterface.DeviceHandle, &adapter->DeviceInfo);

    /* Acquire active UEFI GOP SimpleFB scanout */
    RtlZeroMemory(&adapter->DisplayInfo, sizeof(adapter->DisplayInfo));
    status = adapter->DxgkInterface.DxgkCbAcquirePostDisplayOwnership(
        adapter->DxgkInterface.DeviceHandle, &adapter->DisplayInfo);

    if (!NT_SUCCESS(status) || adapter->DisplayInfo.Width == 0 ||
        adapter->DisplayInfo.Height == 0 || adapter->DisplayInfo.PhysicAddress.QuadPart == 0) {
        adapter->DisplayInfo.Width  = A710_FALLBACK_WIDTH;
        adapter->DisplayInfo.Height = A710_FALLBACK_HEIGHT;
        adapter->DisplayInfo.Pitch  = A710_FALLBACK_WIDTH * 4u;
        adapter->DisplayInfo.ColorFormat = D3DDDIFMT_A8R8G8B8;
        adapter->DisplayInfo.PhysicAddress.QuadPart = A710_FALLBACK_FB_PHYS;
        adapter->DisplayInfo.TargetId = A710_CHILD_UID;
    }
    if (adapter->DisplayInfo.Pitch == 0) {
        adapter->DisplayInfo.Pitch = adapter->DisplayInfo.Width * 4u;
    }

    status = A710DispMapFramebuffer(adapter);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    /* Read-only SMEM cmd-db + GPUCC snapshot; live GMU/SQE ONLY if opt-in=1 */
    (VOID)A710InitHardware(adapter);

    adapter->AdapterStarted = TRUE;
    adapter->SourceVisible = TRUE;
    *NumberOfVideoPresentSources = A710_MAX_VIEWS;
    *NumberOfChildren = A710_MAX_CHILDREN;
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
A710StopDevice(_In_ PVOID MiniportDeviceContext)
{
    PA710_ADAPTER adapter = (PA710_ADAPTER)MiniportDeviceContext;
    if (adapter != NULL) {
        adapter->AdapterStarted = FALSE;
        A710ShutdownHardware(adapter);
        A710DispUnmapFramebuffer(adapter);
    }
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
A710StopDeviceAndReleasePostDisplayOwnership(
    _In_ PVOID MiniportDeviceContext,
    _In_ D3DDDI_VIDEO_PRESENT_TARGET_ID TargetId,
    _Out_ PDXGK_DISPLAY_INFORMATION DisplayInfo
)
{
    PA710_ADAPTER adapter = (PA710_ADAPTER)MiniportDeviceContext;
    UNREFERENCED_PARAMETER(TargetId);
    if (adapter == NULL || DisplayInfo == NULL) return STATUS_INVALID_PARAMETER;
    *DisplayInfo = adapter->DisplayInfo;
    DisplayInfo->TargetId = A710_CHILD_UID;
    return A710StopDevice(MiniportDeviceContext);
}

static VOID APIENTRY A710Unload(VOID) {}
static VOID APIENTRY A710ResetDevice(_In_ PVOID Ctx) { UNREFERENCED_PARAMETER(Ctx); }

static BOOLEAN APIENTRY
A710InterruptRoutine(_In_ PVOID MiniportDeviceContext, _In_ ULONG MessageNumber)
{
    PA710_ADAPTER adapter = (PA710_ADAPTER)MiniportDeviceContext;
    UNREFERENCED_PARAMETER(MessageNumber);

    if (adapter == NULL || adapter->KgslVa == NULL) {
        return FALSE;
    }

    ULONG rbbmIrq = READ_REGISTER_ULONG((volatile ULONG*)((UCHAR*)adapter->KgslVa + A710_REG_RBBM_INT_0_STATUS));
    if (rbbmIrq == 0) {
        return FALSE;
    }

    WRITE_REGISTER_ULONG((volatile ULONG*)((UCHAR*)adapter->KgslVa + A710_REG_RBBM_INT_CLEAR_CMD), rbbmIrq);
    adapter->DxgkInterface.DxgkCbQueueDpc(adapter->DxgkInterface.DeviceHandle);
    return TRUE;
}

static VOID APIENTRY
A710DpcRoutine(_In_ PVOID MiniportDeviceContext)
{
    PA710_ADAPTER adapter = (PA710_ADAPTER)MiniportDeviceContext;
    DXGKARGCB_NOTIFY_INTERRUPT_DATA notify;

    if (adapter == NULL) return;

    LONG submitted = InterlockedCompareExchange(&adapter->LastSubmittedFence, 0, 0);
    LONG completed = InterlockedCompareExchange(&adapter->LastCompletedFence, 0, 0);
    if (completed < submitted) {
        InterlockedExchange(&adapter->LastCompletedFence, submitted);
        RtlZeroMemory(&notify, sizeof(notify));
        notify.InterruptType = DXGK_INTERRUPT_DMA_COMPLETED;
        notify.DmaCompleted.SubmissionFenceId = (UINT)submitted;
        notify.DmaCompleted.NodeOrdinal = 0;
        notify.DmaCompleted.EngineOrdinal = 0;
        adapter->DxgkInterface.DxgkCbNotifyInterrupt(adapter->DxgkInterface.DeviceHandle, &notify);
        adapter->DxgkInterface.DxgkCbNotifyDpc(adapter->DxgkInterface.DeviceHandle);
    }
}

static NTSTATUS APIENTRY
A710DispatchIoRequest(_In_ PVOID Ctx, _In_ ULONG VidPnSourceId, _In_ PVIDEO_REQUEST_PACKET Vrp)
{
    UNREFERENCED_PARAMETER(Ctx);
    UNREFERENCED_PARAMETER(VidPnSourceId);
    UNREFERENCED_PARAMETER(Vrp);
    return STATUS_NOT_IMPLEMENTED;
}

static NTSTATUS APIENTRY
A710QueryInterface(_In_ PVOID Ctx, _In_ PQUERY_INTERFACE QueryInterface)
{
    UNREFERENCED_PARAMETER(Ctx);
    UNREFERENCED_PARAMETER(QueryInterface);
    return STATUS_NOT_SUPPORTED;
}

static VOID APIENTRY A710ControlEtwLogging(_In_ BOOLEAN Enable, _In_ ULONG Flags, _In_ UCHAR Level)
{
    UNREFERENCED_PARAMETER(Enable);
    UNREFERENCED_PARAMETER(Flags);
    UNREFERENCED_PARAMETER(Level);
}

static NTSTATUS APIENTRY
A710SetPowerState(_In_ PVOID Ctx, _In_ ULONG HardwareUid, _In_ DEVICE_POWER_STATE PowerState, _In_ POWER_ACTION Action)
{
    UNREFERENCED_PARAMETER(Ctx);
    UNREFERENCED_PARAMETER(HardwareUid);
    UNREFERENCED_PARAMETER(PowerState);
    UNREFERENCED_PARAMETER(Action);
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
A710NotifyAcpiEvent(_In_ PVOID Ctx, _In_ DXGK_EVENT_TYPE EventType, _In_ ULONG Event, _In_ PVOID Arg, _Out_ PULONG AcpiFlags)
{
    UNREFERENCED_PARAMETER(Ctx);
    UNREFERENCED_PARAMETER(EventType);
    UNREFERENCED_PARAMETER(Event);
    UNREFERENCED_PARAMETER(Arg);
    if (AcpiFlags != NULL) *AcpiFlags = 0;
    return STATUS_SUCCESS;
}

/* -------------------------------------------------------------------------
 * Adapter Info, Memory Segments & Escape Interface
 * ------------------------------------------------------------------------- */

static NTSTATUS APIENTRY
A710QueryAdapterInfo(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_QUERYADAPTERINFO* pArgs)
{
    PA710_ADAPTER adapter = (PA710_ADAPTER)hAdapter;

    if (adapter == NULL || pArgs == NULL) return STATUS_INVALID_PARAMETER;

    switch (pArgs->Type) {
    case DXGKQAITYPE_DRIVERCAPS: {
        DXGK_DRIVERCAPS* caps;
        if (pArgs->OutputDataSize < sizeof(DXGK_DRIVERCAPS)) return STATUS_BUFFER_TOO_SMALL;
        caps = (DXGK_DRIVERCAPS*)pArgs->pOutputData;
        RtlZeroMemory(caps, sizeof(*caps));
        caps->HighestAcceptableAddress.QuadPart = 0xFFFFFFFFULL;
        caps->MaxAllocationListSlotId = 64;
        caps->ApertureSegmentCommitLimit = 128u * 1024u * 1024u;
        caps->MaxPointerWidth = 64;
        caps->MaxPointerHeight = 64;
        caps->GpuEngineTopology.NbAsymetricProcessingNodes = 1;
        caps->WDDMVersion = DXGKDDI_WDDMv1_2;
        caps->SupportNonVGA = TRUE;
        caps->SupportSmoothRotation = FALSE;
        caps->SchedulingCaps.MultiEngineAware = 1;
        caps->MemoryManagementCaps.PagingNode = 0;
        return STATUS_SUCCESS;
    }
    case DXGKQAITYPE_QUERYSEGMENT: {
        DXGK_QUERYSEGMENTOUT* out;
        if (pArgs->OutputDataSize < sizeof(DXGK_QUERYSEGMENTOUT)) return STATUS_BUFFER_TOO_SMALL;
        out = (DXGK_QUERYSEGMENTOUT*)pArgs->pOutputData;
        out->NbSegment = 2;
        out->PagingBufferSegmentId = 2;
        out->PagingBufferSize = 64u * 1024u;
        out->PagingBufferPrivateDataSize = 64u;
        if (out->pSegmentDescriptor != NULL) {
            /* Segment 1: Linear GOP framebuffer (CPU-visible display primary) */
            RtlZeroMemory(&out->pSegmentDescriptor[0], sizeof(DXGK_SEGMENTDESCRIPTOR));
            out->pSegmentDescriptor[0].BaseAddress.QuadPart = 0;
            out->pSegmentDescriptor[0].CpuTranslatedAddress = adapter->DisplayInfo.PhysicAddress;
            out->pSegmentDescriptor[0].Size = (adapter->FramebufferSize >= (32u * 1024u * 1024u))
                                              ? adapter->FramebufferSize
                                              : (32u * 1024u * 1024u);
            out->pSegmentDescriptor[0].Flags.CpuVisible = 1;
            out->pSegmentDescriptor[0].Flags.CacheCoherent = 0;
            out->pSegmentDescriptor[0].Flags.Aperture = 0;

            /* Segment 2: 256 MiB system-memory aperture for GPU buffers & paging */
            RtlZeroMemory(&out->pSegmentDescriptor[1], sizeof(DXGK_SEGMENTDESCRIPTOR));
            out->pSegmentDescriptor[1].BaseAddress.QuadPart = 0x10000000ULL;
            out->pSegmentDescriptor[1].Size = 256u * 1024u * 1024u;
            out->pSegmentDescriptor[1].Flags.Aperture = 1;
            out->pSegmentDescriptor[1].Flags.CpuVisible = 1;
            out->pSegmentDescriptor[1].Flags.CacheCoherent = 1;
        }
        return STATUS_SUCCESS;
    }
    case DXGKQAITYPE_UMDRIVERPRIVATE: {
        if (pArgs->pOutputData != NULL && pArgs->OutputDataSize >= 16) {
            ULONG* priv = (ULONG*)pArgs->pOutputData;
            RtlZeroMemory(priv, pArgs->OutputDataSize);
            priv[0] = A710_VENDOR_ID;
            priv[1] = A710_CHIP_ID;
            priv[2] = (ULONG)adapter->GmuStage;
            priv[3] = adapter->CmdDb.Valid ? 1u : 0u;
            return STATUS_SUCCESS;
        }
        return STATUS_SUCCESS;
    }
    default:
        return STATUS_NOT_SUPPORTED;
    }
}

static NTSTATUS APIENTRY
A710Escape(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_ESCAPE* pEscape)
{
    PA710_ADAPTER adapter = (PA710_ADAPTER)hAdapter;
    ULONG* hdr;

    if (adapter == NULL || pEscape == NULL ||
        pEscape->pPrivateDriverData == NULL || pEscape->PrivateDriverDataSize < 8) {
        return STATUS_INVALID_PARAMETER;
    }

    hdr = (ULONG*)pEscape->pPrivateDriverData;
    if (hdr[0] != A710_ESCAPE_MAGIC) {
        return STATUS_INVALID_PARAMETER;
    }

    if (hdr[1] == A710_ESCAPE_OP_TELEMETRY) {
        PA710_ESCAPE_TELEMETRY out;
        if (pEscape->PrivateDriverDataSize < sizeof(A710_ESCAPE_TELEMETRY)) {
            return STATUS_BUFFER_TOO_SMALL;
        }
        A710ReadGpuccSnapshot(adapter);
        out = (PA710_ESCAPE_TELEMETRY)pEscape->pPrivateDriverData;
        RtlZeroMemory(out, sizeof(*out));
        out->Magic              = A710_ESCAPE_MAGIC;
        out->Op                 = A710_ESCAPE_OP_TELEMETRY;
        out->ChipId             = A710_CHIP_ID;
        out->BringupEnabled     = adapter->EnableGmu3DBringup ? 1u : 0u;
        out->GmuStage           = (ULONG)adapter->GmuStage;
        out->GpuccCxGdscr       = adapter->GpuccCxGdscr;
        out->GpuccCxHwStatus    = adapter->GpuccCxHwStatus;
        out->GpuccGxGdscr       = adapter->GpuccGxGdscr;
        out->CmdDbValid         = adapter->CmdDb.Valid ? 1u : 0u;
        out->CxRpmhAddr         = adapter->CmdDb.Cx.RpmhAddr;
        out->MxRpmhAddr         = adapter->CmdDb.Mx.RpmhAddr;
        out->GfxRpmhAddr        = adapter->CmdDb.Gfx.RpmhAddr;
        out->Mc0RpmhAddr        = adapter->CmdDb.Mc0.RpmhAddr;
        out->Sh0RpmhAddr        = adapter->CmdDb.Sh0.RpmhAddr;
        out->GmuFwBytes         = adapter->GmuFwBytes;
        out->SqeFwBytes         = adapter->SqeFwBytes;
        out->HfiAckCount        = adapter->HfiAckCount;
        out->LastFenceSubmitted = (ULONG)InterlockedCompareExchange(&adapter->LastSubmittedFence, 0, 0);
        out->LastFenceCompleted = (ULONG)InterlockedCompareExchange(&adapter->LastCompletedFence, 0, 0);
        out->DisplayWidth       = adapter->DisplayInfo.Width;
        out->DisplayHeight      = adapter->DisplayInfo.Height;
        out->FramebufferPhys    = (ULONGLONG)adapter->DisplayInfo.PhysicAddress.QuadPart;
        return STATUS_SUCCESS;
    }

    if (hdr[1] == A710_ESCAPE_OP_SUBMIT_PM4) {
        PA710_ESCAPE_SUBMIT_PM4 req;
        ULONG fence = 0;
        NTSTATUS st;
        if (pEscape->PrivateDriverDataSize < sizeof(A710_ESCAPE_SUBMIT_PM4)) {
            return STATUS_BUFFER_TOO_SMALL;
        }
        req = (PA710_ESCAPE_SUBMIT_PM4)pEscape->pPrivateDriverData;
        st = A710SubmitPm4Dwords(adapter, req->Dwords, req->NumDwords, &fence);
        req->Status = (ULONG)st;
        req->FenceId = fence;
        return st;
    }

    return STATUS_NOT_SUPPORTED;
}

/* -------------------------------------------------------------------------
 * Device / Allocation / Context / Command Submission DDIs
 * ------------------------------------------------------------------------- */

static NTSTATUS APIENTRY
A710CreateDevice(_In_ CONST HANDLE hAdapter, _Inout_ DXGKARG_CREATEDEVICE* pArgs)
{
    PA710_DEVICE dev;
    if (hAdapter == NULL || pArgs == NULL) return STATUS_INVALID_PARAMETER;
    dev = (PA710_DEVICE)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(A710_DEVICE), A710_POOL_TAG);
    if (dev == NULL) return STATUS_NO_MEMORY;
    dev->Adapter = hAdapter;
    dev->DxgkDevice = pArgs->hDevice;
    pArgs->hDevice = dev;
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
A710DestroyDevice(_In_ CONST HANDLE hDevice)
{
    if (hDevice != NULL) ExFreePoolWithTag(hDevice, A710_POOL_TAG);
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
A710CreateAllocation(_In_ CONST HANDLE hAdapter, _Inout_ DXGKARG_CREATEALLOCATION* pArgs)
{
    PA710_ADAPTER adapter = (PA710_ADAPTER)hAdapter;
    ULONG i;

    if (adapter == NULL || pArgs == NULL) return STATUS_INVALID_PARAMETER;

    for (i = 0; i < pArgs->NumAllocations; i++) {
        DXGK_ALLOCATIONINFO* info = &pArgs->pAllocationInfo[i];
        PA710_ALLOCATION alloc = (PA710_ALLOCATION)ExAllocatePool2(
            POOL_FLAG_NON_PAGED, sizeof(A710_ALLOCATION), A710_POOL_TAG);
        if (alloc == NULL) return STATUS_NO_MEMORY;

        RtlZeroMemory(alloc, sizeof(*alloc));
        alloc->Tag = A710_POOL_TAG;
        alloc->Width = adapter->DisplayInfo.Width;
        alloc->Height = adapter->DisplayInfo.Height;
        alloc->Pitch = adapter->DisplayInfo.Pitch;
        alloc->Size = (info->Size != 0) ? info->Size : (SIZE_T)alloc->Pitch * alloc->Height;
        alloc->IsPrimary = (pArgs->Flags.Resource != 0) ? TRUE : FALSE;

        info->hAllocation = alloc;
        info->Alignment = PAGE_SIZE;
        info->Size = (alloc->Size + PAGE_SIZE - 1u) & ~(SIZE_T)(PAGE_SIZE - 1u);
        info->PitchAlignedSize = 0;
        info->HintedBank.Value = 0;
        info->PreferredSegment.Value = 0;
        info->PreferredSegment.SegmentId0 = alloc->IsPrimary ? 1u : 2u;
        info->SupportedReadSegmentSet  = 0x3u;
        info->SupportedWriteSegmentSet = 0x3u;
        info->EvictionSegmentSet       = 0x2u;
        info->Flags.CpuVisible = 1;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
A710DestroyAllocation(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_DESTROYALLOCATION* pArgs)
{
    ULONG i;
    UNREFERENCED_PARAMETER(hAdapter);
    if (pArgs == NULL) return STATUS_INVALID_PARAMETER;
    for (i = 0; i < pArgs->NumAllocations; i++) {
        if (pArgs->pAllocationList[i] != NULL) {
            ExFreePoolWithTag(pArgs->pAllocationList[i], A710_POOL_TAG);
        }
    }
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
A710DescribeAllocation(_In_ CONST HANDLE hAdapter, _Inout_ DXGKARG_DESCRIBEALLOCATION* pArgs)
{
    PA710_ADAPTER adapter = (PA710_ADAPTER)hAdapter;
    PA710_ALLOCATION alloc;
    if (adapter == NULL || pArgs == NULL) return STATUS_INVALID_PARAMETER;
    alloc = (PA710_ALLOCATION)pArgs->hAllocation;
    pArgs->Width = alloc ? alloc->Width : adapter->DisplayInfo.Width;
    pArgs->Height = alloc ? alloc->Height : adapter->DisplayInfo.Height;
    pArgs->Format = D3DDDIFMT_A8R8G8B8;
    pArgs->MultisampleMethod.NumSamples = 1;
    pArgs->MultisampleMethod.NumQualityLevels = 0;
    pArgs->RefreshRate.Numerator = A710_FALLBACK_REFRESH;
    pArgs->RefreshRate.Denominator = 1;
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
A710GetStandardAllocationDriverData(_In_ CONST HANDLE hAdapter, _Inout_ DXGKARG_GETSTANDARDALLOCATIONDRIVERDATA* pArgs)
{
    UNREFERENCED_PARAMETER(hAdapter);
    if (pArgs == NULL) return STATUS_INVALID_PARAMETER;
    pArgs->AllocationPrivateDriverDataSize = 0;
    pArgs->ResourcePrivateDriverDataSize = 0;
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
A710OpenAllocation(_In_ CONST HANDLE hDevice, _In_ CONST DXGKARG_OPENALLOCATION* pArgs)
{
    ULONG i;
    UNREFERENCED_PARAMETER(hDevice);
    if (pArgs == NULL) return STATUS_INVALID_PARAMETER;
    for (i = 0; i < pArgs->NumAllocations; i++) {
        pArgs->pOpenAllocation[i].hDeviceSpecificAllocation = (HANDLE)(ULONG_PTR)pArgs->pOpenAllocation[i].hAllocation;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
A710CloseAllocation(_In_ CONST HANDLE hDevice, _In_ CONST DXGKARG_CLOSEALLOCATION* pArgs)
{
    UNREFERENCED_PARAMETER(hDevice);
    UNREFERENCED_PARAMETER(pArgs);
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
A710CreateContext(_In_ CONST HANDLE hDevice, _Inout_ DXGKARG_CREATECONTEXT* pArgs)
{
    PA710_CONTEXT ctx;
    if (hDevice == NULL || pArgs == NULL) return STATUS_INVALID_PARAMETER;
    ctx = (PA710_CONTEXT)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(A710_CONTEXT), A710_POOL_TAG);
    if (ctx == NULL) return STATUS_NO_MEMORY;
    ctx->Device = (PA710_DEVICE)hDevice;
    ctx->NodeOrdinal = pArgs->NodeOrdinal;
    pArgs->hContext = ctx;
    pArgs->ContextInfo.DmaBufferSize = 4096;
    pArgs->ContextInfo.DmaBufferSegmentSet = 0x2u;
    pArgs->ContextInfo.DmaBufferPrivateDataSize = 64;
    pArgs->ContextInfo.AllocationListSize = 32;
    pArgs->ContextInfo.PatchLocationListSize = 32;
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
A710DestroyContext(_In_ CONST HANDLE hContext)
{
    if (hContext != NULL) ExFreePoolWithTag(hContext, A710_POOL_TAG);
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
A710BuildPagingBuffer(_In_ CONST HANDLE hAdapter, _In_ DXGKARG_BUILDPAGINGBUFFER* pArgs)
{
    UNREFERENCED_PARAMETER(hAdapter);
    UNREFERENCED_PARAMETER(pArgs);
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
A710Patch(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_PATCH* pArgs)
{
    UNREFERENCED_PARAMETER(hAdapter);
    UNREFERENCED_PARAMETER(pArgs);
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
A710Render(_In_ CONST HANDLE hContext, _Inout_ DXGKARG_RENDER* pArgs)
{
    UNREFERENCED_PARAMETER(hContext);
    UNREFERENCED_PARAMETER(pArgs);
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
A710Present(_In_ CONST HANDLE hContext, _Inout_ DXGKARG_PRESENT* pArgs)
{
    UNREFERENCED_PARAMETER(hContext);
    UNREFERENCED_PARAMETER(pArgs);
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
A710SubmitCommand(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_SUBMITCOMMAND* pArgs)
{
    PA710_ADAPTER adapter = (PA710_ADAPTER)hAdapter;
    DXGKARGCB_NOTIFY_INTERRUPT_DATA notify;

    if (adapter == NULL || pArgs == NULL) return STATUS_INVALID_PARAMETER;

    InterlockedExchange(&adapter->LastSubmittedFence, (LONG)pArgs->SubmissionFenceId);
    InterlockedExchange(&adapter->LastCompletedFence, (LONG)pArgs->SubmissionFenceId);

    /* Immediately signal DMA fence completion so dxgkrnl scheduler stays fluid */
    RtlZeroMemory(&notify, sizeof(notify));
    notify.InterruptType = DXGK_INTERRUPT_DMA_COMPLETED;
    notify.DmaCompleted.SubmissionFenceId = pArgs->SubmissionFenceId;
    notify.DmaCompleted.NodeOrdinal = pArgs->NodeOrdinal;
    notify.DmaCompleted.EngineOrdinal = pArgs->EngineOrdinal;
    adapter->DxgkInterface.DxgkCbNotifyInterrupt(adapter->DxgkInterface.DeviceHandle, &notify);
    adapter->DxgkInterface.DxgkCbNotifyDpc(adapter->DxgkInterface.DeviceHandle);
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
A710PreemptCommand(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_PREEMPTCOMMAND* pArgs)
{
    PA710_ADAPTER adapter = (PA710_ADAPTER)hAdapter;
    DXGKARGCB_NOTIFY_INTERRUPT_DATA notify;
    if (adapter == NULL || pArgs == NULL) return STATUS_INVALID_PARAMETER;

    RtlZeroMemory(&notify, sizeof(notify));
    notify.InterruptType = DXGK_INTERRUPT_DMA_PREEMPTED;
    notify.DmaPreempted.PreemptionFenceId = pArgs->PreemptionFenceId;
    notify.DmaPreempted.NodeOrdinal = pArgs->NodeOrdinal;
    notify.DmaPreempted.EngineOrdinal = pArgs->EngineOrdinal;
    notify.DmaPreempted.LastCompletedFenceId = (UINT)InterlockedCompareExchange(&adapter->LastCompletedFence, 0, 0);
    adapter->DxgkInterface.DxgkCbNotifyInterrupt(adapter->DxgkInterface.DeviceHandle, &notify);
    adapter->DxgkInterface.DxgkCbNotifyDpc(adapter->DxgkInterface.DeviceHandle);
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
A710QueryCurrentFence(_In_ CONST HANDLE hAdapter, _Inout_ DXGKARG_QUERYCURRENTFENCE* pArgs)
{
    PA710_ADAPTER adapter = (PA710_ADAPTER)hAdapter;
    if (adapter == NULL || pArgs == NULL) return STATUS_INVALID_PARAMETER;
    pArgs->CurrentFence = (UINT)InterlockedCompareExchange(&adapter->LastCompletedFence, 0, 0);
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY A710ResetFromTimeout(_In_ CONST HANDLE hAdapter) { UNREFERENCED_PARAMETER(hAdapter); return STATUS_SUCCESS; }
static NTSTATUS APIENTRY A710RestartFromTimeout(_In_ CONST HANDLE hAdapter) { UNREFERENCED_PARAMETER(hAdapter); return STATUS_SUCCESS; }
static NTSTATUS APIENTRY A710CollectDbgInfo(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_COLLECTDBGINFO* pArgs) { UNREFERENCED_PARAMETER(hAdapter); UNREFERENCED_PARAMETER(pArgs); return STATUS_SUCCESS; }
static NTSTATUS APIENTRY A710SetPalette(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_SETPALETTE* pArgs) { UNREFERENCED_PARAMETER(hAdapter); UNREFERENCED_PARAMETER(pArgs); return STATUS_SUCCESS; }
static NTSTATUS APIENTRY A710SetPointerPosition(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_SETPOINTERPOSITION* pArgs) { UNREFERENCED_PARAMETER(hAdapter); UNREFERENCED_PARAMETER(pArgs); return STATUS_NOT_SUPPORTED; }
static NTSTATUS APIENTRY A710SetPointerShape(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_SETPOINTERSHAPE* pArgs) { UNREFERENCED_PARAMETER(hAdapter); UNREFERENCED_PARAMETER(pArgs); return STATUS_NOT_SUPPORTED; }
static NTSTATUS APIENTRY A710AcquireSwizzlingRange(_In_ CONST HANDLE hAdapter, _Inout_ DXGKARG_ACQUIRESWIZZLINGRANGE* pArgs) { UNREFERENCED_PARAMETER(hAdapter); UNREFERENCED_PARAMETER(pArgs); return STATUS_NOT_SUPPORTED; }
static NTSTATUS APIENTRY A710ReleaseSwizzlingRange(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_RELEASESWIZZLINGRANGE* pArgs) { UNREFERENCED_PARAMETER(hAdapter); UNREFERENCED_PARAMETER(pArgs); return STATUS_SUCCESS; }
static NTSTATUS APIENTRY A710StopCapture(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_STOPCAPTURE* pArgs) { UNREFERENCED_PARAMETER(hAdapter); UNREFERENCED_PARAMETER(pArgs); return STATUS_SUCCESS; }

static NTSTATUS APIENTRY
A710ControlInterrupt(_In_ CONST HANDLE hAdapter, _In_ CONST DXGK_INTERRUPT_TYPE InterruptType, _In_ BOOLEAN EnableInterrupt)
{
    PA710_ADAPTER adapter = (PA710_ADAPTER)hAdapter;
    if (adapter == NULL) return STATUS_INVALID_PARAMETER;
    if (InterruptType == DXGK_INTERRUPT_CRTC_VSYNC) {
        adapter->VsyncEnabled = EnableInterrupt;
    }
    return STATUS_SUCCESS;
}

/* -------------------------------------------------------------------------
 * DriverEntry
 * ------------------------------------------------------------------------- */

NTSTATUS
DriverEntry(_In_ PDRIVER_OBJECT DriverObject, _In_ PUNICODE_STRING RegistryPath)
{
    DRIVER_INITIALIZATION_DATA initData;

    if (DriverObject == NULL || RegistryPath == NULL) {
        return STATUS_INVALID_PARAMETER;
    }

    RtlZeroMemory(&initData, sizeof(initData));
    initData.Version                                    = DXGKDDI_INTERFACE_VERSION_WIN8;
    initData.DxgkDdiAddDevice                           = A710AddDevice;
    initData.DxgkDdiStartDevice                         = A710StartDevice;
    initData.DxgkDdiStopDevice                          = A710StopDevice;
    initData.DxgkDdiRemoveDevice                        = A710RemoveDevice;
    initData.DxgkDdiDispatchIoRequest                   = A710DispatchIoRequest;
    initData.DxgkDdiInterruptRoutine                    = A710InterruptRoutine;
    initData.DxgkDdiDpcRoutine                          = A710DpcRoutine;
    initData.DxgkDdiQueryChildRelations                 = A710QueryChildRelations;
    initData.DxgkDdiQueryChildStatus                    = A710QueryChildStatus;
    initData.DxgkDdiQueryDeviceDescriptor               = A710QueryDeviceDescriptor;
    initData.DxgkDdiSetPowerState                       = A710SetPowerState;
    initData.DxgkDdiNotifyAcpiEvent                     = A710NotifyAcpiEvent;
    initData.DxgkDdiResetDevice                         = A710ResetDevice;
    initData.DxgkDdiUnload                              = A710Unload;
    initData.DxgkDdiQueryInterface                      = A710QueryInterface;
    initData.DxgkDdiControlEtwLogging                   = A710ControlEtwLogging;
    initData.DxgkDdiQueryAdapterInfo                    = A710QueryAdapterInfo;
    initData.DxgkDdiCreateDevice                        = A710CreateDevice;
    initData.DxgkDdiCreateAllocation                    = A710CreateAllocation;
    initData.DxgkDdiDestroyAllocation                   = A710DestroyAllocation;
    initData.DxgkDdiDescribeAllocation                  = A710DescribeAllocation;
    initData.DxgkDdiGetStandardAllocationDriverData     = A710GetStandardAllocationDriverData;
    initData.DxgkDdiAcquireSwizzlingRange               = A710AcquireSwizzlingRange;
    initData.DxgkDdiReleaseSwizzlingRange               = A710ReleaseSwizzlingRange;
    initData.DxgkDdiPatch                               = A710Patch;
    initData.DxgkDdiSubmitCommand                       = A710SubmitCommand;
    initData.DxgkDdiPreemptCommand                      = A710PreemptCommand;
    initData.DxgkDdiBuildPagingBuffer                   = A710BuildPagingBuffer;
    initData.DxgkDdiSetPalette                          = A710SetPalette;
    initData.DxgkDdiSetPointerPosition                  = A710SetPointerPosition;
    initData.DxgkDdiSetPointerShape                     = A710SetPointerShape;
    initData.DxgkDdiResetFromTimeout                    = A710ResetFromTimeout;
    initData.DxgkDdiRestartFromTimeout                  = A710RestartFromTimeout;
    initData.DxgkDdiEscape                              = A710Escape;
    initData.DxgkDdiCollectDbgInfo                      = A710CollectDbgInfo;
    initData.DxgkDdiQueryCurrentFence                   = A710QueryCurrentFence;
    initData.DxgkDdiIsSupportedVidPn                    = A710IsSupportedVidPn;
    initData.DxgkDdiRecommendFunctionalVidPn            = A710RecommendFunctionalVidPn;
    initData.DxgkDdiEnumVidPnCofuncModality             = A710EnumVidPnCofuncModality;
    initData.DxgkDdiSetVidPnSourceAddress               = A710SetVidPnSourceAddress;
    initData.DxgkDdiSetVidPnSourceVisibility            = A710SetVidPnSourceVisibility;
    initData.DxgkDdiCommitVidPn                         = A710CommitVidPn;
    initData.DxgkDdiUpdateActiveVidPnPresentPath        = A710UpdateActiveVidPnPresentPath;
    initData.DxgkDdiRecommendMonitorModes               = A710RecommendMonitorModes;
    initData.DxgkDdiRecommendVidPnTopology              = A710RecommendVidPnTopology;
    initData.DxgkDdiGetScanLine                         = A710GetScanLine;
    initData.DxgkDdiStopCapture                         = A710StopCapture;
    initData.DxgkDdiControlInterrupt                    = A710ControlInterrupt;
    initData.DxgkDdiDestroyDevice                       = A710DestroyDevice;
    initData.DxgkDdiOpenAllocation                      = A710OpenAllocation;
    initData.DxgkDdiCloseAllocation                     = A710CloseAllocation;
    initData.DxgkDdiRender                              = A710Render;
    initData.DxgkDdiPresent                             = A710Present;
    initData.DxgkDdiCreateContext                       = A710CreateContext;
    initData.DxgkDdiDestroyContext                      = A710DestroyContext;
    initData.DxgkDdiStopDeviceAndReleasePostDisplayOwnership = A710StopDeviceAndReleasePostDisplayOwnership;
    initData.DxgkDdiSystemDisplayEnable                 = A710SystemDisplayEnable;
    initData.DxgkDdiSystemDisplayWrite                  = A710SystemDisplayWrite;

    return DxgkInitialize(DriverObject, RegistryPath, &initData);
}
