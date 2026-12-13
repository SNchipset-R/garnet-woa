/*++
 * Adreno710 - GMU Firmware Loader, GPU-local RSCC/PDC Init, HFI Engine, and SQE CP Bring-Up
 *
 * Target: SM7435 / Adreno 710 (GEN7_3_0, ChipID 0x07010000)
 *
 * SAFETY BOUNDARIES:
 *   1. Strictly opt-in via registry EnableGmu3DBringup=1 (default 0 = safe GOP mode).
 *   2. Checks GPUCC CX GDSC (0x03D99108 bit 31 PWR_ON) BEFORE touching ANY
 *      KGSL/GMU/RSCC/PDC MMIO register. If CX is collapsed, aborts cleanly.
 *   3. Programs ONLY GPU-local RSCC (0x03D50000) and GPU-local PDC (0x0B270000).
 *      NEVER touches APPS RPMh TCS registers.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 garnet-woa contributors
 --*/
#include "a710_hw.h"

/* SM7435 Adreno 710 9-level OPP frequency table (kHz) */
static const ULONG g_A710OppKhz[A710_NUM_OPP_LEVELS] = {
    214000u, 315000u, 415000u, 490000u, 560000u,
    650000u, 750000u, 845000u, 940000u
};

/* GPU-local RSCC 5-word Gen7 sequencer program (from public Gen7 GMU / GPU.md) */
static const ULONG g_A710RsccSeqWords[5] = {
    0xA0E0A0E0u,
    0xA0E0A0E0u,
    0x20000000u,
    0x00000000u,
    0x00000000u
};

static __inline ULONG A710Read32(_In_ PVOID Base, _In_ ULONG Offset)
{
    return READ_REGISTER_ULONG((volatile ULONG*)((UCHAR*)Base + Offset));
}

static __inline VOID A710Write32(_In_ PVOID Base, _In_ ULONG Offset, _In_ ULONG Val)
{
    WRITE_REGISTER_ULONG((volatile ULONG*)((UCHAR*)Base + Offset), Val);
}

static VOID A710DelayUs(_In_ ULONG Microseconds)
{
    KeStallExecutionProcessor(Microseconds);
}

VOID
A710ReadGpuccSnapshot(_Inout_ PA710_ADAPTER Adapter)
{
    PHYSICAL_ADDRESS pa;
    PVOID va;

    if (Adapter->GpuccVa != NULL) {
        Adapter->GpuccGxGdscr    = A710Read32(Adapter->GpuccVa, A710_GPUCC_GX_GDSCR_OFF);
        Adapter->GpuccCxGdscr    = A710Read32(Adapter->GpuccVa, A710_GPUCC_CX_GDSCR_OFF);
        Adapter->GpuccCxHwStatus = A710Read32(Adapter->GpuccVa, A710_GPUCC_CX_HWSTAT_OFF);
        return;
    }

    pa.QuadPart = A710_GPUCC_BASE;
    va = MmMapIoSpaceEx(pa, A710_GPUCC_SIZE, PAGE_READONLY | PAGE_NOCACHE);
    if (va != NULL) {
        Adapter->GpuccGxGdscr    = A710Read32(va, A710_GPUCC_GX_GDSCR_OFF);
        Adapter->GpuccCxGdscr    = A710Read32(va, A710_GPUCC_CX_GDSCR_OFF);
        Adapter->GpuccCxHwStatus = A710Read32(va, A710_GPUCC_CX_HWSTAT_OFF);
        MmUnmapIoSpace(va, A710_GPUCC_SIZE);
    }
}

static BOOLEAN
A710QueryBringupOptIn(VOID)
{
    UNICODE_STRING keyPath;
    UNICODE_STRING valName;
    OBJECT_ATTRIBUTES oa;
    HANDLE hKey = NULL;
    UCHAR buf[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + sizeof(ULONG)];
    ULONG resultLen = 0;
    BOOLEAN enabled = FALSE;

    RtlInitUnicodeString(&keyPath,
        L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\Adreno710\\Parameters");
    RtlInitUnicodeString(&valName, L"EnableGmu3DBringup");
    InitializeObjectAttributes(&oa, &keyPath, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);

    if (NT_SUCCESS(ZwOpenKey(&hKey, KEY_READ, &oa))) {
        if (NT_SUCCESS(ZwQueryValueKey(hKey, &valName, KeyValuePartialInformation,
                buf, sizeof(buf), &resultLen))) {
            PKEY_VALUE_PARTIAL_INFORMATION info = (PKEY_VALUE_PARTIAL_INFORMATION)buf;
            if (info->Type == REG_DWORD && info->DataLength == sizeof(ULONG)) {
                ULONG v = 0;
                RtlCopyMemory(&v, info->Data, sizeof(ULONG));
                enabled = (v != 0);
            }
        }
        ZwClose(hKey);
    }
    return enabled;
}

static NTSTATUS
A710LoadFirmwareFile(
    _In_ PCWSTR NtPath,
    _Outptr_result_bytebuffer_(*OutSize) PVOID* OutBuffer,
    _Out_ PULONG OutSize
)
{
    UNICODE_STRING uPath;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK iosb;
    HANDLE hFile = NULL;
    FILE_STANDARD_INFORMATION fsi;
    PVOID buf = NULL;
    NTSTATUS status;
    LARGE_INTEGER offset;

    *OutBuffer = NULL;
    *OutSize = 0;

    RtlInitUnicodeString(&uPath, NtPath);
    InitializeObjectAttributes(&oa, &uPath, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);

    status = ZwCreateFile(&hFile, GENERIC_READ | SYNCHRONIZE, &oa, &iosb, NULL,
        FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ, FILE_OPEN,
        FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE, NULL, 0);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    status = ZwQueryInformationFile(hFile, &iosb, &fsi, sizeof(fsi), FileStandardInformation);
    if (!NT_SUCCESS(status) || fsi.EndOfFile.QuadPart <= 0 || fsi.EndOfFile.QuadPart > (2LL * 1024 * 1024)) {
        ZwClose(hFile);
        return STATUS_INVALID_IMAGE_FORMAT;
    }

    buf = ExAllocatePool2(POOL_FLAG_NON_PAGED, (SIZE_T)fsi.EndOfFile.QuadPart, A710_POOL_TAG);
    if (buf == NULL) {
        ZwClose(hFile);
        return STATUS_NO_MEMORY;
    }

    offset.QuadPart = 0;
    status = ZwReadFile(hFile, NULL, NULL, NULL, &iosb, buf, (ULONG)fsi.EndOfFile.QuadPart, &offset, NULL);
    ZwClose(hFile);

    if (!NT_SUCCESS(status) || iosb.Information != (ULONG_PTR)fsi.EndOfFile.QuadPart) {
        ExFreePoolWithTag(buf, A710_POOL_TAG);
        return NT_SUCCESS(status) ? STATUS_END_OF_FILE : status;
    }

    *OutBuffer = buf;
    *OutSize = (ULONG)fsi.EndOfFile.QuadPart;
    return STATUS_SUCCESS;
}

static NTSTATUS
A710LoadGmuTcmBlocks(_In_ PA710_ADAPTER Adapter, _In_reads_bytes_(FwSize) const UCHAR* FwData, _In_ ULONG FwSize)
{
    ULONG pos = 0;
    ULONG loadedBlocks = 0;

    while (pos + sizeof(A710_GMU_FW_BLOCK_HDR) <= FwSize) {
        const A710_GMU_FW_BLOCK_HDR* blk = (const A710_GMU_FW_BLOCK_HDR*)(FwData + pos);
        ULONG dataOff = pos + (ULONG)sizeof(A710_GMU_FW_BLOCK_HDR);
        ULONG baseTcmOff;
        ULONG tcmLimit;
        ULONG dstOff;
        ULONG w;

        if (blk->Size == 0) {
            break;
        }
        if ((blk->Size & 3u) != 0 || dataOff + blk->Size > FwSize) {
            return STATUS_INVALID_IMAGE_FORMAT;
        }

        if (blk->Type == A710_GMU_BLK_TYPE_DATA) {
            if (blk->Addr >= A710_GMU_DTCM_BASE_VA &&
                blk->Addr < (A710_GMU_DTCM_BASE_VA + A710_GMU_DTCM_SIZE)) {
                baseTcmOff = A710_GMU_DTCM_OFFSET;
                tcmLimit   = A710_GMU_DTCM_SIZE;
                dstOff     = blk->Addr - A710_GMU_DTCM_BASE_VA;
            } else if (blk->Addr < A710_GMU_ITCM_SIZE) {
                baseTcmOff = A710_GMU_ITCM_OFFSET;
                tcmLimit   = A710_GMU_ITCM_SIZE;
                dstOff     = blk->Addr;
            } else {
                pos = dataOff + blk->Size;
                continue;
            }

            if (dstOff + blk->Size > tcmLimit) {
                return STATUS_BUFFER_OVERFLOW;
            }

            for (w = 0; w < blk->Size; w += 4u) {
                ULONG dword;
                RtlCopyMemory(&dword, FwData + dataOff + w, 4u);
                A710Write32(Adapter->GmuVa, baseTcmOff + dstOff + w, dword);
            }
            loadedBlocks++;
        }

        pos = dataOff + blk->Size;
    }

    return (loadedBlocks > 0) ? STATUS_SUCCESS : STATUS_INVALID_IMAGE_FORMAT;
}

static VOID
A710ProgramGpuLocalRscc(_In_ PA710_ADAPTER Adapter)
{
    ULONG i;
    if (Adapter->RsccVa == NULL) {
        return;
    }
    /* Program 5-word Gen7 sequencer table into GPU-local RSCC (0x03D50600) */
    for (i = 0; i < 5; i++) {
        A710Write32(Adapter->RsccVa, A710_RSCC_SEQ_MEM_0_DRV0 + i * 4u, g_A710RsccSeqWords[i]);
    }
}

static NTSTATUS
A710InitHfiQueues(_Inout_ PA710_ADAPTER Adapter)
{
    PHYSICAL_ADDRESS low, high, boundary;
    A710_HFI_TABLE_HDR* tbl;
    A710_HFI_QUEUE_HDR* qhdr;
    ULONG q;
    ULONG basePa;
    ULONG qDataOffset;

    low.QuadPart = 0;
    high.QuadPart = 0xFFFFFFFFULL; /* 32-bit GMU-addressable DMA window */
    boundary.QuadPart = 0;

    Adapter->HfiMemSize = PAGE_SIZE * 8u; /* 32 KiB: table + 3 queues + log */
    Adapter->HfiMemVa = MmAllocateContiguousMemorySpecifyCache(
        Adapter->HfiMemSize, low, high, boundary, MmNonCached);
    if (Adapter->HfiMemVa == NULL) {
        return STATUS_NO_MEMORY;
    }
    Adapter->HfiMemPa = MmGetPhysicalAddress(Adapter->HfiMemVa);
    RtlZeroMemory(Adapter->HfiMemVa, Adapter->HfiMemSize);

    tbl = (A710_HFI_TABLE_HDR*)Adapter->HfiMemVa;
    tbl->Version        = 0;
    tbl->Size           = (ULONG)(sizeof(A710_HFI_TABLE_HDR) + A710_HFI_NUM_QUEUES * sizeof(A710_HFI_QUEUE_HDR));
    tbl->QueueHdrOffset = (ULONG)sizeof(A710_HFI_TABLE_HDR) / 4u;
    tbl->QueueHdrSize   = (ULONG)sizeof(A710_HFI_QUEUE_HDR) / 4u;
    tbl->NumQueues      = A710_HFI_NUM_QUEUES;
    tbl->ActiveQueues   = A710_HFI_NUM_QUEUES;

    qhdr = (A710_HFI_QUEUE_HDR*)((UCHAR*)Adapter->HfiMemVa + sizeof(A710_HFI_TABLE_HDR));
    basePa = (ULONG)Adapter->HfiMemPa.LowPart;
    qDataOffset = PAGE_SIZE;

    for (q = 0; q < A710_HFI_NUM_QUEUES; q++) {
        qhdr[q].Status    = 1u;
        qhdr[q].StartAddr = basePa + qDataOffset + q * (A710_HFI_QUEUE_SIZE_DWORDS * 4u);
        qhdr[q].Type      = q;
        qhdr[q].Size      = A710_HFI_QUEUE_SIZE_DWORDS;
        qhdr[q].ReadIndex = 0;
        qhdr[q].WriteIndex = 0;
    }

    A710Write32(Adapter->GmuVa, A710_GMU_HFI_QTBL_INFO,
        ((tbl->Size / 4u) & 0xFFFFu));
    A710Write32(Adapter->GmuVa, A710_GMU_HFI_QTBL_ADDR, basePa);
    A710Write32(Adapter->GmuVa, A710_GMU_HFI_CTRL_INIT, 1u);
    return STATUS_SUCCESS;
}

static NTSTATUS
A710HfiSendPacket(_Inout_ PA710_ADAPTER Adapter, _In_reads_(NumDwords) const ULONG* Pkt, _In_ ULONG NumDwords)
{
    A710_HFI_QUEUE_HDR* qhdr;
    ULONG* qBuf;
    ULONG widx, ridx, size, i;

    if (Adapter->HfiMemVa == NULL || NumDwords == 0 || NumDwords >= A710_HFI_QUEUE_SIZE_DWORDS) {
        return STATUS_INVALID_PARAMETER;
    }

    qhdr = (A710_HFI_QUEUE_HDR*)((UCHAR*)Adapter->HfiMemVa + sizeof(A710_HFI_TABLE_HDR));
    qBuf = (ULONG*)((UCHAR*)Adapter->HfiMemVa + PAGE_SIZE);
    size = qhdr[A710_HFI_QUEUE_CMD].Size;
    widx = qhdr[A710_HFI_QUEUE_CMD].WriteIndex;
    ridx = qhdr[A710_HFI_QUEUE_CMD].ReadIndex;

    if (((widx - ridx + size) % size) + NumDwords >= size) {
        return STATUS_DEVICE_BUSY;
    }

    for (i = 0; i < NumDwords; i++) {
        qBuf[(widx + i) % size] = Pkt[i];
    }
    KeMemoryBarrier();
    qhdr[A710_HFI_QUEUE_CMD].WriteIndex = (widx + NumDwords) % size;
    KeMemoryBarrier();

    /* Ring Host->GMU doorbell */
    A710Write32(Adapter->GmuVa, A710_GMU_HOST2GMU_INTR_SET, 1u);
    return STATUS_SUCCESS;
}

static VOID
A710SendHfiStartupTables(_Inout_ PA710_ADAPTER Adapter)
{
    /* Minimal HFI v2.1.0 PERF_TABLE + START packets referencing decoded SM7435 OPPs */
    ULONG perfPkt[4 + A710_NUM_OPP_LEVELS * 2];
    ULONG startPkt[2];
    ULONG i;

    RtlZeroMemory(perfPkt, sizeof(perfPkt));
    perfPkt[0] = (A710_HFI_MSG_PERF_TABLE & 0xFFu) | ((ULONG)(sizeof(perfPkt) / 4u) << 8);
    perfPkt[1] = A710_NUM_OPP_LEVELS;
    perfPkt[2] = Adapter->CmdDb.Gfx.Found ? Adapter->CmdDb.Gfx.RpmhAddr : 0x30050u;
    perfPkt[3] = Adapter->CmdDb.Cx.Found  ? Adapter->CmdDb.Cx.RpmhAddr  : 0x30000u;
    for (i = 0; i < A710_NUM_OPP_LEVELS; i++) {
        perfPkt[4 + i * 2]     = g_A710OppKhz[i];
        perfPkt[4 + i * 2 + 1] = (i < Adapter->CmdDb.Gfx.NumLevels) ? Adapter->CmdDb.Gfx.Vlvl[i] : (0x40u + i * 0x20u);
    }
    (VOID)A710HfiSendPacket(Adapter, perfPkt, (ULONG)(sizeof(perfPkt) / 4u));

    startPkt[0] = (A710_HFI_MSG_START & 0xFFu) | (2u << 8);
    startPkt[1] = 1u;
    (VOID)A710HfiSendPacket(Adapter, startPkt, 2u);
}

static NTSTATUS
A710InitCpAndSqe(_Inout_ PA710_ADAPTER Adapter, _In_reads_bytes_(SqeSize) const UCHAR* SqeData, _In_ ULONG SqeSize)
{
    PHYSICAL_ADDRESS low, high, boundary;

    low.QuadPart = 0;
    high.QuadPart = 0xFFFFFFFFULL;
    boundary.QuadPart = 0;

    /* Allocate CP Ringbuffer 0 (32 KiB contiguous, uncached) */
    Adapter->RbMemVa = MmAllocateContiguousMemorySpecifyCache(
        A710_RB_SIZE_BYTES, low, high, boundary, MmNonCached);
    if (Adapter->RbMemVa == NULL) {
        return STATUS_NO_MEMORY;
    }
    Adapter->RbMemPa = MmGetPhysicalAddress(Adapter->RbMemVa);
    RtlZeroMemory(Adapter->RbMemVa, A710_RB_SIZE_BYTES);
    Adapter->RbWptr = 0;

    /* Allocate contiguous buffer for a710_sqe.fw CP microcode */
    Adapter->SqeMemSize = (SqeSize + PAGE_SIZE - 1u) & ~(PAGE_SIZE - 1u);
    Adapter->SqeMemVa = MmAllocateContiguousMemorySpecifyCache(
        Adapter->SqeMemSize, low, high, boundary, MmNonCached);
    if (Adapter->SqeMemVa == NULL) {
        return STATUS_NO_MEMORY;
    }
    Adapter->SqeMemPa = MmGetPhysicalAddress(Adapter->SqeMemVa);
    RtlZeroMemory(Adapter->SqeMemVa, Adapter->SqeMemSize);
    RtlCopyMemory(Adapter->SqeMemVa, SqeData, SqeSize);

    /* Program CP SQE base + Ringbuffer 0 base & release SQE */
    A710Write32(Adapter->KgslVa, A710_REG_CP_SQE_INSTR_LO, Adapter->SqeMemPa.LowPart);
    A710Write32(Adapter->KgslVa, A710_REG_CP_SQE_INSTR_HI, (ULONG)Adapter->SqeMemPa.HighPart);
    A710Write32(Adapter->KgslVa, A710_REG_CP_RB_BASE,      Adapter->RbMemPa.LowPart);
    A710Write32(Adapter->KgslVa, A710_REG_CP_RB_BASE_HI,   (ULONG)Adapter->RbMemPa.HighPart);
    A710Write32(Adapter->KgslVa, A710_REG_CP_RB_CNTL,      0x0000000Du); /* 32 KiB ring, no-swap */
    A710Write32(Adapter->KgslVa, A710_REG_CP_RB_WPTR,      0u);
    A710Write32(Adapter->KgslVa, A710_REG_CP_SQE_CNTL,     1u); /* Start SQE */
    return STATUS_SUCCESS;
}

NTSTATUS
A710InitHardware(_Inout_ PA710_ADAPTER Adapter)
{
    PHYSICAL_ADDRESS pa;
    PVOID gmuFwBuf = NULL;
    PVOID sqeFwBuf = NULL;
    ULONG gmuFwSize = 0;
    ULONG sqeFwSize = 0;
    ULONG poll;
    NTSTATUS status;

    /* 1. Always parse SMEM cmd-db (read-only) & read GPUCC CX status (read-only) */
    (VOID)A710ParseCmdDb(&Adapter->CmdDb);
    A710ReadGpuccSnapshot(Adapter);

    /* 2. Check explicit registry opt-in (default 0 = safe GOP-only mode!) */
    Adapter->EnableGmu3DBringup = A710QueryBringupOptIn();
    if (!Adapter->EnableGmu3DBringup) {
        Adapter->GmuStage = A710_STAGE_SAFE_GOP_ONLY;
        return STATUS_SUCCESS;
    }

    /* 3. Safety check: NEVER touch KGSL/GMU MMIO if UEFI did not turn on CX GDSC */
    if ((Adapter->GpuccCxGdscr & A710_GDSCR_PWR_ON_BIT) == 0) {
        Adapter->GmuStage = A710_STAGE_CX_COLLAPSED_ABORT;
        return STATUS_SUCCESS; /* Keep display working cleanly */
    }

    if (!Adapter->CmdDb.Valid) {
        Adapter->GmuStage = A710_STAGE_CMDDB_FAILED;
        return STATUS_SUCCESS;
    }

    /* 4. Load gmu_gen70000.bin (required) and a710_sqe.fw (optional for CP) */
    status = A710LoadFirmwareFile(
        L"\\SystemRoot\\System32\\drivers\\adreno710\\gmu_gen70000.bin",
        &gmuFwBuf, &gmuFwSize);
    if (!NT_SUCCESS(status)) {
        Adapter->GmuStage = A710_STAGE_FW_MISSING;
        return STATUS_SUCCESS;
    }
    Adapter->GmuFwBytes = gmuFwSize;

    if (NT_SUCCESS(A710LoadFirmwareFile(
            L"\\SystemRoot\\System32\\drivers\\adreno710\\a710_sqe.fw",
            &sqeFwBuf, &sqeFwSize))) {
        Adapter->SqeFwBytes = sqeFwSize;
    }

    /* 5. Map ONLY GPU-local MMIO blocks (NEVER APPS RPMh!) */
    pa.QuadPart = A710_GPUCC_BASE;
    Adapter->GpuccVa = MmMapIoSpaceEx(pa, A710_GPUCC_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
    pa.QuadPart = A710_KGSL_BASE;
    Adapter->KgslVa  = MmMapIoSpaceEx(pa, A710_KGSL_SIZE,  PAGE_READWRITE | PAGE_NOCACHE);
    pa.QuadPart = A710_GMU_BASE;
    Adapter->GmuVa   = MmMapIoSpaceEx(pa, A710_GMU_SIZE,   PAGE_READWRITE | PAGE_NOCACHE);
    pa.QuadPart = A710_RSCC_BASE;
    Adapter->RsccVa  = MmMapIoSpaceEx(pa, A710_RSCC_SIZE,  PAGE_READWRITE | PAGE_NOCACHE);
    pa.QuadPart = A710_PDC_BASE;
    Adapter->PdcVa   = MmMapIoSpaceEx(pa, A710_PDC_SIZE,   PAGE_READWRITE | PAGE_NOCACHE);

    if (Adapter->KgslVa == NULL || Adapter->GmuVa == NULL || Adapter->RsccVa == NULL) {
        ExFreePoolWithTag(gmuFwBuf, A710_POOL_TAG);
        if (sqeFwBuf) ExFreePoolWithTag(sqeFwBuf, A710_POOL_TAG);
        A710ShutdownHardware(Adapter);
        return STATUS_SUCCESS;
    }

    /* 6. Hold CM3 in reset, load 4-block gmu_gen70000.bin into ITCM/DTCM */
    A710Write32(Adapter->GmuVa, A710_GMU_CM3_SYSRESET, 1u);
    status = A710LoadGmuTcmBlocks(Adapter, (const UCHAR*)gmuFwBuf, gmuFwSize);
    ExFreePoolWithTag(gmuFwBuf, A710_POOL_TAG);
    if (!NT_SUCCESS(status)) {
        if (sqeFwBuf) ExFreePoolWithTag(sqeFwBuf, A710_POOL_TAG);
        A710ShutdownHardware(Adapter);
        return STATUS_SUCCESS;
    }
    Adapter->GmuStage = A710_STAGE_FW_LOADED_TCM;

    /* 7. Program GPU-local RSCC + pre-start GMU registers (GPU.md §12) */
    A710ProgramGpuLocalRscc(Adapter);
    A710Write32(Adapter->GmuVa, A710_GMU_CM3_CFG,          0x00004052u);
    A710Write32(Adapter->GmuVa, A710_GMU_AHB_FENCE_RANGE_0, 0x800C08A0u);
    A710Write32(Adapter->GmuVa, A710_GMU_CM3_BOOT_CONFIG,  0x00000002u);
    Adapter->GmuStage = A710_STAGE_RSCC_PDC_PROGRAMMED;

    /* 8. Initialize 3-queue HFI ring & release CM3 reset */
    if (NT_SUCCESS(A710InitHfiQueues(Adapter))) {
        A710Write32(Adapter->GmuVa, A710_GMU_CM3_SYSRESET, 0u);
        for (poll = 0; poll < 200; poll++) {
            ULONG initRes = A710Read32(Adapter->GmuVa, A710_GMU_CM3_FW_INIT_RESULT);
            if (initRes == 0xBABEFACEu || (A710Read32(Adapter->GmuVa, A710_GMU_HFI_CTRL_STATUS) & 1u)) {
                Adapter->HfiAckCount++;
                Adapter->GmuStage = A710_STAGE_HFI_READY;
                A710SendHfiStartupTables(Adapter);
                break;
            }
            A710DelayUs(500);
        }
    }

    /* 9. If SQE microcode was loaded and HFI came up, initialize CP Ring 0 */
    if (sqeFwBuf != NULL) {
        if (Adapter->GmuStage == A710_STAGE_HFI_READY &&
            NT_SUCCESS(A710InitCpAndSqe(Adapter, (const UCHAR*)sqeFwBuf, sqeFwSize))) {
            Adapter->GmuStage = A710_STAGE_SQE_RUNNING;
        }
        ExFreePoolWithTag(sqeFwBuf, A710_POOL_TAG);
    }

    A710ReadGpuccSnapshot(Adapter);
    return STATUS_SUCCESS;
}

VOID
A710ShutdownHardware(_Inout_ PA710_ADAPTER Adapter)
{
    if (Adapter->GmuVa != NULL) {
        A710Write32(Adapter->GmuVa, A710_GMU_CM3_SYSRESET, 1u);
    }
    if (Adapter->SqeMemVa != NULL) {
        MmFreeContiguousMemory(Adapter->SqeMemVa);
        Adapter->SqeMemVa = NULL;
    }
    if (Adapter->RbMemVa != NULL) {
        MmFreeContiguousMemory(Adapter->RbMemVa);
        Adapter->RbMemVa = NULL;
    }
    if (Adapter->HfiMemVa != NULL) {
        MmFreeContiguousMemory(Adapter->HfiMemVa);
        Adapter->HfiMemVa = NULL;
    }
    if (Adapter->PdcVa != NULL)   { MmUnmapIoSpace(Adapter->PdcVa,   A710_PDC_SIZE);   Adapter->PdcVa = NULL; }
    if (Adapter->RsccVa != NULL)  { MmUnmapIoSpace(Adapter->RsccVa,  A710_RSCC_SIZE);  Adapter->RsccVa = NULL; }
    if (Adapter->GmuVa != NULL)   { MmUnmapIoSpace(Adapter->GmuVa,   A710_GMU_SIZE);   Adapter->GmuVa = NULL; }
    if (Adapter->KgslVa != NULL)  { MmUnmapIoSpace(Adapter->KgslVa,  A710_KGSL_SIZE);  Adapter->KgslVa = NULL; }
    if (Adapter->GpuccVa != NULL) { MmUnmapIoSpace(Adapter->GpuccVa, A710_GPUCC_SIZE); Adapter->GpuccVa = NULL; }
}

NTSTATUS
A710SubmitPm4Dwords(
    _Inout_ PA710_ADAPTER Adapter,
    _In_reads_(Count) const ULONG* Dwords,
    _In_ ULONG Count,
    _Out_ PULONG FenceOut
)
{
    ULONG i;
    ULONG* ring;
    LONG fence;

    *FenceOut = 0;
    if (Count == 0 || Count > 64) {
        return STATUS_INVALID_PARAMETER;
    }
    if (Adapter->GmuStage != A710_STAGE_SQE_RUNNING ||
        Adapter->RbMemVa == NULL || Adapter->KgslVa == NULL) {
        return STATUS_DEVICE_NOT_READY;
    }

    ring = (ULONG*)Adapter->RbMemVa;
    for (i = 0; i < Count; i++) {
        ring[Adapter->RbWptr] = Dwords[i];
        Adapter->RbWptr = (Adapter->RbWptr + 1u) % A710_RB_SIZE_DWORDS;
    }
    KeMemoryBarrier();
    A710Write32(Adapter->KgslVa, A710_REG_CP_RB_WPTR, Adapter->RbWptr);

    fence = InterlockedIncrement(&Adapter->LastSubmittedFence);
    *FenceOut = (ULONG)fence;
    return STATUS_SUCCESS;
}
