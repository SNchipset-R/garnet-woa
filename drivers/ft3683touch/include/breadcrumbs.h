// Diagnostic breadcrumbs: written to the device's "Device Parameters"
// registry key (same convention as drivers/minipep) so the user can read
// bring-up state over SSH without a debugger attached. Never gates any
// code path; a failed registry write is silently ignored.
#pragma once

#include <wdm.h>
#include <wdf.h>
#include <ftversion.h>

// Both builds. Runtime gate (behaviour, not diagnostics): reads
// HKLM\SYSTEM\CurrentControlSet\Services\Ft3683Touch\Parameters\
// FtDisableSpi (DWORD). Missing/unreadable/0 => FALSE (SPI enabled).
BOOLEAN
FtBreadcrumbIsSpiDisabled(
    IN WDFDEVICE FxDevice
);

#if FT_DIAG

VOID
FtBreadcrumbSetChipId(
    IN WDFDEVICE FxDevice,
    IN UCHAR High,
    IN UCHAR Low
);

// 1.0.8.0 chip-ID diagnostics: FtChipMode (1 normal 0x5652, 2 ROM 0x56B2,
// 0 other) and FtChipTries (number of chip-ID poll attempts) DWORDs.
VOID
FtBreadcrumbSetChipMode(
    IN WDFDEVICE FxDevice,
    IN ULONG Mode
);

VOID
FtBreadcrumbSetChipTries(
    IN WDFDEVICE FxDevice,
    IN ULONG Tries
);

// Status is written as unsigned hex NTSTATUS via WdfRegistryAssignULong.
VOID
FtBreadcrumbSetLastStatus(
    IN WDFDEVICE FxDevice,
    IN NTSTATUS Status
);

VOID
FtBreadcrumbSetSpiStatus(
    IN WDFDEVICE FxDevice,
    IN NTSTATUS Status
);

VOID
FtBreadcrumbIncrementIrqCount(
    IN WDFDEVICE FxDevice
);

VOID
FtBreadcrumbIncrementReportCount(
    IN WDFDEVICE FxDevice
);

// Stage markers: written synchronously, at PASSIVE_LEVEL, immediately
// after each bring-up step completes (success or failure) - so a crash
// or failed start still leaves the furthest-reached stage on disk.
// FtStage / FtStageName / FtStatus are overwritten on every call; only
// the last stage reached survives, which is exactly the one that matters
// when the device fails to start.
//
// Before a WDFDEVICE exists (DriverEntry), use the driver-wide Parameters
// key via WdfDriverOpenParametersRegistryKey.
VOID
FtBreadcrumbSetDriverStage(
    IN WDFDRIVER Driver,
    IN ULONG Stage,
    IN PCWSTR Name,
    IN NTSTATUS Status
);

// After WdfDeviceCreate, use the per-device Device Parameters key.
VOID
FtBreadcrumbSetDeviceStage(
    IN WDFDEVICE FxDevice,
    IN ULONG Stage,
    IN PCWSTR Name,
    IN NTSTATUS Status
);

// Per-SPI-transfer breadcrumb: stage 24 and optional Rx bytes are retained
// in device context and RAM. The heartbeat publishes them at most once/sec.
VOID
FtBreadcrumbSetSpiStage(
    IN WDFDEVICE FxDevice,
    IN BOOLEAN Submit,
    IN ULONG Ordinal,
    IN NTSTATUS Status,
    IN PUCHAR RxBytes,  // NULL allowed
    IN ULONG RxLen       // 0 if RxBytes is NULL
);

// Retain the controller-reported byte count and requested transfer length in
// the device context; the heartbeat publishes them at most once/sec.
VOID
FtBreadcrumbSetSpiTransferLengths(
    IN WDFDEVICE FxDevice,
    IN ULONG BytesTransferred,
    IN ULONG TxLen
);

// Returns the next per-device SPI transfer ordinal.
ULONG
FtBreadcrumbNextSpiOrdinal(IN WDFDEVICE FxDevice);

//
// In-RAM breadcrumb for crashdump forensics (G29). A fixed-layout,
// nonpaged global struct, magic-tagged so a RAM dump reader can find it
// by byte-scanning without symbols. Updated on every stage transition in
// addition to (not instead of) the registry writes above, since a hang
// past the point of failure may never let those registry writes be read
// back by a live OS, but a crashdump still captures this struct's last
// state in RAM.
//
// Layout (pack(1), total 60 bytes), offsets are from the struct's own
// base address - not from any fixed physical/virtual address; locate the
// struct in a dump by scanning for the 8-byte Magic pattern:
//
//   offset  size  field
//   0       8     Magic[8]      ASCII "FTBRCRMB", NOT NUL-terminated
//   8       4     Stage         ULONG, same numbering as FtStage
//   12      4     Ordinal       ULONG, SPI transfer ordinal (0 if N/A)
//   16      4     LastStatus    LONG, NTSTATUS of the last completed step
//   20      8     Cntvct        ULONG64, ARM64 CNTVCT_EL0 at last update
//   28      16    StageName[16] ASCII, NUL-padded, e.g. "SpiSubmit"
//   44      16    Rx[16]        raw SPI response bytes of the last
//                                completed transfer (zero-filled if none
//                                yet, or if the stage isn't SPI-related)
//
#define FT_BREADCRUMB_RAM_MAGIC "FTBRCRMB"

#pragma pack(push, 1)
typedef struct _FT_BREADCRUMB_RAM
{
    CHAR Magic[8];
    ULONG Stage;
    ULONG Ordinal;
    LONG LastStatus;
    ULONG64 Cntvct;
    CHAR StageName[16];
    UCHAR Rx[16];
} FT_BREADCRUMB_RAM, *PFT_BREADCRUMB_RAM;
#pragma pack(pop)

// StageNameAscii is copied, truncated to 15 chars + NUL. Cleans the
// struct's cache line(s) after writing (DC CIVAC) so a RAM-only crashdump
// (no coherent cache flush from a live OS) still observes the update.
VOID
FtBreadcrumbRamUpdate(
    IN ULONG Stage,
    IN PCSTR StageNameAscii,
    IN ULONG Ordinal,
    IN NTSTATUS Status,
    IN PUCHAR RxBytes,  // NULL allowed: leaves Rx[] as it was
    IN ULONG RxLen
);

//
// G30 diagnostic heartbeat: a second 64-B-aligned, magic-tagged nonpaged
// struct updated every 1 ms by a dedicated PASSIVE_LEVEL system thread.
// It distinguishes "thread never resumed" from "global timer/watchdog
// progress failed" in a RAM dump. Diagnostic only; no code path reads it.
//
// Layout (pack(1), total 28 bytes), offsets from the struct's own base;
// locate it in a dump by scanning for the 8-byte Magic pattern:
//
//   offset  size  field
//   0       8     Magic[8]     ASCII "FTHEARTB", NOT NUL-terminated
//   8       4     Counter      ULONG, increments once per 1 ms tick
//   12      4     LastStage    ULONG, snapshot of FTBRCRMB.Stage
//   16      8     Cntvct       ULONG64, ARM64 CNTVCT_EL0 at last update
//   24      4     CpuNumber    ULONG, KeGetCurrentProcessorNumberEx(NULL)
//
#define FT_HEARTBEAT_RAM_MAGIC "FTHEARTB"

#pragma pack(push, 1)
typedef struct _FT_HEARTBEAT_RAM
{
    CHAR Magic[8];
    ULONG Counter;
    ULONG LastStage;
    ULONG64 Cntvct;
    ULONG CpuNumber;
} FT_HEARTBEAT_RAM, *PFT_HEARTBEAT_RAM;
#pragma pack(pop)

// Starts a device-referenced heartbeat thread. It updates FTHEARTB every 1ms
// and publishes changed diagnostics no more than once per 1000ms. Stop waits
// for the thread and drops its WDFDEVICE reference before teardown.
VOID
FtHeartbeatStart(
    IN WDFDEVICE FxDevice
);

VOID
FtHeartbeatStop(
    VOID
);

//
// P6 frame capture ring: last 64 touch frames captured from the SPI work
// item and published as REG_BINARY FtFrameRing + REG_DWORD FtFrameRingIdx
// by the heartbeat thread at <=1 Hz.
//
// Entry layout (96 bytes, natural alignment, no pack pragma needed):
//   offset  size  field
//   0       8     Timestamp   ULONG64 CNTVCT_EL0 at capture
//   8       4     PointCount  ULONG   contact count from protocol header
//   12      84    Data        UCHAR[] point[1..84]: 4-byte protocol header
//                              followed by up to 10 x 8-byte contact records
//
#define FT_FRAME_RING_COUNT  64
#define FT_FRAME_DATA_SIZE   84  // FTS_TOUCH_HEADER_LENGTH + MAX_TOUCHES * FTS_TOUCH_RECORD_LENGTH

typedef struct _FT_FRAME_ENTRY {
    ULONG64 Timestamp;             // CNTVCT at capture
    ULONG   PointCount;            // contact count (0..10)
    UCHAR   Data[FT_FRAME_DATA_SIZE];  // raw received bytes
} FT_FRAME_ENTRY, *PFT_FRAME_ENTRY;   // 96 bytes

// Append one frame to the per-device ring. Called from the interrupt service
// work item (PASSIVE_LEVEL) under a spinlock. Never from the ISR.
VOID
FtFrameRingAppend(
    IN WDFDEVICE FxDevice,
    IN ULONG PointCount,
    IN PUCHAR RawData,   // &point[1], FT_FRAME_DATA_SIZE bytes
    IN ULONG DataLen
);

#else  // !FT_DIAG

// 1.0.11.0 release: diagnostics compiled out. No-op stubs keep call sites
// unchanged; args are side-effect-free so dropping them changes nothing.
// Device-context Ft* fields stay (no logic reads them).
#define FT_DIAG_NOP(...) ((void)0)
#define FtBreadcrumbSetChipId(...)             FT_DIAG_NOP()
#define FtBreadcrumbSetChipMode(...)           FT_DIAG_NOP()
#define FtBreadcrumbSetChipTries(...)          FT_DIAG_NOP()
#define FtBreadcrumbSetLastStatus(...)         FT_DIAG_NOP()
#define FtBreadcrumbSetSpiStatus(...)          FT_DIAG_NOP()
#define FtBreadcrumbIncrementIrqCount(...)     FT_DIAG_NOP()
#define FtBreadcrumbIncrementReportCount(...)  FT_DIAG_NOP()
#define FtBreadcrumbSetDriverStage(...)        FT_DIAG_NOP()
#define FtBreadcrumbSetDeviceStage(...)        FT_DIAG_NOP()
#define FtBreadcrumbSetSpiStage(...)           FT_DIAG_NOP()
#define FtBreadcrumbSetSpiTransferLengths(...) FT_DIAG_NOP()
#define FtBreadcrumbNextSpiOrdinal(...)        (0UL)
#define FtBreadcrumbRamUpdate(...)             FT_DIAG_NOP()
#define FtHeartbeatStart(...)                  FT_DIAG_NOP()
#define FtHeartbeatStop(...)                   FT_DIAG_NOP()
#define FtFrameRingAppend(...)                 FT_DIAG_NOP()

// One-time init telemetry (release only; diag keeps full Ft* set).
// PASSIVE_LEVEL. Writes FtChipId, FtFwVersion (if HaveFw), FtDriverVersion
// to Device Parameters; write failures ignored.
VOID
FtTelemetryPublishInit(
    IN WDFDEVICE FxDevice,
    IN USHORT ChipId,
    IN BOOLEAN HaveFw,
    IN UCHAR FwVersion
);

#endif  // FT_DIAG
