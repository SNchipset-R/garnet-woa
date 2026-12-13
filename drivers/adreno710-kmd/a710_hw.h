/*++
 * Adreno710 - Clean-room MIT WDDM 1.2/2.x Kernel-Mode GPU Driver (Route R4)
 * Target: Qualcomm Snapdragon 7s Gen 2 (SM7435 / Netrani / parrot)
 *         Adreno 710 (GEN7_3_0, ChipID 0x07010000) on Xiaomi garnet
 *
 * Hardware map & firmware layout verified from public mainline/DT sources and
 * Scarpy19/garnet-woa GPU.md + GPU_FIRMWARE.md hardware observations.
 *
 * SAFETY INVARIANT:
 *   - GPU-local RSCC (0x03D50000) and GPU-local PDC (0x0B270000) are allowed
 *     ONLY when EnableGmu3DBringup=1 AND GPUCC CX GDSC PWR_ON is confirmed.
 *   - APPS RPMh TCS registers are STRICTLY FORBIDDEN and NEVER mapped.
 *   - Default registry configuration (EnableGmu3DBringup=0) runs in 100% safe
 *     GOP display + read-only cmd-db/GPUCC telemetry mode.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 garnet-woa contributors
 --*/
#pragma once

#include <ntddk.h>
#include <dispmprt.h>

#define A710_POOL_TAG               '017A'
#define A710_VENDOR_ID              0x5143u
#define A710_CHIP_ID                0x07010000u /* Adreno 710 / GEN7_3_0 */
#define A710_MAX_VIEWS              1
#define A710_MAX_CHILDREN           1
#define A710_CHILD_UID              0

/* Fallback UEFI GOP SimpleFB on Xiaomi garnet (garnet.dts) */
#define A710_FALLBACK_FB_PHYS       0xB8000000ULL
#define A710_FALLBACK_WIDTH         1220u
#define A710_FALLBACK_HEIGHT        2712u
#define A710_FALLBACK_REFRESH       60u

/* -------------------------------------------------------------------------
 * SM7435 / parrot Adreno 710 Physical MMIO Map (garnet.dts + GPU.md)
 * Strictly GPU-local domains ONLY — NO APPS RPMh TCS!
 * ------------------------------------------------------------------------- */
#define A710_KGSL_BASE              0x03D00000ULL
#define A710_KGSL_SIZE              0x00040000u
#define A710_GMU_AO_BASE            0x03D40000ULL
#define A710_GMU_AO_SIZE            0x00010000u
#define A710_RSCC_BASE              0x03D50000ULL /* GPU-local RSCC */
#define A710_RSCC_SIZE              0x00010000u
#define A710_CX_DBGC_BASE           0x03D61000ULL
#define A710_CX_DBGC_SIZE           0x00000800u
#define A710_GMU_BASE               0x03D68000ULL
#define A710_GMU_SIZE               0x00037000u
#define A710_GPUCC_BASE             0x03D90000ULL
#define A710_GPUCC_SIZE             0x00010000u
#define A710_SMMU_BASE              0x03DA0000ULL
#define A710_SMMU_SIZE              0x00050000u
#define A710_PDC_BASE               0x0B270000ULL /* GPU-local PDC */
#define A710_PDC_SIZE               0x00010000u
#define A710_CMDDB_BASE             0x80860000ULL /* SMEM cmd-db (RO) */
#define A710_CMDDB_SIZE             0x00020000u

/* GPUCC offsets (relative to A710_GPUCC_BASE = 0x03D90000) */
#define A710_GPUCC_GX_GDSCR_OFF     0x00009020u
#define A710_GPUCC_CX_GDSCR_OFF     0x00009108u
#define A710_GPUCC_CX_HWSTAT_OFF    0x0000953Cu
#define A710_GDSCR_PWR_ON_BIT       0x80000000u

/* KGSL / Adreno 7xx CP & RBBM byte offsets (reg_idx * 4 relative to 0x03D00000) */
#define A710_REG_RBBM_STATUS        (0x0210u * 4u)
#define A710_REG_RBBM_INT_0_STATUS  (0x0201u * 4u)
#define A710_REG_RBBM_INT_0_MASK    (0x0018u * 4u)
#define A710_REG_RBBM_INT_CLEAR_CMD (0x0037u * 4u)
#define A710_REG_RBBM_SW_RESET_CMD  (0x0011u * 4u)
#define A710_REG_RBBM_CHIP_ID       (0x0221u * 4u)
#define A710_REG_CP_RB_BASE         (0x0800u * 4u)
#define A710_REG_CP_RB_BASE_HI      (0x0801u * 4u)
#define A710_REG_CP_RB_CNTL         (0x0802u * 4u)
#define A710_REG_CP_RB_RPTR_ADDR_LO (0x0804u * 4u)
#define A710_REG_CP_RB_RPTR_ADDR_HI (0x0805u * 4u)
#define A710_REG_CP_RB_RPTR         (0x0806u * 4u)
#define A710_REG_CP_RB_WPTR         (0x0807u * 4u)
#define A710_REG_CP_SQE_CNTL        (0x0808u * 4u)
#define A710_REG_CP_SQE_INSTR_LO    (0x0830u * 4u)
#define A710_REG_CP_SQE_INSTR_HI    (0x0831u * 4u)

/* GMU offsets (relative to A710_GMU_BASE = 0x03D68000; GPU.md / gen7_gmu) */
#define A710_GMU_ITCM_OFFSET        0x00005000u /* 0x03D6D000 (16 KiB) */
#define A710_GMU_ITCM_SIZE          0x00004000u
#define A710_GMU_DTCM_OFFSET        0x00009000u /* 0x03D71000 (16 KiB) */
#define A710_GMU_DTCM_SIZE          0x00004000u
#define A710_GMU_HOST2GMU_INTR_SET  (0x0001u * 4u) /* relative to GMU CX block */
#define A710_GMU_GMU2HOST_INTR_CLR  (0x0002u * 4u)
#define A710_GMU_GMU2HOST_INTR_INFO (0x0003u * 4u)
#define A710_GMU_GMU2HOST_INTR_MASK (0x0004u * 4u)
#define A710_GMU_CM3_SYSRESET       (0x0024u * 4u)
#define A710_GMU_CM3_BOOT_CONFIG    (0x0025u * 4u)
#define A710_GMU_CM3_FW_INIT_RESULT (0x002Cu * 4u)
#define A710_GMU_CM3_CFG            (0x002Du * 4u)
#define A710_GMU_HFI_CTRL_STATUS    (0x0180u * 4u)
#define A710_GMU_HFI_QTBL_INFO      (0x0181u * 4u)
#define A710_GMU_HFI_QTBL_ADDR      (0x0182u * 4u)
#define A710_GMU_HFI_CTRL_INIT      (0x0183u * 4u)
#define A710_GMU_AHB_FENCE_RANGE_0  (0x0510u * 4u)

/* GPU-local RSCC offsets (relative to A710_RSCC_BASE = 0x03D50000) */
#define A710_RSCC_SEQ_MEM_0_DRV0    0x00000600u
#define A710_RSCC_CONTROL_REQ       0x00000004u
#define A710_RSCC_CONTROL_ACK       0x00000008u

/* SMEM cmd-db binary format (Qualcomm cmd-db v1) */
#define A710_CMDDB_MAGIC            0x0C0330DBu
#define A710_CMDDB_SLAVE_ARC        3u
#define A710_CMDDB_SLAVE_VRM        4u
#define A710_CMDDB_SLAVE_BCM        5u
#define A710_MAX_ARC_LEVELS         16u

/* GMU Firmware (gmu_gen70000.bin) block header */
#define A710_GMU_BLK_TYPE_DATA      0u
#define A710_GMU_ITCM_BASE_VA       0x00000000u
#define A710_GMU_DTCM_BASE_VA       0x10000000u

/* HFI v2.1.0 Queue & Message IDs */
#define A710_HFI_QUEUE_CMD          0u
#define A710_HFI_QUEUE_MSG          1u
#define A710_HFI_QUEUE_DBG          2u
#define A710_HFI_NUM_QUEUES         3u
#define A710_HFI_QUEUE_SIZE_DWORDS  1024u

#define A710_HFI_MSG_FW_VERSION     1u
#define A710_HFI_MSG_PERF_TABLE     4u
#define A710_HFI_MSG_BW_TABLE       3u
#define A710_HFI_MSG_START          10u
#define A710_HFI_MSG_CORE_FW_START  14u
#define A710_HFI_MSG_GX_BW_PERF     30u
#define A710_HFI_MSG_ACK            128u

/* Adreno 710 OPP frequency table (9 levels, SM7435 / garnet) */
#define A710_NUM_OPP_LEVELS         9u

/* CP Ringbuffer sizing */
#define A710_RB_SIZE_BYTES          (32u * 1024u)
#define A710_RB_SIZE_DWORDS         (A710_RB_SIZE_BYTES / 4u)

/* Custom Escape interface */
#define A710_ESCAPE_MAGIC           0x41373130u /* 'A710' */
#define A710_ESCAPE_OP_TELEMETRY    1u
#define A710_ESCAPE_OP_SUBMIT_PM4   2u

#pragma pack(push, 1)

typedef struct _A710_CMDDB_RSC_HDR {
    USHORT SlaveId;
    USHORT HeaderOffset;
    USHORT DataOffset;
    USHORT Count;
    USHORT Version;
    USHORT Reserved[3];
} A710_CMDDB_RSC_HDR;

typedef struct _A710_CMDDB_HEADER {
    ULONG              Version;
    ULONG              Magic;
    A710_CMDDB_RSC_HDR Header[8];
    ULONG              Checksum;
    ULONG              Reserved;
    UCHAR              Data[1];
} A710_CMDDB_HEADER;

typedef struct _A710_CMDDB_ENTRY {
    UCHAR  Id[8];
    ULONG  Priority[2];
    ULONG  Addr;
    USHORT Len;
    USHORT Offset;
} A710_CMDDB_ENTRY;

typedef struct _A710_GMU_FW_BLOCK_HDR {
    ULONG Addr;
    ULONG Size;
    ULONG Type;
    ULONG Value;
} A710_GMU_FW_BLOCK_HDR;

typedef struct _A710_HFI_QUEUE_HDR {
    ULONG Status;
    ULONG StartAddr;
    ULONG Type;
    ULONG Size;
    ULONG ReadIndex;
    ULONG WriteIndex;
    ULONG DropPacket;
    ULONG RxWatermark;
    ULONG TxWatermark;
    ULONG RxRequest;
    ULONG TxRequest;
    ULONG Reserved[3];
} A710_HFI_QUEUE_HDR;

typedef struct _A710_HFI_TABLE_HDR {
    ULONG Version;
    ULONG Size;
    ULONG QueueHdrOffset;
    ULONG QueueHdrSize;
    ULONG NumQueues;
    ULONG ActiveQueues;
} A710_HFI_TABLE_HDR;

#pragma pack(pop)

typedef struct _A710_ARC_RESOURCE {
    BOOLEAN Found;
    ULONG   RpmhAddr;
    ULONG   NumLevels;
    USHORT  Vlvl[A710_MAX_ARC_LEVELS];
} A710_ARC_RESOURCE;

typedef struct _A710_BCM_RESOURCE {
    BOOLEAN Found;
    ULONG   RpmhAddr;
    ULONG   AuxLen;
    UCHAR   AuxData[16];
} A710_BCM_RESOURCE;

typedef struct _A710_CMDDB_STATE {
    BOOLEAN           Valid;
    ULONG             Version;
    ULONG             Magic;
    A710_ARC_RESOURCE Cx;
    A710_ARC_RESOURCE Mx;
    A710_ARC_RESOURCE Ebi;
    A710_ARC_RESOURCE Gfx;
    A710_BCM_RESOURCE Mc0;
    A710_BCM_RESOURCE Sh0;
    A710_BCM_RESOURCE Cn0;
    A710_BCM_RESOURCE Acv;
} A710_CMDDB_STATE;

typedef enum _A710_GMU_STAGE {
    A710_STAGE_SAFE_GOP_ONLY = 0,
    A710_STAGE_CX_COLLAPSED_ABORT,
    A710_STAGE_CMDDB_FAILED,
    A710_STAGE_FW_MISSING,
    A710_STAGE_FW_LOADED_TCM,
    A710_STAGE_RSCC_PDC_PROGRAMMED,
    A710_STAGE_HFI_READY,
    A710_STAGE_SQE_RUNNING
} A710_GMU_STAGE;

typedef struct _A710_ESCAPE_TELEMETRY {
    ULONG     Magic;
    ULONG     Op;
    ULONG     ChipId;
    ULONG     BringupEnabled;
    ULONG     GmuStage;
    ULONG     GpuccCxGdscr;
    ULONG     GpuccCxHwStatus;
    ULONG     GpuccGxGdscr;
    ULONG     CmdDbValid;
    ULONG     CxRpmhAddr;
    ULONG     MxRpmhAddr;
    ULONG     GfxRpmhAddr;
    ULONG     Mc0RpmhAddr;
    ULONG     Sh0RpmhAddr;
    ULONG     GmuFwBytes;
    ULONG     SqeFwBytes;
    ULONG     HfiAckCount;
    ULONG     LastFenceSubmitted;
    ULONG     LastFenceCompleted;
    ULONG     DisplayWidth;
    ULONG     DisplayHeight;
    ULONGLONG FramebufferPhys;
} A710_ESCAPE_TELEMETRY, *PA710_ESCAPE_TELEMETRY;

typedef struct _A710_ESCAPE_SUBMIT_PM4 {
    ULONG Magic;
    ULONG Op;
    ULONG NumDwords;
    ULONG Status;
    ULONG FenceId;
    ULONG Dwords[64];
} A710_ESCAPE_SUBMIT_PM4, *PA710_ESCAPE_SUBMIT_PM4;

typedef struct _A710_ALLOCATION {
    ULONG  Tag;
    SIZE_T Size;
    ULONG  Width;
    ULONG  Height;
    ULONG  Pitch;
    ULONG  Format;
    BOOLEAN IsPrimary;
} A710_ALLOCATION, *PA710_ALLOCATION;

typedef struct _A710_DEVICE {
    PVOID  Adapter;
    HANDLE DxgkDevice;
} A710_DEVICE, *PA710_DEVICE;

typedef struct _A710_CONTEXT {
    PA710_DEVICE Device;
    ULONG        NodeOrdinal;
} A710_CONTEXT, *PA710_CONTEXT;

typedef struct _A710_ADAPTER {
    PDEVICE_OBJECT              PhysicalDeviceObject;
    DXGKRNL_INTERFACE           DxgkInterface;
    DXGK_DEVICE_INFO            DeviceInfo;
    DXGK_DISPLAY_INFORMATION    DisplayInfo;

    /* Display GOP scanout */
    PVOID                       FramebufferVa;
    SIZE_T                      FramebufferSize;
    BOOLEAN                     FramebufferMapped;
    BOOLEAN                     AdapterStarted;
    BOOLEAN                     SourceVisible;
    D3DKMDT_VIDPN_PRESENT_PATH_ROTATION CurrentRotation;

    /* Hardware MMIO views (mapped only as needed) */
    PVOID                       GpuccVa;
    PVOID                       KgslVa;
    PVOID                       GmuVa;
    PVOID                       RsccVa;
    PVOID                       PdcVa;

    /* Contiguous DMA buffers for HFI & CP Ringbuffer + SQE microcode */
    PVOID                       HfiMemVa;
    PHYSICAL_ADDRESS            HfiMemPa;
    SIZE_T                      HfiMemSize;

    PVOID                       RbMemVa;
    PHYSICAL_ADDRESS            RbMemPa;
    ULONG                       RbWptr;

    PVOID                       SqeMemVa;
    PHYSICAL_ADDRESS            SqeMemPa;
    SIZE_T                      SqeMemSize;

    /* Decoded SMEM cmd-db + GMU/SQE bring-up state */
    BOOLEAN                     EnableGmu3DBringup;
    A710_CMDDB_STATE            CmdDb;
    A710_GMU_STAGE              GmuStage;
    ULONG                       GpuccCxGdscr;
    ULONG                       GpuccCxHwStatus;
    ULONG                       GpuccGxGdscr;
    ULONG                       GmuFwBytes;
    ULONG                       SqeFwBytes;
    ULONG                       HfiAckCount;

    /* Fence tracking */
    volatile LONG               LastSubmittedFence;
    volatile LONG               LastCompletedFence;
    BOOLEAN                     VsyncEnabled;
} A710_ADAPTER, *PA710_ADAPTER;

/* Module prototypes */
NTSTATUS A710ParseCmdDb(_Out_ A710_CMDDB_STATE* State);
VOID     A710ReadGpuccSnapshot(_Inout_ PA710_ADAPTER Adapter);
NTSTATUS A710InitHardware(_Inout_ PA710_ADAPTER Adapter);
VOID     A710ShutdownHardware(_Inout_ PA710_ADAPTER Adapter);
NTSTATUS A710SubmitPm4Dwords(_Inout_ PA710_ADAPTER Adapter, _In_reads_(Count) const ULONG* Dwords, _In_ ULONG Count, _Out_ PULONG FenceOut);

/* Display & VidPn module (a710_disp.c) */
NTSTATUS A710DispMapFramebuffer(_Inout_ PA710_ADAPTER Adapter);
VOID     A710DispUnmapFramebuffer(_Inout_ PA710_ADAPTER Adapter);
NTSTATUS APIENTRY A710QueryChildRelations(_In_ PVOID Ctx, _Out_writes_bytes_(Size) PDXGK_CHILD_DESCRIPTOR Rel, _In_ ULONG Size);
NTSTATUS APIENTRY A710QueryChildStatus(_In_ PVOID Ctx, _Inout_ PDXGK_CHILD_STATUS Status, _In_ BOOLEAN NonDestructive);
NTSTATUS APIENTRY A710QueryDeviceDescriptor(_In_ PVOID Ctx, _In_ ULONG ChildUid, _Inout_ PDXGK_DEVICE_DESCRIPTOR Desc);
NTSTATUS APIENTRY A710IsSupportedVidPn(_In_ CONST HANDLE hAdapter, _Inout_ DXGKARG_ISSUPPORTEDVIDPN* pArgs);
NTSTATUS APIENTRY A710RecommendFunctionalVidPn(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_RECOMMENDFUNCTIONALVIDPN* pArgs);
NTSTATUS APIENTRY A710EnumVidPnCofuncModality(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_ENUMVIDPNCOFUNCMODALITY* pArgs);
NTSTATUS APIENTRY A710SetVidPnSourceAddress(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_SETVIDPNSOURCEADDRESS* pArgs);
NTSTATUS APIENTRY A710SetVidPnSourceVisibility(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_SETVIDPNSOURCEVISIBILITY* pArgs);
NTSTATUS APIENTRY A710CommitVidPn(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_COMMITVIDPN* pArgs);
NTSTATUS APIENTRY A710UpdateActiveVidPnPresentPath(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_UPDATEACTIVEVIDPNPRESENTPATH* pArgs);
NTSTATUS APIENTRY A710RecommendMonitorModes(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_RECOMMENDMONITORMODES* pArgs);
NTSTATUS APIENTRY A710RecommendVidPnTopology(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_RECOMMENDVIDPNTOPOLOGY* pArgs);
NTSTATUS APIENTRY A710GetScanLine(_In_ CONST HANDLE hAdapter, _Inout_ DXGKARG_GETSCANLINE* pArgs);
NTSTATUS APIENTRY A710SystemDisplayEnable(_In_ PVOID Ctx, _In_ D3DDDI_VIDEO_PRESENT_TARGET_ID TargetId, _In_opt_ PDXGKARG_SYSTEM_DISPLAY_ENABLE_FLAGS Flags, _Out_ UINT* W, _Out_ UINT* H, _Out_ D3DDDIFORMAT* Fmt);
VOID     APIENTRY A710SystemDisplayWrite(_In_ PVOID Ctx, _In_ PVOID Src, _In_ UINT SrcW, _In_ UINT SrcH, _In_ UINT SrcStride, _In_ UINT PosX, _In_ UINT PosY);
