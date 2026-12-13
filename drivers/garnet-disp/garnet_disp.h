/*++
 * GarnetDisp - Clean-room MIT WDDM KMDOD Display-Only Driver (Route R2)
 * Target: Xiaomi Redmi Note 13 Pro 5G / POCO X6 5G (garnet, SM7435 / Adreno 710)
 *
 * Preserves UEFI GOP / SimpleFB scanout (1220x2712 @ 32bpp, 0xB8000000) with
 * full VidPn mode/rotation support, dirty-rect PresentDisplayOnly blitting,
 * BSOD SystemDisplayWrite support, and read-only GPUCC/cmd-db telemetry Escape.
 *
 * Hardware safety invariant: NEVER accesses APPS RPMh TCS registers.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 garnet-woa contributors
 --*/
#pragma once

#include <ntddk.h>
#include <dispmprt.h>

#define GDISP_POOL_TAG              'psDG'
#define GDISP_MAX_VIEWS             1
#define GDISP_MAX_CHILDREN          1
#define GDISP_CHILD_UID             0

/* Fallback UEFI SimpleFB / GOP parameters on Xiaomi garnet (garnet.dts) */
#define GDISP_FALLBACK_FB_PHYS      0xB8000000ULL
#define GDISP_FALLBACK_WIDTH        1220u
#define GDISP_FALLBACK_HEIGHT       2712u
#define GDISP_FALLBACK_BPP          4u
#define GDISP_FALLBACK_REFRESH      60u

/* Read-only SM7435 hardware telemetry addresses (verified from Scarpy19 GPU.md) */
#define GDISP_GPUCC_BASE            0x03D90000ULL
#define GDISP_GPUCC_SIZE            0x00010000u
#define GDISP_GPUCC_CX_GDSCR_OFF    0x00009108u
#define GDISP_GPUCC_CX_HWSTAT_OFF   0x0000953Cu
#define GDISP_CMDDB_BASE            0x80860000ULL
#define GDISP_CMDDB_SIZE            0x00001000u
#define GDISP_CMDDB_MAGIC           0x0C0330DBu

/* Custom read-only Escape contract for user-mode diagnostics */
#define GDISP_ESCAPE_MAGIC          0x47524E54u /* 'GRNT' */
#define GDISP_ESCAPE_OP_TELEMETRY   1u

typedef struct _GDISP_ESCAPE_TELEMETRY {
    ULONG   Magic;              /* in/out: GDISP_ESCAPE_MAGIC */
    ULONG   Op;                 /* in: GDISP_ESCAPE_OP_TELEMETRY */
    ULONG   Width;              /* out: active panel width */
    ULONG   Height;             /* out: active panel height */
    ULONG   Pitch;              /* out: bytes per scanline */
    ULONG   RefreshHz;          /* out: nominal refresh rate */
    ULONGLONG FramebufferPhys;  /* out: GOP physical base */
    ULONG   GpuccCxGdscr;       /* out: 0x03D99108 read-only snapshot */
    ULONG   GpuccCxHwStatus;    /* out: 0x03D9953C read-only snapshot */
    ULONG   CmdDbMagic;         /* out: 0x80860000[+4] read-only snapshot */
    ULONG   CmdDbVersion;       /* out: 0x80860000[+0] read-only snapshot */
    ULONG   TelemetryValid;     /* out: bit0=GPUCC, bit1=CMD_DB */
    ULONG   PresentCount;       /* out: completed PresentDisplayOnly calls */
} GDISP_ESCAPE_TELEMETRY, *PGDISP_ESCAPE_TELEMETRY;

typedef struct _GDISP_ADAPTER {
    PDEVICE_OBJECT              PhysicalDeviceObject;
    DXGKRNL_INTERFACE           DxgkInterface;
    DXGK_DEVICE_INFO            DeviceInfo;
    DXGK_DISPLAY_INFORMATION    DisplayInfo;

    PVOID                       FramebufferVa;
    SIZE_T                      FramebufferSize;
    BOOLEAN                     FramebufferMapped;
    BOOLEAN                     AdapterStarted;
    BOOLEAN                     SourceVisible;
    D3DKMDT_VIDPN_PRESENT_PATH_ROTATION CurrentRotation;
    ULONG                       PresentCount;
} GDISP_ADAPTER, *PGDISP_ADAPTER;
