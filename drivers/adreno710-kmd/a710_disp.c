/*++
 * Adreno710 - Display Scanout, VidPn Negotiation & Bugcheck Display Module
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 garnet-woa contributors
 --*/
#include "a710_hw.h"

VOID
A710DispUnmapFramebuffer(_Inout_ PA710_ADAPTER Adapter)
{
    if (Adapter->FramebufferMapped && Adapter->FramebufferVa != NULL) {
        MmUnmapIoSpace(Adapter->FramebufferVa, Adapter->FramebufferSize);
    }
    Adapter->FramebufferVa = NULL;
    Adapter->FramebufferSize = 0;
    Adapter->FramebufferMapped = FALSE;
}

NTSTATUS
A710DispMapFramebuffer(_Inout_ PA710_ADAPTER Adapter)
{
    SIZE_T fbSize;

    A710DispUnmapFramebuffer(Adapter);

    if (Adapter->DisplayInfo.PhysicAddress.QuadPart == 0 ||
        Adapter->DisplayInfo.Height == 0 ||
        Adapter->DisplayInfo.Pitch == 0) {
        return STATUS_INVALID_PARAMETER;
    }

    fbSize = (SIZE_T)Adapter->DisplayInfo.Pitch * (SIZE_T)Adapter->DisplayInfo.Height;
    Adapter->FramebufferVa = MmMapIoSpaceEx(
        Adapter->DisplayInfo.PhysicAddress, fbSize, PAGE_READWRITE | PAGE_WRITECOMBINE);
    if (Adapter->FramebufferVa == NULL) {
        Adapter->FramebufferVa = MmMapIoSpaceEx(
            Adapter->DisplayInfo.PhysicAddress, fbSize, PAGE_READWRITE | PAGE_NOCACHE);
    }
    if (Adapter->FramebufferVa == NULL) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    Adapter->FramebufferSize = fbSize;
    Adapter->FramebufferMapped = TRUE;
    return STATUS_SUCCESS;
}

NTSTATUS APIENTRY
A710QueryChildRelations(_In_ PVOID Ctx, _Out_writes_bytes_(Size) PDXGK_CHILD_DESCRIPTOR Rel, _In_ ULONG Size)
{
    UNREFERENCED_PARAMETER(Ctx);
    if (Rel == NULL || Size < sizeof(DXGK_CHILD_DESCRIPTOR) * 2) {
        return STATUS_BUFFER_TOO_SMALL;
    }

    RtlZeroMemory(Rel, Size);
    Rel[0].ChildDeviceType = TypeVideoOutput;
    Rel[0].ChildCapabilities.Type.VideoOutput.InterfaceTechnology = D3DKMDT_VOT_INTERNAL;
    Rel[0].ChildCapabilities.Type.VideoOutput.MonitorOrientationAwareness = D3DKMDT_MOA_NONE;
    Rel[0].ChildCapabilities.Type.VideoOutput.SupportsSdtvModes = FALSE;
    Rel[0].ChildCapabilities.HpdAwareness = HpdAwarenessAlwaysConnected;
    Rel[0].AcpiUid = 0;
    Rel[0].ChildUid = A710_CHILD_UID;
    return STATUS_SUCCESS;
}

NTSTATUS APIENTRY
A710QueryChildStatus(_In_ PVOID Ctx, _Inout_ PDXGK_CHILD_STATUS Status, _In_ BOOLEAN NonDestructive)
{
    UNREFERENCED_PARAMETER(Ctx);
    UNREFERENCED_PARAMETER(NonDestructive);
    if (Status == NULL || Status->ChildUid != A710_CHILD_UID) return STATUS_INVALID_PARAMETER;

    switch (Status->Type) {
    case StatusConnection:
        Status->HotPlug.Connected = TRUE;
        return STATUS_SUCCESS;
    case StatusRotation:
        Status->Rotation.Angle = 0;
        return STATUS_SUCCESS;
    default:
        return STATUS_NOT_SUPPORTED;
    }
}

NTSTATUS APIENTRY
A710QueryDeviceDescriptor(_In_ PVOID Ctx, _In_ ULONG ChildUid, _Inout_ PDXGK_DEVICE_DESCRIPTOR Desc)
{
    UNREFERENCED_PARAMETER(Ctx);
    UNREFERENCED_PARAMETER(ChildUid);
    UNREFERENCED_PARAMETER(Desc);
    return STATUS_MONITOR_NO_MORE_DESCRIPTOR_DATA;
}

static NTSTATUS
A710AddSourceModes(
    _In_ PA710_ADAPTER Adapter,
    _In_ CONST DXGK_VIDPN_INTERFACE* VidPnIf,
    _In_ D3DKMDT_HVIDPN VidPn,
    _In_ D3DDDI_VIDEO_PRESENT_SOURCE_ID SourceId
)
{
    D3DKMDT_HVIDPNSOURCEMODESET set = NULL;
    CONST DXGK_VIDPNSOURCEMODESET_INTERFACE* setIf = NULL;
    D3DKMDT_VIDPN_SOURCE_MODE* mode = NULL;
    NTSTATUS status;
    UINT w = Adapter->DisplayInfo.Width;
    UINT h = Adapter->DisplayInfo.Height;

    status = VidPnIf->pfnCreateNewSourceModeSet(VidPn, SourceId, &set, &setIf);
    if (!NT_SUCCESS(status)) return status;

    status = setIf->pfnCreateNewModeInfo(set, &mode);
    if (NT_SUCCESS(status)) {
        mode->Type = D3DKMDT_RMT_GRAPHICS;
        mode->Format.Graphics.PrimSurfSize.cx = w;
        mode->Format.Graphics.PrimSurfSize.cy = h;
        mode->Format.Graphics.VisibleRegionSize.cx = w;
        mode->Format.Graphics.VisibleRegionSize.cy = h;
        mode->Format.Graphics.Stride = Adapter->DisplayInfo.Pitch;
        mode->Format.Graphics.PixelFormat = D3DDDIFMT_A8R8G8B8;
        mode->Format.Graphics.ColorBasis = D3DKMDT_CB_SRGB;
        mode->Format.Graphics.PixelValueAccessMode = D3DKMDT_PVAM_DIRECT;
        status = setIf->pfnAddMode(set, mode);
        if (!NT_SUCCESS(status)) {
            setIf->pfnReleaseModeInfo(set, mode);
        }
    }

    if (NT_SUCCESS(status)) {
        status = VidPnIf->pfnAssignSourceModeSet(VidPn, SourceId, set);
    }
    if (!NT_SUCCESS(status)) {
        VidPnIf->pfnReleaseSourceModeSet(VidPn, set);
    }
    return status;
}

static NTSTATUS
A710AddTargetModes(
    _In_ PA710_ADAPTER Adapter,
    _In_ CONST DXGK_VIDPN_INTERFACE* VidPnIf,
    _In_ D3DKMDT_HVIDPN VidPn,
    _In_ D3DDDI_VIDEO_PRESENT_TARGET_ID TargetId
)
{
    D3DKMDT_HVIDPNTARGETMODESET set = NULL;
    CONST DXGK_VIDPNTARGETMODESET_INTERFACE* setIf = NULL;
    D3DKMDT_VIDPN_TARGET_MODE* mode = NULL;
    NTSTATUS status;
    UINT w = Adapter->DisplayInfo.Width;
    UINT h = Adapter->DisplayInfo.Height;

    status = VidPnIf->pfnCreateNewTargetModeSet(VidPn, TargetId, &set, &setIf);
    if (!NT_SUCCESS(status)) return status;

    status = setIf->pfnCreateNewModeInfo(set, &mode);
    if (NT_SUCCESS(status)) {
        mode->VideoSignalInfo.VideoStandard = D3DKMDT_VSS_OTHER;
        mode->VideoSignalInfo.TotalSize.cx = w;
        mode->VideoSignalInfo.TotalSize.cy = h;
        mode->VideoSignalInfo.ActiveSize.cx = w;
        mode->VideoSignalInfo.ActiveSize.cy = h;
        mode->VideoSignalInfo.VSyncFreq.Numerator = A710_FALLBACK_REFRESH;
        mode->VideoSignalInfo.VSyncFreq.Denominator = 1;
        mode->VideoSignalInfo.HSyncFreq.Numerator = A710_FALLBACK_REFRESH * h;
        mode->VideoSignalInfo.HSyncFreq.Denominator = 1;
        mode->VideoSignalInfo.PixelRate = (SIZE_T)w * (SIZE_T)h * A710_FALLBACK_REFRESH;
        mode->VideoSignalInfo.ScanLineOrdering = D3DDDI_VSSLO_PROGRESSIVE;
        mode->Preference = D3DKMDT_MP_PREFERRED;
        status = setIf->pfnAddMode(set, mode);
        if (!NT_SUCCESS(status)) {
            setIf->pfnReleaseModeInfo(set, mode);
        }
    }

    if (NT_SUCCESS(status)) {
        status = VidPnIf->pfnAssignTargetModeSet(VidPn, TargetId, set);
    }
    if (!NT_SUCCESS(status)) {
        VidPnIf->pfnReleaseTargetModeSet(VidPn, set);
    }
    return status;
}

NTSTATUS APIENTRY
A710IsSupportedVidPn(_In_ CONST HANDLE hAdapter, _Inout_ DXGKARG_ISSUPPORTEDVIDPN* pArgs)
{
    PA710_ADAPTER adapter = (PA710_ADAPTER)hAdapter;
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

NTSTATUS APIENTRY
A710RecommendFunctionalVidPn(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_RECOMMENDFUNCTIONALVIDPN* pArgs)
{
    PA710_ADAPTER adapter = (PA710_ADAPTER)hAdapter;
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
    path->VidPnTargetId = A710_CHILD_UID;
    path->ImportanceOrdinal = D3DKMDT_VPPI_PRIMARY;
    path->ContentTransformation.Scaling = D3DKMDT_VPPS_IDENTITY;
    path->ContentTransformation.ScalingSupport.Identity = 1;
    path->ContentTransformation.Rotation = D3DKMDT_VPPR_IDENTITY;
    path->ContentTransformation.RotationSupport.Identity = 1;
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

    status = A710AddSourceModes(adapter, vidPnIf, pArgs->hRecommendedFunctionalVidPn, 0);
    if (!NT_SUCCESS(status)) return status;
    status = A710AddTargetModes(adapter, vidPnIf, pArgs->hRecommendedFunctionalVidPn, A710_CHILD_UID);
    if (!NT_SUCCESS(status)) return status;

    if (NT_SUCCESS(vidPnIf->pfnAcquireSourceModeSet(pArgs->hRecommendedFunctionalVidPn, 0, &srcSet, &srcSetIf))) {
        if (NT_SUCCESS(srcSetIf->pfnAcquireFirstModeInfo(srcSet, &firstSrc)) && firstSrc != NULL) {
            (VOID)srcSetIf->pfnPinMode(srcSet, firstSrc->Id);
            srcSetIf->pfnReleaseModeInfo(srcSet, firstSrc);
        }
        vidPnIf->pfnReleaseSourceModeSet(pArgs->hRecommendedFunctionalVidPn, srcSet);
    }

    if (NT_SUCCESS(vidPnIf->pfnAcquireTargetModeSet(pArgs->hRecommendedFunctionalVidPn, A710_CHILD_UID, &tgtSet, &tgtSetIf))) {
        if (NT_SUCCESS(tgtSetIf->pfnAcquireFirstModeInfo(tgtSet, &firstTgt)) && firstTgt != NULL) {
            (VOID)tgtSetIf->pfnPinMode(tgtSet, firstTgt->Id);
            tgtSetIf->pfnReleaseModeInfo(tgtSet, firstTgt);
        }
        vidPnIf->pfnReleaseTargetModeSet(pArgs->hRecommendedFunctionalVidPn, tgtSet);
    }

    return STATUS_SUCCESS;
}

NTSTATUS APIENTRY
A710EnumVidPnCofuncModality(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_ENUMVIDPNCOFUNCMODALITY* pArgs)
{
    PA710_ADAPTER adapter = (PA710_ADAPTER)hAdapter;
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
    if (status == STATUS_GRAPHICS_DATASET_IS_EMPTY || path == NULL) return STATUS_SUCCESS;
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
            BOOLEAN pinned = FALSE;
            if (NT_SUCCESS(vidPnIf->pfnAcquireSourceModeSet(pArgs->hConstrainingVidPn, path->VidPnSourceId, &srcSet, &srcSetIf))) {
                if (NT_SUCCESS(srcSetIf->pfnAcquirePinnedModeInfo(srcSet, &pinnedSrc)) && pinnedSrc != NULL) {
                    pinned = TRUE;
                    srcSetIf->pfnReleaseModeInfo(srcSet, pinnedSrc);
                }
                vidPnIf->pfnReleaseSourceModeSet(pArgs->hConstrainingVidPn, srcSet);
            }
            if (!pinned) {
                (VOID)A710AddSourceModes(adapter, vidPnIf, pArgs->hConstrainingVidPn, path->VidPnSourceId);
            }
        }

        if (!(pArgs->EnumPivotType == D3DKMDT_EPT_VIDPNTARGET &&
              pArgs->EnumPivot.VidPnTargetId == path->VidPnTargetId)) {
            BOOLEAN pinned = FALSE;
            if (NT_SUCCESS(vidPnIf->pfnAcquireTargetModeSet(pArgs->hConstrainingVidPn, path->VidPnTargetId, &tgtSet, &tgtSetIf))) {
                if (NT_SUCCESS(tgtSetIf->pfnAcquirePinnedModeInfo(tgtSet, &pinnedTgt)) && pinnedTgt != NULL) {
                    pinned = TRUE;
                    tgtSetIf->pfnReleaseModeInfo(tgtSet, pinnedTgt);
                }
                vidPnIf->pfnReleaseTargetModeSet(pArgs->hConstrainingVidPn, tgtSet);
            }
            if (!pinned) {
                (VOID)A710AddTargetModes(adapter, vidPnIf, pArgs->hConstrainingVidPn, path->VidPnTargetId);
            }
        }

        status = topoIf->pfnAcquireNextPathInfo(topo, path, &nextPath);
        topoIf->pfnReleasePathInfo(topo, path);
        if (status == STATUS_GRAPHICS_NO_MORE_ELEMENTS_IN_DATASET) break;
        path = nextPath;
    }

    return STATUS_SUCCESS;
}

NTSTATUS APIENTRY
A710SetVidPnSourceAddress(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_SETVIDPNSOURCEADDRESS* pArgs)
{
    UNREFERENCED_PARAMETER(hAdapter);
    UNREFERENCED_PARAMETER(pArgs);
    return STATUS_SUCCESS;
}

NTSTATUS APIENTRY
A710SetVidPnSourceVisibility(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_SETVIDPNSOURCEVISIBILITY* pArgs)
{
    PA710_ADAPTER adapter = (PA710_ADAPTER)hAdapter;
    if (adapter == NULL || pArgs == NULL) return STATUS_INVALID_PARAMETER;
    adapter->SourceVisible = pArgs->Visible;
    return STATUS_SUCCESS;
}

NTSTATUS APIENTRY
A710CommitVidPn(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_COMMITVIDPN* pArgs)
{
    UNREFERENCED_PARAMETER(hAdapter);
    UNREFERENCED_PARAMETER(pArgs);
    return STATUS_SUCCESS;
}

NTSTATUS APIENTRY
A710UpdateActiveVidPnPresentPath(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_UPDATEACTIVEVIDPNPRESENTPATH* pArgs)
{
    PA710_ADAPTER adapter = (PA710_ADAPTER)hAdapter;
    if (adapter == NULL || pArgs == NULL) return STATUS_INVALID_PARAMETER;
    adapter->CurrentRotation = pArgs->VidPnPresentPathInfo.ContentTransformation.Rotation;
    return STATUS_SUCCESS;
}

NTSTATUS APIENTRY
A710RecommendMonitorModes(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_RECOMMENDMONITORMODES* pArgs)
{
    PA710_ADAPTER adapter = (PA710_ADAPTER)hAdapter;
    D3DKMDT_MONITOR_SOURCE_MODE* mode = NULL;
    NTSTATUS status;
    UINT w, h;

    if (adapter == NULL || pArgs == NULL) return STATUS_INVALID_PARAMETER;
    w = adapter->DisplayInfo.Width;
    h = adapter->DisplayInfo.Height;

    status = pArgs->pMonitorSourceModeSetInterface->pfnCreateNewModeInfo(pArgs->hMonitorSourceModeSet, &mode);
    if (!NT_SUCCESS(status)) return status;

    mode->VideoSignalInfo.VideoStandard = D3DKMDT_VSS_OTHER;
    mode->VideoSignalInfo.TotalSize.cx = w;
    mode->VideoSignalInfo.TotalSize.cy = h;
    mode->VideoSignalInfo.ActiveSize.cx = w;
    mode->VideoSignalInfo.ActiveSize.cy = h;
    mode->VideoSignalInfo.VSyncFreq.Numerator = A710_FALLBACK_REFRESH;
    mode->VideoSignalInfo.VSyncFreq.Denominator = 1;
    mode->VideoSignalInfo.HSyncFreq.Numerator = A710_FALLBACK_REFRESH * h;
    mode->VideoSignalInfo.HSyncFreq.Denominator = 1;
    mode->VideoSignalInfo.PixelRate = (SIZE_T)w * (SIZE_T)h * A710_FALLBACK_REFRESH;
    mode->VideoSignalInfo.ScanLineOrdering = D3DDDI_VSSLO_PROGRESSIVE;
    mode->ColorBasis = D3DKMDT_CB_SRGB;
    mode->ColorCoeffDynamicRanges.FirstChannel = 8;
    mode->ColorCoeffDynamicRanges.SecondChannel = 8;
    mode->ColorCoeffDynamicRanges.ThirdChannel = 8;
    mode->ColorCoeffDynamicRanges.FourthChannel = 0;
    mode->Origin = D3DKMDT_MCO_DRIVER;
    mode->Preference = D3DKMDT_MP_PREFERRED;

    status = pArgs->pMonitorSourceModeSetInterface->pfnAddMode(pArgs->hMonitorSourceModeSet, mode);
    if (!NT_SUCCESS(status)) {
        pArgs->pMonitorSourceModeSetInterface->pfnReleaseModeInfo(pArgs->hMonitorSourceModeSet, mode);
    }
    return status;
}

NTSTATUS APIENTRY
A710RecommendVidPnTopology(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_RECOMMENDVIDPNTOPOLOGY* pArgs)
{
    UNREFERENCED_PARAMETER(hAdapter);
    UNREFERENCED_PARAMETER(pArgs);
    return STATUS_GRAPHICS_NO_RECOMMENDED_VIDPN_TOPOLOGY;
}

NTSTATUS APIENTRY
A710GetScanLine(_In_ CONST HANDLE hAdapter, _Inout_ DXGKARG_GETSCANLINE* pArgs)
{
    UNREFERENCED_PARAMETER(hAdapter);
    if (pArgs == NULL) return STATUS_INVALID_PARAMETER;
    pArgs->InVerticalBlank = TRUE;
    pArgs->ScanLine = 0;
    return STATUS_SUCCESS;
}

NTSTATUS APIENTRY
A710SystemDisplayEnable(
    _In_ PVOID Ctx,
    _In_ D3DDDI_VIDEO_PRESENT_TARGET_ID TargetId,
    _In_opt_ PDXGKARG_SYSTEM_DISPLAY_ENABLE_FLAGS Flags,
    _Out_ UINT* W,
    _Out_ UINT* H,
    _Out_ D3DDDIFORMAT* Fmt
)
{
    PA710_ADAPTER adapter = (PA710_ADAPTER)Ctx;
    UNREFERENCED_PARAMETER(TargetId);
    UNREFERENCED_PARAMETER(Flags);
    if (adapter == NULL || !adapter->FramebufferMapped) return STATUS_UNSUCCESSFUL;
    *W = adapter->DisplayInfo.Width;
    *H = adapter->DisplayInfo.Height;
    *Fmt = D3DDDIFMT_A8R8G8B8;
    return STATUS_SUCCESS;
}

VOID APIENTRY
A710SystemDisplayWrite(
    _In_ PVOID Ctx,
    _In_ PVOID Src,
    _In_ UINT SrcW,
    _In_ UINT SrcH,
    _In_ UINT SrcStride,
    _In_ UINT PosX,
    _In_ UINT PosY
)
{
    PA710_ADAPTER adapter = (PA710_ADAPTER)Ctx;
    UINT y;
    SIZE_T rowBytes;

    if (adapter == NULL || !adapter->FramebufferMapped || adapter->FramebufferVa == NULL || Src == NULL) {
        return;
    }
    if (PosX >= adapter->DisplayInfo.Width || PosY >= adapter->DisplayInfo.Height) return;
    if (PosX + SrcW > adapter->DisplayInfo.Width)  SrcW = adapter->DisplayInfo.Width  - PosX;
    if (PosY + SrcH > adapter->DisplayInfo.Height) SrcH = adapter->DisplayInfo.Height - PosY;

    rowBytes = (SIZE_T)SrcW * 4u;
    for (y = 0; y < SrcH; y++) {
        RtlCopyMemory(
            (UCHAR*)adapter->FramebufferVa + (SIZE_T)(PosY + y) * adapter->DisplayInfo.Pitch + (SIZE_T)PosX * 4u,
            (const UCHAR*)Src + (SIZE_T)y * SrcStride,
            rowBytes);
    }
}
