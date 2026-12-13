/*++
 * Adreno710 - Qualcomm SMEM cmd-db v1 Parser & ARC/BCM Vote Decoder
 *
 * Maps 0x80860000 (128 KiB) READONLY and extracts the exact SM7435 RPMh
 * command addresses and auxiliary VLVL/BCM tables for cx.lvl, mx.lvl,
 * ebi.lvl, gfx.lvl, MC0, SH0, CN0, and ACV.
 *
 * Zero hardware writes; safe to run unconditionally on boot.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 garnet-woa contributors
 --*/
#include "a710_hw.h"

static BOOLEAN
A710IdMatches(_In_reads_(8) const UCHAR EntryId[8], _In_ const char* Name)
{
    ULONG i;
    for (i = 0; i < 8; i++) {
        UCHAR c = (UCHAR)Name[i];
        if (EntryId[i] != c) {
            return FALSE;
        }
        if (c == '\0') {
            return TRUE;
        }
    }
    return (Name[8] == '\0');
}

static VOID
A710FillArc(
    _Out_ A710_ARC_RESOURCE* Dst,
    _In_ const A710_CMDDB_ENTRY* Ent,
    _In_ const UCHAR* AuxPtr,
    _In_ ULONG AuxAvail
)
{
    ULONG n = Ent->Len / 2u;
    ULONG i;

    Dst->Found = TRUE;
    Dst->RpmhAddr = Ent->Addr;
    if (n > A710_MAX_ARC_LEVELS) n = A710_MAX_ARC_LEVELS;
    if (n * 2u > AuxAvail) n = AuxAvail / 2u;

    Dst->NumLevels = n;
    for (i = 0; i < n; i++) {
        Dst->Vlvl[i] = (USHORT)((USHORT)AuxPtr[i * 2u] | ((USHORT)AuxPtr[i * 2u + 1u] << 8));
    }
}

static VOID
A710FillBcm(
    _Out_ A710_BCM_RESOURCE* Dst,
    _In_ const A710_CMDDB_ENTRY* Ent,
    _In_ const UCHAR* AuxPtr,
    _In_ ULONG AuxAvail
)
{
    ULONG len = Ent->Len;
    if (len > sizeof(Dst->AuxData)) len = sizeof(Dst->AuxData);
    if (len > AuxAvail) len = AuxAvail;

    Dst->Found = TRUE;
    Dst->RpmhAddr = Ent->Addr;
    Dst->AuxLen = len;
    if (len > 0) {
        RtlCopyMemory(Dst->AuxData, AuxPtr, len);
    }
}

NTSTATUS
A710ParseCmdDb(_Out_ A710_CMDDB_STATE* State)
{
    PHYSICAL_ADDRESS pa;
    PVOID va;
    const A710_CMDDB_HEADER* hdr;
    const UCHAR* dataBase;
    ULONG dataMax;
    ULONG s;

    RtlZeroMemory(State, sizeof(*State));

    pa.QuadPart = A710_CMDDB_BASE;
    va = MmMapIoSpaceEx(pa, A710_CMDDB_SIZE, PAGE_READONLY);
    if (va == NULL) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    hdr = (const A710_CMDDB_HEADER*)va;
    State->Version = hdr->Version;
    State->Magic   = hdr->Magic;

    if (hdr->Magic != A710_CMDDB_MAGIC || hdr->Version != 1u) {
        MmUnmapIoSpace(va, A710_CMDDB_SIZE);
        return STATUS_DATA_ERROR;
    }

    dataBase = hdr->Data;
    dataMax  = A710_CMDDB_SIZE - (ULONG)(dataBase - (const UCHAR*)va);

    for (s = 0; s < 8; s++) {
        const A710_CMDDB_RSC_HDR* rsc = &hdr->Header[s];
        ULONG entOff;
        ULONG datOff;
        ULONG i;

        if (rsc->SlaveId == 0 || rsc->Count == 0) {
            continue;
        }
        if (rsc->SlaveId != A710_CMDDB_SLAVE_ARC && rsc->SlaveId != A710_CMDDB_SLAVE_BCM) {
            continue;
        }

        entOff = rsc->HeaderOffset;
        datOff = rsc->DataOffset;
        if (entOff >= dataMax || datOff >= dataMax) {
            continue;
        }

        for (i = 0; i < rsc->Count; i++) {
            ULONG thisOff = entOff + i * sizeof(A710_CMDDB_ENTRY);
            const A710_CMDDB_ENTRY* ent;
            ULONG auxOff;
            ULONG auxAvail;

            if (thisOff + sizeof(A710_CMDDB_ENTRY) > dataMax) {
                break;
            }
            ent = (const A710_CMDDB_ENTRY*)(dataBase + thisOff);
            auxOff = datOff + ent->Offset;
            if (auxOff > dataMax) {
                continue;
            }
            auxAvail = dataMax - auxOff;

            if (rsc->SlaveId == A710_CMDDB_SLAVE_ARC) {
                if (A710IdMatches(ent->Id, "cx.lvl")) {
                    A710FillArc(&State->Cx, ent, dataBase + auxOff, auxAvail);
                } else if (A710IdMatches(ent->Id, "mx.lvl")) {
                    A710FillArc(&State->Mx, ent, dataBase + auxOff, auxAvail);
                } else if (A710IdMatches(ent->Id, "ebi.lvl")) {
                    A710FillArc(&State->Ebi, ent, dataBase + auxOff, auxAvail);
                } else if (A710IdMatches(ent->Id, "gfx.lvl")) {
                    A710FillArc(&State->Gfx, ent, dataBase + auxOff, auxAvail);
                }
            } else if (rsc->SlaveId == A710_CMDDB_SLAVE_BCM) {
                if (A710IdMatches(ent->Id, "MC0")) {
                    A710FillBcm(&State->Mc0, ent, dataBase + auxOff, auxAvail);
                } else if (A710IdMatches(ent->Id, "SH0")) {
                    A710FillBcm(&State->Sh0, ent, dataBase + auxOff, auxAvail);
                } else if (A710IdMatches(ent->Id, "CN0")) {
                    A710FillBcm(&State->Cn0, ent, dataBase + auxOff, auxAvail);
                } else if (A710IdMatches(ent->Id, "ACV")) {
                    A710FillBcm(&State->Acv, ent, dataBase + auxOff, auxAvail);
                }
            }
        }
    }

    State->Valid = (State->Cx.Found && State->Gfx.Found);
    MmUnmapIoSpace(va, A710_CMDDB_SIZE);
    return State->Valid ? STATUS_SUCCESS : STATUS_NOT_FOUND;
}
