/*++
 * GarnetDisp - Clean-room MIT WDDM KMDOD Display-Only Driver (Route R2)
 * Target: Xiaomi garnet (SM7435 / Adreno 710)
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 garnet-woa contributors
 --*/
#include "garnet_disp.h"

/* -------------------------------------------------------------------------
 * Framebuffer mapping & blitting helpers
 * ------------------------------------------------------------------------- */

static VOID
GdispUnmapFramebuffer(_Inout_ PGDISP_ADAPTER Adapter)
{
    if (Adapter->FramebufferMapped && Adapter->FramebufferVa != NULL) {
        MmUnmapIoSpace(Adapter->FramebufferVa, Adapter->FramebufferSize);
    }
    Adapter->FramebufferVa = NULL;
    Adapter->FramebufferSize = 0;
    Adapter->FramebufferMapped = FALSE;
}

static NTSTATUS
GdispMapFramebuffer(_Inout_ PGDISP_ADAPTER Adapter)
{
    SIZE_T fbSize;

    GdispUnmapFramebuffer(Adapter);

    if (Adapter->DisplayInfo.PhysicAddress.QuadPart == 0 ||
        Adapter->DisplayInfo.Height == 0 ||
        Adapter->DisplayInfo.Pitch == 0) {
        return STATUS_INVALID_PARAMETER;
    }

    fbSize = (SIZE_T)Adapter->DisplayInfo.Pitch * (SIZE_T)Adapter->DisplayInfo.Height;
    Adapter->FramebufferVa = MmMapIoSpaceEx(
        Adapter->DisplayInfo.PhysicAddress,
        fbSize,
        PAGE_READWRITE | PAGE_WRITECOMBINE);
    if (Adapter->FramebufferVa == NULL) {
        Adapter->FramebufferVa = MmMapIoSpaceEx(
            Adapter->DisplayInfo.PhysicAddress,
            fbSize,
            PAGE_READWRITE | PAGE_NOCACHE);
    }
    if (Adapter->FramebufferVa == NULL) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    Adapter->FramebufferSize = fbSize;
    Adapter->FramebufferMapped = TRUE;
    return STATUS_SUCCESS;
}

static VOID
GdispCopyRectNoRotate(
    _In_ const UCHAR* SrcBase,
    _In_ LONG SrcPitch,
    _Out_ UCHAR* DstBase,
    _In_ UINT DstPitch,
    _In_ UINT BytesPerPixel,
    _In_ LONG Left,
    _In_ LONG Top,
    _In_ LONG Right,
    _In_ LONG Bottom
)
{
    LONG y;
    SIZE_T rowBytes;

    if (Left >= Right || Top >= Bottom) {
        return;
    }
    rowBytes = (SIZE_T)(Right - Left) * (SIZE_T)BytesPerPixel;
    for (y = Top; y < Bottom; y++) {
        const UCHAR* s = SrcBase + (SSIZE_T)y * (SSIZE_T)SrcPitch + (SIZE_T)Left * BytesPerPixel;
        UCHAR* d = DstBase + (SIZE_T)y * (SIZE_T)DstPitch + (SIZE_T)Left * BytesPerPixel;
        RtlCopyMemory(d, s, rowBytes);
    }
}

static VOID
GdispCopyRectRotated(
    _In_ const UCHAR* SrcBase,
    _In_ LONG SrcPitch,
    _Out_ UCHAR* DstBase,
    _In_ UINT DstPitch,
    _In_ UINT PanelWidth,
    _In_ UINT PanelHeight,
    _In_ D3DKMDT_VIDPN_PRESENT_PATH_ROTATION Rotation,
    _In_ LONG Left,
    _In_ LONG Top,
    _In_ LONG Right,
    _In_ LONG Bottom
)
{
    LONG sx, sy;

    for (sy = Top; sy < Bottom; sy++) {
        const ULONG* srcRow = (const ULONG*)(SrcBase + (SSIZE_T)sy * (SSIZE_T)SrcPitch);
        for (sx = Left; sx < Right; sx++) {
            UINT dx = 0, dy = 0;
            switch (Rotation) {
            case D3DKMDT_VPPR_ROTATE90:
                dx = (PanelWidth - 1) - (UINT)sy;
                dy = (UINT)sx;
                break;
            case D3DKMDT_VPPR_ROTATE180:
                dx = (PanelWidth - 1) - (UINT)sx;
                dy = (PanelHeight - 1) - (UINT)sy;
                break;
            case D3DKMDT_VPPR_ROTATE270:
                dx = (UINT)sy;
                dy = (PanelHeight - 1) - (UINT)sx;
                break;
            default:
                dx = (UINT)sx;
                dy = (UINT)sy;
                break;
            }
            if (dx < PanelWidth && dy < PanelHeight) {
                ULONG* dstPix = (ULONG*)(DstBase + (SIZE_T)dy * (SIZE_T)DstPitch + (SIZE_T)dx * 4u);
                *dstPix = srcRow[sx];
            }
        }
    }
}

static VOID
GdispReadOnlyTelemetry(_In_ PGDISP_ADAPTER Adapter, _Out_ PGDISP_ESCAPE_TELEMETRY Out)
{
    PHYSICAL_ADDRESS pa;
    PVOID va;

    RtlZeroMemory(Out, sizeof(*Out));
    Out->Magic           = GDISP_ESCAPE_MAGIC;
    Out->Op              = GDISP_ESCAPE_OP_TELEMETRY;
    Out->Width           = Adapter->DisplayInfo.Width;
    Out->Height          = Adapter->DisplayInfo.Height;
    Out->Pitch           = Adapter->DisplayInfo.Pitch;
    Out->RefreshHz       = GDISP_FALLBACK_REFRESH;
    Out->FramebufferPhys = (ULONGLONG)Adapter->DisplayInfo.PhysicAddress.QuadPart;
    Out->PresentCount    = Adapter->PresentCount;

    /* Safe read-only GPUCC CX status snapshot (strictly NO writes, NO APPS RPMh) */
    pa.QuadPart = GDISP_GPUCC_BASE;
    va = MmMapIoSpaceEx(pa, GDISP_GPUCC_SIZE, PAGE_READONLY | PAGE_NOCACHE);
    if (va != NULL) {
        Out->GpuccCxGdscr    = READ_REGISTER_ULONG((volatile ULONG*)((UCHAR*)va + GDISP_GPUCC_CX_GDSCR_OFF));
        Out->GpuccCxHwStatus = READ_REGISTER_ULONG((volatile ULONG*)((UCHAR*)va + GDISP_GPUCC_CX_HWSTAT_OFF));
        Out->TelemetryValid |= 1u;
        MmUnmapIoSpace(va, GDISP_GPUCC_SIZE);
    }

    /* Safe read-only SMEM cmd-db header snapshot */
    pa.QuadPart = GDISP_CMDDB_BASE;
    va = MmMapIoSpaceEx(pa, GDISP_CMDDB_SIZE, PAGE_READONLY);
    if (va != NULL) {
        const ULONG* hdr = (const ULONG*)va;
        Out->CmdDbVersion = hdr[0];
        Out->CmdDbMagic   = hdr[1];
        Out->TelemetryValid |= 2u;
        MmUnmapIoSpace(va, GDISP_CMDDB_SIZE);
    }
}

/* -------------------------------------------------------------------------
 * Core PnP / Adapter Lifecycle DDIs
 * ------------------------------------------------------------------------- */

static NTSTATUS APIENTRY
GdispAddDevice(_In_ PDEVICE_OBJECT PhysicalDeviceObject, _Outptr_ PVOID* MiniportDeviceContext)
{
    PGDISP_ADAPTER adapter;

    if (PhysicalDeviceObject == NULL || MiniportDeviceContext == NULL) {
        return STATUS_INVALID_PARAMETER;
    }

    adapter = (PGDISP_ADAPTER)ExAllocatePool2(
        POOL_FLAG_NON_PAGED, sizeof(GDISP_ADAPTER), GDISP_POOL_TAG);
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
GdispRemoveDevice(_In_ PVOID MiniportDeviceContext)
{
    PGDISP_ADAPTER adapter = (PGDISP_ADAPTER)MiniportDeviceContext;
    if (adapter != NULL) {
        GdispUnmapFramebuffer(adapter);
        ExFreePoolWithTag(adapter, GDISP_POOL_TAG);
    }
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
GdispStartDevice(
    _In_ PVOID MiniportDeviceContext,
    _In_ PDXGK_START_INFO DxgkStartInfo,
    _In_ PDXGKRNL_INTERFACE DxgkInterface,
    _Out_ PULONG NumberOfVideoPresentSources,
    _Out_ PULONG NumberOfChildren
)
{
    PGDISP_ADAPTER adapter = (PGDISP_ADAPTER)MiniportDeviceContext;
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

    /* Acquire active UEFI GOP SimpleFB ownership from Windows */
    RtlZeroMemory(&adapter->DisplayInfo, sizeof(adapter->DisplayInfo));
    status = adapter->DxgkInterface.DxgkCbAcquirePostDisplayOwnership(
        adapter->DxgkInterface.DeviceHandle, &adapter->DisplayInfo);

    if (!NT_SUCCESS(status) || adapter->DisplayInfo.Width == 0 ||
        adapter->DisplayInfo.Height == 0 || adapter->DisplayInfo.PhysicAddress.QuadPart == 0) {
        /* Safe fallback to garnet's known UEFI GOP framebuffer (garnet.dts) */
        adapter->DisplayInfo.Width  = GDISP_FALLBACK_WIDTH;
        adapter->DisplayInfo.Height = GDISP_FALLBACK_HEIGHT;
        adapter->DisplayInfo.Pitch  = GDISP_FALLBACK_WIDTH * GDISP_FALLBACK_BPP;
        adapter->DisplayInfo.ColorFormat = D3DDDIFMT_A8R8G8B8;
        adapter->DisplayInfo.PhysicAddress.QuadPart = GDISP_FALLBACK_FB_PHYS;
        adapter->DisplayInfo.TargetId = GDISP_CHILD_UID;
        adapter->DisplayInfo.AcpiId = 0;
    }

    if (adapter->DisplayInfo.ColorFormat == D3DDDIFMT_UNKNOWN) {
        adapter->DisplayInfo.ColorFormat = D3DDDIFMT_A8R8G8B8;
    }
    if (adapter->DisplayInfo.Pitch == 0) {
        adapter->DisplayInfo.Pitch = adapter->DisplayInfo.Width * GDISP_FALLBACK_BPP;
    }

    status = GdispMapFramebuffer(adapter);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    adapter->AdapterStarted = TRUE;
    adapter->SourceVisible = TRUE;
    adapter->CurrentRotation = D3DKMDT_VPPR_IDENTITY;
    *NumberOfVideoPresentSources = GDISP_MAX_VIEWS;
    *NumberOfChildren = GDISP_MAX_CHILDREN;
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
GdispStopDevice(_In_ PVOID MiniportDeviceContext)
{
    PGDISP_ADAPTER adapter = (PGDISP_ADAPTER)MiniportDeviceContext;
    if (adapter != NULL) {
        adapter->AdapterStarted = FALSE;
        GdispUnmapFramebuffer(adapter);
    }
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
GdispStopDeviceAndReleasePostDisplayOwnership(
    _In_ PVOID MiniportDeviceContext,
    _In_ D3DDDI_VIDEO_PRESENT_TARGET_ID TargetId,
    _Out_ PDXGK_DISPLAY_INFORMATION DisplayInfo
)
{
    PGDISP_ADAPTER adapter = (PGDISP_ADAPTER)MiniportDeviceContext;
    UNREFERENCED_PARAMETER(TargetId);

    if (adapter == NULL || DisplayInfo == NULL) {
        return STATUS_INVALID_PARAMETER;
    }

    *DisplayInfo = adapter->DisplayInfo;
    DisplayInfo->TargetId = GDISP_CHILD_UID;
    return GdispStopDevice(MiniportDeviceContext);
}

static VOID APIENTRY GdispUnload(VOID) {}
static VOID APIENTRY GdispResetDevice(_In_ PVOID MiniportDeviceContext) { UNREFERENCED_PARAMETER(MiniportDeviceContext); }
static VOID APIENTRY GdispDpcRoutine(_In_ PVOID MiniportDeviceContext) { UNREFERENCED_PARAMETER(MiniportDeviceContext); }
static BOOLEAN APIENTRY GdispInterruptRoutine(_In_ PVOID MiniportDeviceContext, _In_ ULONG MessageNumber)
{
    UNREFERENCED_PARAMETER(MiniportDeviceContext);
    UNREFERENCED_PARAMETER(MessageNumber);
    return FALSE;
}

static NTSTATUS APIENTRY
GdispDispatchIoRequest(_In_ PVOID MiniportDeviceContext, _In_ ULONG VidPnSourceId, _In_ PVIDEO_REQUEST_PACKET VideoRequestPacket)
{
    UNREFERENCED_PARAMETER(MiniportDeviceContext);
    UNREFERENCED_PARAMETER(VidPnSourceId);
    UNREFERENCED_PARAMETER(VideoRequestPacket);
    return STATUS_NOT_IMPLEMENTED;
}

static NTSTATUS APIENTRY
GdispQueryInterface(_In_ PVOID MiniportDeviceContext, _In_ PQUERY_INTERFACE QueryInterface)
{
    UNREFERENCED_PARAMETER(MiniportDeviceContext);
    UNREFERENCED_PARAMETER(QueryInterface);
    return STATUS_NOT_SUPPORTED;
}

static VOID APIENTRY
GdispControlEtwLogging(_In_ BOOLEAN Enable, _In_ ULONG Flags, _In_ UCHAR Level)
{
    UNREFERENCED_PARAMETER(Enable);
    UNREFERENCED_PARAMETER(Flags);
    UNREFERENCED_PARAMETER(Level);
}

static NTSTATUS APIENTRY
GdispSetPowerState(_In_ PVOID MiniportDeviceContext, _In_ ULONG HardwareUid, _In_ DEVICE_POWER_STATE DevicePowerState, _In_ POWER_ACTION ActionType)
{
    UNREFERENCED_PARAMETER(MiniportDeviceContext);
    UNREFERENCED_PARAMETER(HardwareUid);
    UNREFERENCED_PARAMETER(DevicePowerState);
    UNREFERENCED_PARAMETER(ActionType);
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
GdispNotifyAcpiEvent(_In_ PVOID MiniportDeviceContext, _In_ DXGK_EVENT_TYPE EventType, _In_ ULONG Event, _In_ PVOID Argument, _Out_ PULONG AcpiFlags)
{
    UNREFERENCED_PARAMETER(MiniportDeviceContext);
    UNREFERENCED_PARAMETER(EventType);
    UNREFERENCED_PARAMETER(Event);
    UNREFERENCED_PARAMETER(Argument);
    if (AcpiFlags != NULL) *AcpiFlags = 0;
    return STATUS_SUCCESS;
}

/* -------------------------------------------------------------------------
 * Child Display Enumeration
 * ------------------------------------------------------------------------- */

static NTSTATUS APIENTRY
GdispQueryChildRelations(_In_ PVOID MiniportDeviceContext, _Out_writes_bytes_(ChildRelationsSize) PDXGK_CHILD_DESCRIPTOR ChildRelations, _In_ ULONG ChildRelationsSize)
{
    UNREFERENCED_PARAMETER(MiniportDeviceContext);
    if (ChildRelations == NULL || ChildRelationsSize < sizeof(DXGK_CHILD_DESCRIPTOR) * 2) {
        return STATUS_BUFFER_TOO_SMALL;
    }

    RtlZeroMemory(ChildRelations, ChildRelationsSize);
    ChildRelations[0].ChildDeviceType = TypeVideoOutput;
    ChildRelations[0].ChildCapabilities.Type.VideoOutput.InterfaceTechnology = D3DKMDT_VOT_INTERNAL;
    ChildRelations[0].ChildCapabilities.Type.VideoOutput.MonitorOrientationAwareness = D3DKMDT_MOA_NONE;
    ChildRelations[0].ChildCapabilities.Type.VideoOutput.SupportsSdtvModes = FALSE;
    ChildRelations[0].ChildCapabilities.HpdAwareness = HpdAwarenessAlwaysConnected;
    ChildRelations[0].AcpiUid = 0;
    ChildRelations[0].ChildUid = GDISP_CHILD_UID;
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
GdispQueryChildStatus(_In_ PVOID MiniportDeviceContext, _Inout_ PDXGK_CHILD_STATUS ChildStatus, _In_ BOOLEAN NonDestructiveOnly)
{
    UNREFERENCED_PARAMETER(MiniportDeviceContext);
    UNREFERENCED_PARAMETER(NonDestructiveOnly);

    if (ChildStatus == NULL || ChildStatus->ChildUid != GDISP_CHILD_UID) {
        return STATUS_INVALID_PARAMETER;
    }
    switch (ChildStatus->Type) {
    case StatusConnection:
        ChildStatus->HotPlug.Connected = TRUE;
        return STATUS_SUCCESS;
    case StatusRotation:
        ChildStatus->Rotation.Angle = 0;
        return STATUS_SUCCESS;
    default:
        return STATUS_NOT_SUPPORTED;
    }
}

static NTSTATUS APIENTRY
GdispQueryDeviceDescriptor(_In_ PVOID MiniportDeviceContext, _In_ ULONG ChildUid, _Inout_ PDXGK_DEVICE_DESCRIPTOR DeviceDescriptor)
{
    UNREFERENCED_PARAMETER(MiniportDeviceContext);
    UNREFERENCED_PARAMETER(ChildUid);
    UNREFERENCED_PARAMETER(DeviceDescriptor);
    return STATUS_MONITOR_NO_MORE_DESCRIPTOR_DATA;
}

/* -------------------------------------------------------------------------
 * Adapter Info, Escape & Misc Display DDIs
 * ------------------------------------------------------------------------- */

static NTSTATUS APIENTRY
GdispQueryAdapterInfo(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_QUERYADAPTERINFO* pQueryAdapterInfo)
{
    PGDISP_ADAPTER adapter = (PGDISP_ADAPTER)hAdapter;

    if (adapter == NULL || pQueryAdapterInfo == NULL) {
        return STATUS_INVALID_PARAMETER;
    }

    switch (pQueryAdapterInfo->Type) {
    case DXGKQAITYPE_DRIVERCAPS: {
        DXGK_DRIVERCAPS* caps;
        if (pQueryAdapterInfo->OutputDataSize < sizeof(DXGK_DRIVERCAPS)) {
            return STATUS_BUFFER_TOO_SMALL;
        }
        caps = (DXGK_DRIVERCAPS*)pQueryAdapterInfo->pOutputData;
        RtlZeroMemory(caps, sizeof(*caps));
        caps->HighestAcceptableAddress.QuadPart = -1;
        caps->MaxPointerWidth = 64;
        caps->MaxPointerHeight = 64;
        caps->PointerCaps.Color = 0;
        caps->PointerCaps.Monochrome = 0;
        caps->SupportNonVGA = TRUE;
        caps->SupportSmoothRotation = TRUE;
        caps->WDDMVersion = DXGKDDI_WDDMv1_2;
        return STATUS_SUCCESS;
    }
    case DXGKQAITYPE_DISPLAY_DRIVERCAPS_EXTENSION: {
        if (pQueryAdapterInfo->OutputDataSize >= sizeof(DXGK_DISPLAY_DRIVERCAPS_EXTENSION)) {
            RtlZeroMemory(pQueryAdapterInfo->pOutputData, pQueryAdapterInfo->OutputDataSize);
            return STATUS_SUCCESS;
        }
        return STATUS_BUFFER_TOO_SMALL;
    }
    default:
        return STATUS_NOT_SUPPORTED;
    }
}

static NTSTATUS APIENTRY
GdispEscape(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_ESCAPE* pEscape)
{
    PGDISP_ADAPTER adapter = (PGDISP_ADAPTER)hAdapter;
    PGDISP_ESCAPE_TELEMETRY req;

    if (adapter == NULL || pEscape == NULL || pEscape->pPrivateDriverData == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    if (pEscape->PrivateDriverDataSize < sizeof(GDISP_ESCAPE_TELEMETRY)) {
        return STATUS_BUFFER_TOO_SMALL;
    }

    req = (PGDISP_ESCAPE_TELEMETRY)pEscape->pPrivateDriverData;
    if (req->Magic != GDISP_ESCAPE_MAGIC || req->Op != GDISP_ESCAPE_OP_TELEMETRY) {
        return STATUS_INVALID_PARAMETER;
    }

    GdispReadOnlyTelemetry(adapter, req);
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY GdispSetPalette(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_SETPALETTE* pSetPalette)
{
    UNREFERENCED_PARAMETER(hAdapter);
    UNREFERENCED_PARAMETER(pSetPalette);
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY GdispSetPointerPosition(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_SETPOINTERPOSITION* pSetPointerPosition)
{
    UNREFERENCED_PARAMETER(hAdapter);
    UNREFERENCED_PARAMETER(pSetPointerPosition);
    return STATUS_NOT_SUPPORTED;
}

static NTSTATUS APIENTRY GdispSetPointerShape(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_SETPOINTERSHAPE* pSetPointerShape)
{
    UNREFERENCED_PARAMETER(hAdapter);
    UNREFERENCED_PARAMETER(pSetPointerShape);
    return STATUS_NOT_SUPPORTED;
}

static NTSTATUS APIENTRY GdispCollectDbgInfo(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_COLLECTDBGINFO* pCollectDbgInfo)
{
    UNREFERENCED_PARAMETER(hAdapter);
    UNREFERENCED_PARAMETER(pCollectDbgInfo);
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY GdispGetScanLine(_In_ CONST HANDLE hAdapter, _Inout_ DXGKARG_GETSCANLINE* pGetScanLine)
{
    UNREFERENCED_PARAMETER(hAdapter);
    if (pGetScanLine == NULL) return STATUS_INVALID_PARAMETER;
    pGetScanLine->InVerticalBlank = TRUE;
    pGetScanLine->ScanLine = 0;
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY GdispQueryVidPnHWCapability(_In_ CONST HANDLE hAdapter, _Inout_ DXGKARG_QUERYVIDPNHWCAPABILITY* pArgs)
{
    UNREFERENCED_PARAMETER(hAdapter);
    if (pArgs == NULL) return STATUS_INVALID_PARAMETER;
    pArgs->VidPnHWCaps.DriverRotation = 1;
    pArgs->VidPnHWCaps.DriverScaling = 0;
    pArgs->VidPnHWCaps.DriverCloning = 0;
    pArgs->VidPnHWCaps.DriverColorConvert = 0;
    pArgs->VidPnHWCaps.DriverLinkedAdapaterOutput = 0;
    pArgs->VidPnHWCaps.DriverRemoteDisplay = 0;
    return STATUS_SUCCESS;
}

/* -------------------------------------------------------------------------
 * VidPn Negotiation & Commit Stack
 * ------------------------------------------------------------------------- */

static NTSTATUS
GdispPopulateSourceModeSet(
    _In_ PGDISP_ADAPTER Adapter,
    _In_ CONST DXGK_VIDPN_INTERFACE* VidPnIf,
    _In_ D3DKMDT_HVIDPN VidPn,
    _In_ D3DDDI_VIDEO_PRESENT_SOURCE_ID SourceId
)
{
    NTSTATUS status;
    D3DKMDT_HVIDPNSOURCEMODESET modeSet = NULL;
    CONST DXGK_VIDPNSOURCEMODESET_INTERFACE* modeSetIf = NULL;
    D3DKMDT_VIDPN_SOURCE_MODE* modeInfo = NULL;
    UINT w = Adapter->DisplayInfo.Width;
    UINT h = Adapter->DisplayInfo.Height;
    UINT i;

    status = VidPnIf->pfnCreateNewSourceModeSet(VidPn, SourceId, &modeSet, &modeSetIf);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    /* Expose native portrait (W x H) and landscape (H x W) for Windows rotation */
    for (i = 0; i < 2; i++) {
        UINT mw = (i == 0) ? w : h;
        UINT mh = (i == 0) ? h : w;

        status = modeSetIf->pfnCreateNewModeInfo(modeSet, &modeInfo);
        if (!NT_SUCCESS(status)) {
            break;
        }

        modeInfo->Type = D3DKMDT_RMT_GRAPHICS;
        modeInfo->Format.Graphics.PrimSurfSize.cx = mw;
        modeInfo->Format.Graphics.PrimSurfSize.cy = mh;
        modeInfo->Format.Graphics.VisibleRegionSize.cx = mw;
        modeInfo->Format.Graphics.VisibleRegionSize.cy = mh;
        modeInfo->Format.Graphics.Stride = mw * 4u;
        modeInfo->Format.Graphics.PixelFormat = D3DDDIFMT_A8R8G8B8;
        modeInfo->Format.Graphics.ColorBasis = D3DKMDT_CB_SRGB;
        modeInfo->Format.Graphics.PixelValueAccessMode = D3DKMDT_PVAM_DIRECT;

        status = modeSetIf->pfnAddMode(modeSet, modeInfo);
        if (!NT_SUCCESS(status)) {
            modeSetIf->pfnReleaseModeInfo(modeSet, modeInfo);
            break;
        }
    }

    if (NT_SUCCESS(status)) {
        status = VidPnIf->pfnAssignSourceModeSet(VidPn, SourceId, modeSet);
    }
    if (!NT_SUCCESS(status)) {
        VidPnIf->pfnReleaseSourceModeSet(VidPn, modeSet);
    }
    return status;
}

static NTSTATUS
GdispPopulateTargetModeSet(
    _In_ PGDISP_ADAPTER Adapter,
    _In_ CONST DXGK_VIDPN_INTERFACE* VidPnIf,
    _In_ D3DKMDT_HVIDPN VidPn,
    _In_ D3DDDI_VIDEO_PRESENT_TARGET_ID TargetId
)
{
    NTSTATUS status;
    D3DKMDT_HVIDPNTARGETMODESET modeSet = NULL;
    CONST DXGK_VIDPNTARGETMODESET_INTERFACE* modeSetIf = NULL;
    D3DKMDT_VIDPN_TARGET_MODE* modeInfo = NULL;
    UINT w = Adapter->DisplayInfo.Width;
    UINT h = Adapter->DisplayInfo.Height;

    status = VidPnIf->pfnCreateNewTargetModeSet(VidPn, TargetId, &modeSet, &modeSetIf);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    status = modeSetIf->pfnCreateNewModeInfo(modeSet, &modeInfo);
    if (NT_SUCCESS(status)) {
        modeInfo->VideoSignalInfo.VideoStandard = D3DKMDT_VSS_OTHER;
        modeInfo->VideoSignalInfo.TotalSize.cx = w;
        modeInfo->VideoSignalInfo.TotalSize.cy = h;
        modeInfo->VideoSignalInfo.ActiveSize.cx = w;
        modeInfo->VideoSignalInfo.ActiveSize.cy = h;
        modeInfo->VideoSignalInfo.VSyncFreq.Numerator = GDISP_FALLBACK_REFRESH;
        modeInfo->VideoSignalInfo.VSyncFreq.Denominator = 1;
        modeInfo->VideoSignalInfo.HSyncFreq.Numerator = GDISP_FALLBACK_REFRESH * h;
        modeInfo->VideoSignalInfo.HSyncFreq.Denominator = 1;
        modeInfo->VideoSignalInfo.PixelRate = (SIZE_T)w * (SIZE_T)h * GDISP_FALLBACK_REFRESH;
        modeInfo->VideoSignalInfo.ScanLineOrdering = D3DDDI_VSSLO_PROGRESSIVE;
        modeInfo->Preference = D3DKMDT_MP_PREFERRED;

        status = modeSetIf->pfnAddMode(modeSet, modeInfo);
        if (!NT_SUCCESS(status)) {
            modeSetIf->pfnReleaseModeInfo(modeSet, modeInfo);
        }
    }

    if (NT_SUCCESS(status)) {
        status = VidPnIf->pfnAssignTargetModeSet(VidPn, TargetId, modeSet);
    }
    if (!NT_SUCCESS(status)) {
        VidPnIf->pfnReleaseTargetModeSet(VidPn, modeSet);
    }
    return status;
}

static NTSTATUS APIENTRY
GdispIsSupportedVidPn(_In_ CONST HANDLE hAdapter, _Inout_ DXGKARG_ISSUPPORTEDVIDPN* pArgs)
{
    PGDISP_ADAPTER adapter = (PGDISP_ADAPTER)hAdapter;
    CONST DXGK_VIDPN_INTERFACE* vidPnIf = NULL;
    D3DKMDT_HVIDPNTOPOLOGY topo = NULL;
    CONST DXGK_VIDPNTOPOLOGY_INTERFACE* topoIf = NULL;
    SIZE_T numPaths = 0;
    NTSTATUS status;

    if (adapter == NULL || pArgs == NULL) return STATUS_INVALID_PARAMETER;
    pArgs->IsVidPnSupported = FALSE;

    if (pArgs->hDesiredVidPn == NULL) {
        pArgs->IsVidPnSupported = TRUE;
        return STATUS_SUCCESS;
    }

    status = adapter->DxgkInterface.DxgkCbQueryVidPnInterface(
        pArgs->hDesiredVidPn, DXGK_VIDPN_INTERFACE_VERSION_V1, &vidPnIf);
    if (!NT_SUCCESS(status)) return status;

    status = vidPnIf->pfnGetTopology(pArgs->hDesiredVidPn, &topo, &topoIf);
    if (!NT_SUCCESS(status)) return status;

    status = topoIf->pfnGetNumPaths(topo, &numPaths);
    if (!NT_SUCCESS(status)) return status;

    pArgs->IsVidPnSupported = (numPaths <= 1);
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
GdispRecommendFunctionalVidPn(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_RECOMMENDFUNCTIONALVIDPN* pArgs)
{
    PGDISP_ADAPTER adapter = (PGDISP_ADAPTER)hAdapter;
    CONST DXGK_VIDPN_INTERFACE* vidPnIf = NULL;
    D3DKMDT_HVIDPNTOPOLOGY topo = NULL;
    CONST DXGK_VIDPNTOPOLOGY_INTERFACE* topoIf = NULL;
    D3DKMDT_VIDPN_PRESENT_PATH* path = NULL;
    D3DKMDT_HVIDPNSOURCEMODESET srcSet = NULL;
    CONST DXGK_VIDPNSOURCEMODESET_INTERFACE* srcSetIf = NULL;
    D3DKMDT_HVIDPNTARGETMODESET tgtSet = NULL;
    CONST DXGK_VIDPNTARGETMODESET_INTERFACE* tgtSetIf = NULL;
    CONST D3DKMDT_VIDPN_SOURCE_MODE* firstSrc = NULL;
    CONST D3DKMDT_VIDPN_TARGET_MODE* firstTgt = NULL;
    NTSTATUS status;

    if (adapter == NULL || pArgs == NULL) return STATUS_INVALID_PARAMETER;

    status = adapter->DxgkInterface.DxgkCbQueryVidPnInterface(
        pArgs->hRecommendedFunctionalVidPn, DXGK_VIDPN_INTERFACE_VERSION_V1, &vidPnIf);
    if (!NT_SUCCESS(status)) return status;

    status = vidPnIf->pfnGetTopology(pArgs->hRecommendedFunctionalVidPn, &topo, &topoIf);
    if (!NT_SUCCESS(status)) return status;

    status = topoIf->pfnCreateNewPathInfo(topo, &path);
    if (!NT_SUCCESS(status)) return status;

    path->VidPnSourceId = 0;
    path->VidPnTargetId = GDISP_CHILD_UID;
    path->ImportanceOrdinal = D3DKMDT_VPPI_PRIMARY;
    path->ContentTransformation.Scaling = D3DKMDT_VPPS_IDENTITY;
    path->ContentTransformation.ScalingSupport.Identity = 1;
    path->ContentTransformation.Rotation = D3DKMDT_VPPR_IDENTITY;
    path->ContentTransformation.RotationSupport.Identity = 1;
    path->ContentTransformation.RotationSupport.Rotate90 = 1;
    path->ContentTransformation.RotationSupport.Rotate180 = 1;
    path->ContentTransformation.RotationSupport.Rotate270 = 1;
    path->VisibleFromActiveTLOffset.cx = 0;
    path->VisibleFromActiveTLOffset.cy = 0;
    path->VisibleFromActiveBROffset.cx = 0;
    path->VisibleFromActiveBROffset.cy = 0;
    path->VidPnTargetColorBasis = D3DKMDT_CB_SRGB;
    path->VidPnTargetColorCoeffDynamicRanges.FirstChannel = 8;
    path->VidPnTargetColorCoeffDynamicRanges.SecondChannel = 8;
    path->VidPnTargetColorCoeffDynamicRanges.ThirdChannel = 8;
    path->VidPnTargetColorCoeffDynamicRanges.FourthChannel = 0;
    path->Content = D3DKMDT_VPPC_GRAPHICS;
    path->CopyProtection.CopyProtectionType = D3DKMDT_VPPMT_NOPROTECTION;
    path->GammaRamp.Type = D3DDDI_GAMMARAMP_DEFAULT;

    status = topoIf->pfnAddPath(topo, path);
    if (!NT_SUCCESS(status)) {
        topoIf->pfnReleasePathInfo(topo, path);
        return status;
    }

    status = GdispPopulateSourceModeSet(adapter, vidPnIf, pArgs->hRecommendedFunctionalVidPn, 0);
    if (!NT_SUCCESS(status)) return status;

    status = GdispPopulateTargetModeSet(adapter, vidPnIf, pArgs->hRecommendedFunctionalVidPn, GDISP_CHILD_UID);
    if (!NT_SUCCESS(status)) return status;

    if (NT_SUCCESS(vidPnIf->pfnAcquireSourceModeSet(pArgs->hRecommendedFunctionalVidPn, 0, &srcSet, &srcSetIf))) {
        if (NT_SUCCESS(srcSetIf->pfnAcquireFirstModeInfo(srcSet, &firstSrc)) && firstSrc != NULL) {
            (VOID)srcSetIf->pfnPinMode(srcSet, firstSrc->Id);
            srcSetIf->pfnReleaseModeInfo(srcSet, firstSrc);
        }
        vidPnIf->pfnReleaseSourceModeSet(pArgs->hRecommendedFunctionalVidPn, srcSet);
    }

    if (NT_SUCCESS(vidPnIf->pfnAcquireTargetModeSet(pArgs->hRecommendedFunctionalVidPn, GDISP_CHILD_UID, &tgtSet, &tgtSetIf))) {
        if (NT_SUCCESS(tgtSetIf->pfnAcquireFirstModeInfo(tgtSet, &firstTgt)) && firstTgt != NULL) {
            (VOID)tgtSetIf->pfnPinMode(tgtSet, firstTgt->Id);
            tgtSetIf->pfnReleaseModeInfo(tgtSet, firstTgt);
        }
        vidPnIf->pfnReleaseTargetModeSet(pArgs->hRecommendedFunctionalVidPn, tgtSet);
    }

    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
GdispEnumVidPnCofuncModality(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_ENUMVIDPNCOFUNCMODALITY* pArgs)
{
    PGDISP_ADAPTER adapter = (PGDISP_ADAPTER)hAdapter;
    CONST DXGK_VIDPN_INTERFACE* vidPnIf = NULL;
    D3DKMDT_HVIDPNTOPOLOGY topo = NULL;
    CONST DXGK_VIDPNTOPOLOGY_INTERFACE* topoIf = NULL;
    CONST D3DKMDT_VIDPN_PRESENT_PATH* path = NULL;
    NTSTATUS status;

    if (adapter == NULL || pArgs == NULL) return STATUS_INVALID_PARAMETER;

    status = adapter->DxgkInterface.DxgkCbQueryVidPnInterface(
        pArgs->hConstrainingVidPn, DXGK_VIDPN_INTERFACE_VERSION_V1, &vidPnIf);
    if (!NT_SUCCESS(status)) return status;

    status = vidPnIf->pfnGetTopology(pArgs->hConstrainingVidPn, &topo, &topoIf);
    if (!NT_SUCCESS(status)) return status;

    status = topoIf->pfnAcquireFirstPathInfo(topo, &path);
    if (status == STATUS_GRAPHICS_DATASET_IS_EMPTY || path == NULL) {
        return STATUS_SUCCESS;
    }
    if (!NT_SUCCESS(status)) return status;

    while (path != NULL) {
        CONST D3DKMDT_VIDPN_PRESENT_PATH* nextPath = NULL;
        D3DKMDT_HVIDPNSOURCEMODESET srcSet = NULL;
        CONST DXGK_VIDPNSOURCEMODESET_INTERFACE* srcSetIf = NULL;
        CONST D3DKMDT_VIDPN_SOURCE_MODE* pinnedSrc = NULL;
        D3DKMDT_HVIDPNTARGETMODESET tgtSet = NULL;
        CONST DXGK_VIDPNTARGETMODESET_INTERFACE* tgtSetIf = NULL;
        CONST D3DKMDT_VIDPN_TARGET_MODE* pinnedTgt = NULL;

        if (!(pArgs->EnumPivotType == D3DKMDT_EPT_VIDPNSOURCE &&
              pArgs->EnumPivot.VidPnSourceId == path->VidPnSourceId)) {
            BOOLEAN hasPinnedSrc = FALSE;
            if (NT_SUCCESS(vidPnIf->pfnAcquireSourceModeSet(pArgs->hConstrainingVidPn, path->VidPnSourceId, &srcSet, &srcSetIf))) {
                if (NT_SUCCESS(srcSetIf->pfnAcquirePinnedModeInfo(srcSet, &pinnedSrc)) && pinnedSrc != NULL) {
                    hasPinnedSrc = TRUE;
                    srcSetIf->pfnReleaseModeInfo(srcSet, pinnedSrc);
                }
                vidPnIf->pfnReleaseSourceModeSet(pArgs->hConstrainingVidPn, srcSet);
            }
            if (!hasPinnedSrc) {
                (VOID)GdispPopulateSourceModeSet(adapter, vidPnIf, pArgs->hConstrainingVidPn, path->VidPnSourceId);
            }
        }

        if (!(pArgs->EnumPivotType == D3DKMDT_EPT_VIDPNTARGET &&
              pArgs->EnumPivot.VidPnTargetId == path->VidPnTargetId)) {
            BOOLEAN hasPinnedTgt = FALSE;
            if (NT_SUCCESS(vidPnIf->pfnAcquireTargetModeSet(pArgs->hConstrainingVidPn, path->VidPnTargetId, &tgtSet, &tgtSetIf))) {
                if (NT_SUCCESS(tgtSetIf->pfnAcquirePinnedModeInfo(tgtSet, &pinnedTgt)) && pinnedTgt != NULL) {
                    hasPinnedTgt = TRUE;
                    tgtSetIf->pfnReleaseModeInfo(tgtSet, pinnedTgt);
                }
                vidPnIf->pfnReleaseTargetModeSet(pArgs->hConstrainingVidPn, tgtSet);
            }
            if (!hasPinnedTgt) {
                (VOID)GdispPopulateTargetModeSet(adapter, vidPnIf, pArgs->hConstrainingVidPn, path->VidPnTargetId);
            }
        }

        if (pArgs->EnumPivotType != D3DKMDT_EPT_ROTATION) {
            D3DKMDT_VIDPN_PRESENT_PATH_ROTATION_SUPPORT rotSup;
            RtlZeroMemory(&rotSup, sizeof(rotSup));
            rotSup.Identity = 1;
            rotSup.Rotate90 = 1;
            rotSup.Rotate180 = 1;
            rotSup.Rotate270 = 1;
            (VOID)topoIf->pfnUpdatePathSupportInfo(topo, &(D3DKMDT_VIDPN_PRESENT_PATH){
                .VidPnSourceId = path->VidPnSourceId,
                .VidPnTargetId = path->VidPnTargetId,
                .ContentTransformation = {
                    .Scaling = path->ContentTransformation.Scaling,
                    .ScalingSupport = { .Identity = 1 },
                    .Rotation = path->ContentTransformation.Rotation,
                    .RotationSupport = rotSup
                }
            });
        }

        status = topoIf->pfnAcquireNextPathInfo(topo, path, &nextPath);
        topoIf->pfnReleasePathInfo(topo, path);
        if (status == STATUS_GRAPHICS_NO_MORE_ELEMENTS_IN_DATASET) {
            break;
        }
        path = nextPath;
    }

    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
GdispSetVidPnSourceVisibility(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_SETVIDPNSOURCEVISIBILITY* pArgs)
{
    PGDISP_ADAPTER adapter = (PGDISP_ADAPTER)hAdapter;
    if (adapter == NULL || pArgs == NULL) return STATUS_INVALID_PARAMETER;
    adapter->SourceVisible = pArgs->Visible;
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
GdispCommitVidPn(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_COMMITVIDPN* pArgs)
{
    PGDISP_ADAPTER adapter = (PGDISP_ADAPTER)hAdapter;
    CONST DXGK_VIDPN_INTERFACE* vidPnIf = NULL;
    D3DKMDT_HVIDPNTOPOLOGY topo = NULL;
    CONST DXGK_VIDPNTOPOLOGY_INTERFACE* topoIf = NULL;
    CONST D3DKMDT_VIDPN_PRESENT_PATH* path = NULL;
    NTSTATUS status;

    if (adapter == NULL || pArgs == NULL) return STATUS_INVALID_PARAMETER;
    if (pArgs->hFunctionalVidPn == NULL) {
        return STATUS_SUCCESS;
    }

    status = adapter->DxgkInterface.DxgkCbQueryVidPnInterface(
        pArgs->hFunctionalVidPn, DXGK_VIDPN_INTERFACE_VERSION_V1, &vidPnIf);
    if (!NT_SUCCESS(status)) return status;

    status = vidPnIf->pfnGetTopology(pArgs->hFunctionalVidPn, &topo, &topoIf);
    if (!NT_SUCCESS(status)) return status;

    if (NT_SUCCESS(topoIf->pfnAcquireFirstPathInfo(topo, &path)) && path != NULL) {
        D3DKMDT_VIDPN_PRESENT_PATH_ROTATION rot = path->ContentTransformation.Rotation;
        if (rot == D3DKMDT_VPPR_IDENTITY || rot == D3DKMDT_VPPR_ROTATE90 ||
            rot == D3DKMDT_VPPR_ROTATE180 || rot == D3DKMDT_VPPR_ROTATE270) {
            adapter->CurrentRotation = rot;
        } else {
            adapter->CurrentRotation = D3DKMDT_VPPR_IDENTITY;
        }
        topoIf->pfnReleasePathInfo(topo, path);
    }

    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
GdispUpdateActiveVidPnPresentPath(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_UPDATEACTIVEVIDPNPRESENTPATH* pArgs)
{
    PGDISP_ADAPTER adapter = (PGDISP_ADAPTER)hAdapter;
    if (adapter == NULL || pArgs == NULL) {
        return STATUS_INVALID_PARAMETER;
    }
    adapter->CurrentRotation = pArgs->VidPnPresentPathInfo.ContentTransformation.Rotation;
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
GdispRecommendMonitorModes(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_RECOMMENDMONITORMODES* pArgs)
{
    PGDISP_ADAPTER adapter = (PGDISP_ADAPTER)hAdapter;
    D3DKMDT_MONITOR_SOURCE_MODE* modeInfo = NULL;
    NTSTATUS status;
    UINT w, h;

    if (adapter == NULL || pArgs == NULL) return STATUS_INVALID_PARAMETER;

    w = adapter->DisplayInfo.Width;
    h = adapter->DisplayInfo.Height;

    status = pArgs->pMonitorSourceModeSetInterface->pfnCreateNewModeInfo(
        pArgs->hMonitorSourceModeSet, &modeInfo);
    if (!NT_SUCCESS(status)) return status;

    modeInfo->VideoSignalInfo.VideoStandard = D3DKMDT_VSS_OTHER;
    modeInfo->VideoSignalInfo.TotalSize.cx = w;
    modeInfo->VideoSignalInfo.TotalSize.cy = h;
    modeInfo->VideoSignalInfo.ActiveSize.cx = w;
    modeInfo->VideoSignalInfo.ActiveSize.cy = h;
    modeInfo->VideoSignalInfo.VSyncFreq.Numerator = GDISP_FALLBACK_REFRESH;
    modeInfo->VideoSignalInfo.VSyncFreq.Denominator = 1;
    modeInfo->VideoSignalInfo.HSyncFreq.Numerator = GDISP_FALLBACK_REFRESH * h;
    modeInfo->VideoSignalInfo.HSyncFreq.Denominator = 1;
    modeInfo->VideoSignalInfo.PixelRate = (SIZE_T)w * (SIZE_T)h * GDISP_FALLBACK_REFRESH;
    modeInfo->VideoSignalInfo.ScanLineOrdering = D3DDDI_VSSLO_PROGRESSIVE;
    modeInfo->ColorBasis = D3DKMDT_CB_SRGB;
    modeInfo->ColorCoeffDynamicRanges.FirstChannel = 8;
    modeInfo->ColorCoeffDynamicRanges.SecondChannel = 8;
    modeInfo->ColorCoeffDynamicRanges.ThirdChannel = 8;
    modeInfo->ColorCoeffDynamicRanges.FourthChannel = 0;
    modeInfo->Origin = D3DKMDT_MCO_DRIVER;
    modeInfo->Preference = D3DKMDT_MP_PREFERRED;

    status = pArgs->pMonitorSourceModeSetInterface->pfnAddMode(
        pArgs->hMonitorSourceModeSet, modeInfo);
    if (!NT_SUCCESS(status)) {
        pArgs->pMonitorSourceModeSetInterface->pfnReleaseModeInfo(
            pArgs->hMonitorSourceModeSet, modeInfo);
    }
    return status;
}

/* -------------------------------------------------------------------------
 * PresentDisplayOnly (Fast Dirty-Rect & Rotation Framebuffer Blitter)
 * ------------------------------------------------------------------------- */

static NTSTATUS APIENTRY
GdispPresentDisplayOnly(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_PRESENT_DISPLAYONLY* pArgs)
{
    PGDISP_ADAPTER adapter = (PGDISP_ADAPTER)hAdapter;
    const UCHAR* srcBase;
    UCHAR* dstBase;
    UINT panelW, panelH, dstPitch, bpp;
    ULONG i;
    BOOLEAN rotated;
    LONG maxW, maxH;

    if (adapter == NULL || pArgs == NULL) return STATUS_INVALID_PARAMETER;
    if (!adapter->AdapterStarted || !adapter->FramebufferMapped || adapter->FramebufferVa == NULL) {
        return STATUS_SUCCESS;
    }
    if (pArgs->pSource == NULL || pArgs->BytesPerPixel != 4) {
        return STATUS_INVALID_PARAMETER;
    }

    srcBase  = (const UCHAR*)pArgs->pSource;
    dstBase  = (UCHAR*)adapter->FramebufferVa;
    panelW   = adapter->DisplayInfo.Width;
    panelH   = adapter->DisplayInfo.Height;
    dstPitch = adapter->DisplayInfo.Pitch;
    bpp      = pArgs->BytesPerPixel;
    rotated  = (adapter->CurrentRotation == D3DKMDT_VPPR_ROTATE90 ||
                adapter->CurrentRotation == D3DKMDT_VPPR_ROTATE270);
    maxW     = (LONG)(rotated ? panelH : panelW);
    maxH     = (LONG)(rotated ? panelW : panelH);

    /* Apply moves first (only safe direct move when unrotated; if rotated, dirty rects cover) */
    if (!rotated && adapter->CurrentRotation == D3DKMDT_VPPR_IDENTITY &&
        pArgs->NumMoves > 0 && pArgs->pMoves != NULL) {
        for (i = 0; i < pArgs->NumMoves; i++) {
            const D3DKMT_MOVE_RECT* mv = &pArgs->pMoves[i];
            LONG w = mv->DestRect.right - mv->DestRect.left;
            LONG h = mv->DestRect.bottom - mv->DestRect.top;
            LONG y;
            if (w <= 0 || h <= 0) continue;
            if (mv->DestRect.top > mv->SourcePoint.y) {
                for (y = h - 1; y >= 0; y--) {
                    RtlMoveMemory(
                        dstBase + (SIZE_T)(mv->DestRect.top + y) * dstPitch + (SIZE_T)mv->DestRect.left * bpp,
                        dstBase + (SIZE_T)(mv->SourcePoint.y + y) * dstPitch + (SIZE_T)mv->SourcePoint.x * bpp,
                        (SIZE_T)w * bpp);
                }
            } else {
                for (y = 0; y < h; y++) {
                    RtlMoveMemory(
                        dstBase + (SIZE_T)(mv->DestRect.top + y) * dstPitch + (SIZE_T)mv->DestRect.left * bpp,
                        dstBase + (SIZE_T)(mv->SourcePoint.y + y) * dstPitch + (SIZE_T)mv->SourcePoint.x * bpp,
                        (SIZE_T)w * bpp);
                }
            }
        }
    }

    /* Blit dirty rects (or full frame if NumDirtyRects == 0) */
    if (pArgs->NumDirtyRects == 0 || pArgs->pDirtyRect == NULL) {
        if (adapter->CurrentRotation == D3DKMDT_VPPR_IDENTITY) {
            GdispCopyRectNoRotate(srcBase, pArgs->Pitch, dstBase, dstPitch, bpp, 0, 0, maxW, maxH);
        } else {
            GdispCopyRectRotated(srcBase, pArgs->Pitch, dstBase, dstPitch, panelW, panelH,
                adapter->CurrentRotation, 0, 0, maxW, maxH);
        }
    } else {
        for (i = 0; i < pArgs->NumDirtyRects; i++) {
            RECT r = pArgs->pDirtyRect[i];
            if (r.left < 0) r.left = 0;
            if (r.top < 0) r.top = 0;
            if (r.right > maxW) r.right = maxW;
            if (r.bottom > maxH) r.bottom = maxH;
            if (r.left >= r.right || r.top >= r.bottom) continue;

            if (adapter->CurrentRotation == D3DKMDT_VPPR_IDENTITY) {
                GdispCopyRectNoRotate(srcBase, pArgs->Pitch, dstBase, dstPitch, bpp,
                    r.left, r.top, r.right, r.bottom);
            } else {
                GdispCopyRectRotated(srcBase, pArgs->Pitch, dstBase, dstPitch, panelW, panelH,
                    adapter->CurrentRotation, r.left, r.top, r.right, r.bottom);
            }
        }
    }

    adapter->PresentCount++;
    return STATUS_SUCCESS;
}

/* -------------------------------------------------------------------------
 * Bugcheck / System Display Support
 * ------------------------------------------------------------------------- */

static NTSTATUS APIENTRY
GdispSystemDisplayEnable(
    _In_ PVOID MiniportDeviceContext,
    _In_ D3DDDI_VIDEO_PRESENT_TARGET_ID TargetId,
    _In_opt_ PDXGKARG_SYSTEM_DISPLAY_ENABLE_FLAGS Flags,
    _Out_ UINT* Width,
    _Out_ UINT* Height,
    _Out_ D3DDDIFORMAT* ColorFormat
)
{
    PGDISP_ADAPTER adapter = (PGDISP_ADAPTER)MiniportDeviceContext;
    UNREFERENCED_PARAMETER(TargetId);
    UNREFERENCED_PARAMETER(Flags);

    if (adapter == NULL || !adapter->FramebufferMapped) {
        return STATUS_UNSUCCESSFUL;
    }
    *Width = adapter->DisplayInfo.Width;
    *Height = adapter->DisplayInfo.Height;
    *ColorFormat = D3DDDIFMT_A8R8G8B8;
    adapter->CurrentRotation = D3DKMDT_VPPR_IDENTITY;
    return STATUS_SUCCESS;
}

static VOID APIENTRY
GdispSystemDisplayWrite(
    _In_ PVOID MiniportDeviceContext,
    _In_ PVOID Source,
    _In_ UINT SourceWidth,
    _In_ UINT SourceHeight,
    _In_ UINT SourceStride,
    _In_ UINT PositionX,
    _In_ UINT PositionY
)
{
    PGDISP_ADAPTER adapter = (PGDISP_ADAPTER)MiniportDeviceContext;
    UINT y;
    SIZE_T copyBytes;

    if (adapter == NULL || !adapter->FramebufferMapped ||
        adapter->FramebufferVa == NULL || Source == NULL) {
        return;
    }
    if (PositionX >= adapter->DisplayInfo.Width || PositionY >= adapter->DisplayInfo.Height) {
        return;
    }
    if (PositionX + SourceWidth > adapter->DisplayInfo.Width) {
        SourceWidth = adapter->DisplayInfo.Width - PositionX;
    }
    if (PositionY + SourceHeight > adapter->DisplayInfo.Height) {
        SourceHeight = adapter->DisplayInfo.Height - PositionY;
    }

    copyBytes = (SIZE_T)SourceWidth * 4u;
    for (y = 0; y < SourceHeight; y++) {
        const UCHAR* s = (const UCHAR*)Source + (SIZE_T)y * SourceStride;
        UCHAR* d = (UCHAR*)adapter->FramebufferVa +
                   (SIZE_T)(PositionY + y) * adapter->DisplayInfo.Pitch +
                   (SIZE_T)PositionX * 4u;
        RtlCopyMemory(d, s, copyBytes);
    }
}

/* -------------------------------------------------------------------------
 * DriverEntry
 * ------------------------------------------------------------------------- */

NTSTATUS
DriverEntry(_In_ PDRIVER_OBJECT DriverObject, _In_ PUNICODE_STRING RegistryPath)
{
    KMDDOD_INITIALIZATION_DATA initData;

    if (DriverObject == NULL || RegistryPath == NULL) {
        return STATUS_INVALID_PARAMETER;
    }

    RtlZeroMemory(&initData, sizeof(initData));
    initData.Version                                    = DXGKDDI_INTERFACE_VERSION_WIN8;
    initData.DxgkDdiAddDevice                           = GdispAddDevice;
    initData.DxgkDdiStartDevice                         = GdispStartDevice;
    initData.DxgkDdiStopDevice                          = GdispStopDevice;
    initData.DxgkDdiRemoveDevice                        = GdispRemoveDevice;
    initData.DxgkDdiDispatchIoRequest                   = GdispDispatchIoRequest;
    initData.DxgkDdiInterruptRoutine                    = GdispInterruptRoutine;
    initData.DxgkDdiDpcRoutine                          = GdispDpcRoutine;
    initData.DxgkDdiQueryChildRelations                 = GdispQueryChildRelations;
    initData.DxgkDdiQueryChildStatus                    = GdispQueryChildStatus;
    initData.DxgkDdiQueryDeviceDescriptor               = GdispQueryDeviceDescriptor;
    initData.DxgkDdiSetPowerState                       = GdispSetPowerState;
    initData.DxgkDdiNotifyAcpiEvent                     = GdispNotifyAcpiEvent;
    initData.DxgkDdiResetDevice                         = GdispResetDevice;
    initData.DxgkDdiUnload                              = GdispUnload;
    initData.DxgkDdiQueryInterface                      = GdispQueryInterface;
    initData.DxgkDdiControlEtwLogging                   = GdispControlEtwLogging;
    initData.DxgkDdiQueryAdapterInfo                    = GdispQueryAdapterInfo;
    initData.DxgkDdiSetPalette                          = GdispSetPalette;
    initData.DxgkDdiSetPointerPosition                  = GdispSetPointerPosition;
    initData.DxgkDdiSetPointerShape                     = GdispSetPointerShape;
    initData.DxgkDdiEscape                              = GdispEscape;
    initData.DxgkDdiCollectDbgInfo                      = GdispCollectDbgInfo;
    initData.DxgkDdiIsSupportedVidPn                    = GdispIsSupportedVidPn;
    initData.DxgkDdiRecommendFunctionalVidPn            = GdispRecommendFunctionalVidPn;
    initData.DxgkDdiEnumVidPnCofuncModality             = GdispEnumVidPnCofuncModality;
    initData.DxgkDdiSetVidPnSourceVisibility            = GdispSetVidPnSourceVisibility;
    initData.DxgkDdiCommitVidPn                         = GdispCommitVidPn;
    initData.DxgkDdiUpdateActiveVidPnPresentPath        = GdispUpdateActiveVidPnPresentPath;
    initData.DxgkDdiRecommendMonitorModes               = GdispRecommendMonitorModes;
    initData.DxgkDdiGetScanLine                         = GdispGetScanLine;
    initData.DxgkDdiQueryVidPnHWCapability              = GdispQueryVidPnHWCapability;
    initData.DxgkDdiPresentDisplayOnly                  = GdispPresentDisplayOnly;
    initData.DxgkDdiStopDeviceAndReleasePostDisplayOwnership = GdispStopDeviceAndReleasePostDisplayOwnership;
    initData.DxgkDdiSystemDisplayEnable                 = GdispSystemDisplayEnable;
    initData.DxgkDdiSystemDisplayWrite                  = GdispSystemDisplayWrite;

    return DxgkInitializeDisplayOnlyDriver(DriverObject, RegistryPath, &initData);
}
