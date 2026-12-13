# Ft3683Touch — Windows install procedure

Status: installed and iterated on-device (1.0.0.0 through 1.0.16.0, installed 2026-11-28;
see the per-boot image history and `docs/STATUS.md` for the latest
version and result). Driver install/update runs from the running Windows
installation only (user decision); internal UFS is never written directly.
Requires the G28 ACPI `\_SB.TCH0` node (`_HID "FTTS3683"`) to already be
enumerated in Device Manager as `ACPI\FTTS3683` (expected Code 28/no driver)
before this package can bind.

Builds (1.0.11.0+): `./build.sh` = release (`/O2`, no Trace/breadcrumbs/
heartbeat; registry only `FtChipId`/`FtFwVersion`/`FtDriverVersion` once
at init) → `Ft3683Touch.sys`. `FT_DIAG=1 ./build.sh` = diag (`/Od`, full
1.0.10.1 diagnostics: §3b `Ft*` values, `FTBRCRMB`/`FTHEARTB`) →
`build/diag/Ft3683Touch.sys`. Both signed; PDB beside each `.sys`.
1.0.12.0: donor-cleanup only (renames, dead code removed), same touch
path as 1.0.11.0; no `HKLM\SYSTEM\TOUCH\Settings` read any more.
1.0.13.0 adds bounded runtime recovery and storm re-arm. 1.0.14.0 masks the
level IRQ and emits all-up around display-off/deep-sleep; display-on reset/probes
before re-arming it. It does not add S0-idle or wake-on-touch.
1.0.15.0 adds a version resource and retains Windows 10 version 1709
compatibility with KMDF 1.15. 1.0.15.1 also gates and drains deferred
post-D0 interrupt service before display-off rail-down.
1.0.16.0: all `WdfMemoryCreate` buffers `NonPagedPoolNx`. 1.0.16.1-diag (DIAG only): `FtFrameRing` capture, reader `tools/win/ft_frames.ps1`. Live-swap steps are below.
§3b telemetry needs the diag build. `FtDisableSpi` works in both.

Prerequisite: test signing + the `GARNET TEST SIGNING 2020` certificate
already imported into `LocalMachine\My`/`Root`/`TrustedPublisher` on the
device (see `drivers/minipep/INSTALL.md` §1-2 — same cert, do not repeat
the import if already done for minipep).

Run every command from one elevated PowerShell session over SSH, in the
staging directory containing `Ft3683Touch.inf`, `Ft3683Touch.sys` (signed)
and the cert files.

## 1. Build the catalog

```powershell
$cert = Get-ChildItem Cert:\LocalMachine\My |
        Where-Object { $_.Subject -eq 'CN=GARNET TEST SIGNING 2020' } |
        Select-Object -First 1

New-FileCatalog -Path C:\staging\ft3683touch -CatalogFilePath C:\staging\Ft3683Touch.cat -CatalogVersion 2.0
Set-AuthenticodeSignature -FilePath C:\staging\Ft3683Touch.cat -Certificate $cert -HashAlgorithm SHA256
Get-AuthenticodeSignature C:\staging\Ft3683Touch.cat | Format-List Status,StatusMessage
```

Stage only `Ft3683Touch.inf` and `Ft3683Touch.sys` in that folder (not the
`.cat` itself) before running `New-FileCatalog`. The `.sys` is already
embedded-signed with the same certificate on Linux
(`osslsigncode verify` reports `Signature verification: ok`).

**UNCERTAINTY**, same as minipep: `New-FileCatalog` makes a generic SHA-2
file catalog, not an `Inf2Cat` driver package catalog. PnP acceptance is
not established — if `pnputil` rejects it, stop and reassess rather than
inventing a workaround.

## 2. Install

```powershell
pnputil /add-driver C:\staging\Ft3683Touch.inf /install
pnputil /enum-devices /instanceid 'ACPI\FTTS3683*'
```

Expect Device Manager to show "FocalTech FT3683G Digitizer" under
Human Interface Devices once `mshidkmdf` binds on top. A Code 10/43 here
is informative (SPI/GPIO resources not matching, chip ID mismatch, etc.)
— read the breadcrumbs below before changing anything.

For a **live** replacement of an already-running device, do not install straight
over a running stack — PnP query-remove crashes it. The observed P1–P6 procedure:

1. Back up the bound SYS; stage INF and SYS in a fresh versioned directory and verify the remote hash.
2. Create and sign a catalog covering both files; verify its signature and run `Write-VolumeCache C`.
3. Use an ASCII/CRLF command file to run `pnputil /add-driver <inf> /install`, append output to a log, then append `EXIT=%ERRORLEVEL%` to the log. Put redirection before `echo` to avoid parsing the exit code as part of redirection.
4. Run that file as a Highest-privilege SYSTEM scheduled task; a process started from SSH dies with the session. Check `EXIT=0`, `DEVPKEY_Device_DriverVersion`, and HID children.
5. Remove only the outranked old `oemNN.inf` with `pnputil /delete-driver` (without `/uninstall`), clean up the task and staging, and run `Write-VolumeCache C`. If the stack crashes, the observed fallback was booting g8b and removing the affected package with `/delete-driver oemNN /uninstall`.

## 3. Read diagnostics over SSH

```powershell
$inst = (pnputil /enum-devices /instanceid 'ACPI\FTTS3683*' /connected |
         Select-String 'Instance ID:\s+(.+)').Matches.Groups[1].Value.Trim()
Get-ItemProperty -Path "HKLM:\SYSTEM\CurrentControlSet\Enum\$inst\Device Parameters" |
  Select-Object FtChipId,FtLastStatus,FtSpiStatus,FtIrqCount,FtReports
```

- `FtChipId` — `(High<<8)|Low` from registers `0xA3`/`0x9F`. Expect
  `0x5672` (FT3683G). Any other value (commonly `0xFFFF` if SPI never
  answered) means the chip ID poll never succeeded — check `FtSpiStatus`
  next, not touch behavior.
- `FtSpiStatus` — NTSTATUS (hex) of the most recent SPI transfer
  (`FTS_Read`/`FTS_Write`), overwritten on every chip-ID attempt and every
  touch-data read. `0` = success.
- `FtLastStatus` — NTSTATUS of the last full operation: chip-ID poll
  result during `OnPrepareHardware`, then overwritten by
  `Ft5xServiceInterrupts`'s result on every interrupt once running.
- `FtIrqCount` — number of `OnInterruptIsr` calls serviced. Zero after
  a touch means the GpioInt in the ACPI node (`TLMM 98`,
  Level/ActiveLow) is not firing — an ACPI/GPIO problem, not a driver
  one.
- `FtReports` — number of `ReportObjects` calls that successfully
  delivered a HID report. `FtIrqCount > 0` with `FtReports == 0` means
  interrupts fire but every read fails CRC/chip-ID/protocol checks (see
  `FtSpiStatus`) — check the ACPI SPI node's clock/mode (12 MHz, mode 0)
  next.

Runtime diagnostics are retained in RAM and published best-effort by the
device-referenced heartbeat at most once per 1000 ms, only when changed. The
heartbeat stops and releases its WDFDEVICE reference in ReleaseHardware; no
registry write occurs from the IRQ/SPI/report hot path.

## 3b. G29: stage/SPI breadcrumbs and recovery (1.0.2.0+)

`FtStage`/`FtStageName`/`FtStatus` are now written synchronously at every
bring-up step (driver load, device add, each PrepareHardware step, D0Entry,
reset pulse, chip-ID poll) under the same `Device Parameters` key — the
driver-load one (`FtStage=1`) is instead under
`HKLM\SYSTEM\CurrentControlSet\Services\Ft3683Touch\Parameters` (no device
exists yet). SPI stage (`FtStage=24`) and Rx data are RAM breadcrumbs; the heartbeat
publishes their latest changed values no more than once per second.

Every SPI transfer now has a 100 ms timeout (`IOCTL_SPB_FULL_DUPLEX` via
`WdfRequestSend` + `WDF_REQUEST_SEND_OPTIONS` timeout, not an unbounded
`WdfIoTargetSendIoctlSynchronously`). The chip-ID probe tries at most
twice; if it still fails, the driver goes **inert** (no further SPI I/O,
no per-IRQ retry storm) but leaves the device **started**.

Set `HKLM\SYSTEM\CurrentControlSet\Services\Ft3683Touch\Parameters\
FtDisableSpi` (DWORD) to `1` **before** the next boot to skip all SPI I/O
after the reset pulse entirely (fastest recovery if the bus itself is
suspect again); `0`/absent = normal operation.

A nonpaged, 64-byte-aligned, magic-tagged copy of the same stage/status
(`"FTBRCRMB"` + Stage + Ordinal + LastStatus + CNTVCT + StageName + Rx[16],
60 bytes, cache-cleaned via `DC CIVAC` after every update) is kept in RAM
so a crashdump still shows the last reached stage even if the hang
happens before — or instead of — the matching registry write landing.
`Rx`/registry `FtSpiRx` (REG_BINARY) hold the last SPI response's first
16 raw bytes. See `include/breadcrumbs.h` for the exact byte layout.

## 3c. Interrupt gating and storm guard (1.0.10.1)

1.0.3.0-1.0.9.0 masked the line with `WdfInterruptDisable` from
`EvtInterruptEnable` and from inside the passive ISR (storm guard, >50/s);
the ISR call self-deadlocked (1.0.9.0 dump: `StormWindowCount=51`, stage 30
never written). 1.0.10.0: no mask/unmask in any interrupt callback. The ISR
acks without SPI until the chip-ID probe sets `InterruptReady`
(`FtStage=29 InterruptEnable:Armed`; never on the inert/`FtDisableSpi`
path). Storm guard: >1000 IRQs in 1 s -> stage 30 `IrqStorm:Tripped`
(RAM), work item `OnStormDisableWorkItem` keeps the ISR gate active without
calling `WdfInterruptDisable` (stages 31/32), avoiding a concurrent
framework-disconnect race during removal.

Coordinates (1.0.10.0): chip pixels reported as-is, HID logical max
X=1219, Y=2711. No-touch (0xFF header) frames and per-point lift records
now produce finger-up reports.

Teardown (1.0.10.1): every wait bounded or on bounded work; SPB/GPIO targets
closed in ReleaseHardware (live `pnputil /add-driver /install` re-opens
them); RAM-only markers 40-51 (`FTBRCRMB`): 40 IntDisable, 41/42 D0Exit,
43-48 ReleaseHardware steps, 49 heartbeat stop, 50/51 driver cleanup.
The continuous-report timer is retired before recreation and report delivery
returns `STATUS_DEVICE_NOT_READY` if teardown already deleted it.

## 4. What this driver does NOT do

- No firmware upload: the dead FT3658U ROMBOOT loader (`ftfwupdate.c`)
  was dropped entirely, not ported. FT3683G is expected to run from its
  own on-chip flash (TianMa image already loaded by Android/bootloader).
- No writes to `0xD0`/`0x9E`/`0x8B` (gesture/diffdata/charger-mode):
  deferred as UNKNOWN-safety on FT3683G silicon until chip-ID + report
  reads are confirmed on real hardware.

## Kept builds (sha256, verified on disk 2026-11-29)
| file (`build/`) | sha256 |
|---|---|
| `Ft3683Touch-1.0.10.1.sys` | `f17432331ad9987d55ddbda0a26ef9e68dd309fe7ca44a71888004d7104c2d95` |
| `Ft3683Touch-1.0.11.0.sys` / `diag/…-1.0.11.0-diag.sys` | `94b33637fa760a9fd1579ee6cb3aabc8dbebc310095dce4eb5ed06ee8aea8882` / `8159369b97c027f42e7d11e39592d5281325797e452ef4b4f55cc4712f891d45` |
| `Ft3683Touch-1.0.12.0.sys` / diag | `885226d209bf016fb1ea42e0d031aa4830c77c9c555ac46a76e2321aa5a3aa19` / `163128015b5fd58b77b892bc4dcaa94e0020d6b230ef86f6e59d1d18f349a2af` |
| `Ft3683Touch-1.0.13.0.sys` / diag | `d80284f28977a0e3b246afbf4f526f7a896754fef98022456783a5507be1289a` / `b21b60637ed05b007bd4eab2ab420a8514327fb5cc079519994a0470a8bb4354` |
| `Ft3683Touch-1.0.14.0.sys` / diag | `42e4ccd1d125f7626a310f56543e21dd26184dd5a1bcab66e7db50842bd04046` / `ada22f74deb94f6d47ddcca948aefe229841aaede609b93094ef954c37c2598a` |
| `Ft3683Touch-1.0.15.1.sys` / diag | `aca2f913ab21d60c8669c90317bf4c00b593f2c85d848c96d863572b7b4976fd` / `1f1271a812ea20b08674fd362e7175fed1b0b22457c56b8ead41e6eff4a9df6a` |
| `Ft3683Touch-1.0.16.0.sys` (installed) / diag | `1791471dc8e9ed4279b0ec1ce10f951ef6b52110a8ec73d5e21a29fc1a76d26f` / `7ead35e5bcfad781f7b82731c4245b12cd88cce41a3509bcdd66916b6039694d` |
| `diag/Ft3683Touch.sys` (1.0.16.1-diag) / `../Ft3683Touch.sys` (rebuilt 1.0.16.0, code-identical) | `a6e39d728db2d7ed1fb61bec348644ac1882f67c306946a010cf5f0325173541` / `ea5dd95b2c563a9ca67c5eba3151b2d72610849ba0ff5a9666f1ac91ca98fcb8` |
| older kept: 1.0.4.0–1.0.10.0 | `sha256sum build/*.sys`; 1.0.8.0 `5b08fd85…`, 1.0.9.0 `ad98ac51ac5615a6c2a2b98752a5b852ebf66c512091799c0a56d171ca83308e` |

Source archives: `src-1.0.11.0` `95cbb2c5…`, `src-1.0.13.0` `da97666b66bca01cc9cc56cca38046546e018452fdb5ac8508f1d4a7b25e7986`, `src-1.0.14.0` `d16d00ec5ec7fe27719899c1585595f8b1df8cef2848ef83317de3026f72da6c`, `src-1.0.15.0` `38ac7cbde93976e92657c7dd817b2944fd3920866ec03cd80ba36e6cb020d4fc`, `src-1.0.15.1` `9ff8014054da2a11f53c19371060e4e925acdd641af4a29df49c574696f84015`, `src-1.0.16.0` `ee9639fd3fe4152cfeefbe5eafbbfa4f7df2a22965eee725127104bbdbdec7e7`, `src-1.0.16.1-diag` `cdc33acf6e406f9e22e65720a12176733581a6bff0dca1496e592bfcb3702536`. Not kept (superseded, never installed): 1.0.15.0 `78ed0c06a6f2ca71a46885edf6b14a00a03e31ebcad85395ffd96fd9a1b28bb7` / diag `2a3a54910c53cff54ebd65215e6b641e8bb8d6e26018fc28f1da937f7498e328`.
