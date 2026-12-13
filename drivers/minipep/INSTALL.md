# garnetminipep — Windows install procedure

Status: these steps have been **executed on-device** (G26 onward; see
the per-boot image history). Internal UFS and the external USB are
still never written directly — all the steps below (`bcdedit`, cert-store
imports, `pnputil`, registry writes, catalog creation) run **from the running
Windows installation only**, per user decision: Windows is modified only from
Windows. Test-signing is **ON** on the device (see `docs/STATUS.md`).

v1 (`DriverVer=0.2.0.0`) adds a DPM-only PoFx PEP plugin in the same SYS. It is
an **experiment**, not proof of SPI transfers or a Windows desktop. It registers
with `PoFxRegisterPluginEx(Flags=0)` in `DriverEntry`, accepts only device IDs
containing `QCOM0C0E` (case-insensitive), and exposes one discrete frequency
set in Hz. BSRC_SPI.bin `\_SB.SP12` lists `DISCOVERABLE_PSTATE` for
`gcc_qupv3_wrap1_s3_clk` but no numeric PSTATE table, so the nine rates are the
task's candidate list (7.3728, 14.7456, 19.2, 29.4912, 32, 48, 64, 96, 100 MHz),
not BSRC-derived values. Index 1 (14.7456 MHz, left on by UEFI) is reported as
current; other rates are failed explicitly, never faked. No hardware is touched.

Build from a clean clone with the prerequisites in
[`docs/informes/KMDF_TOOLCHAIN.md`](../../docs/informes/KMDF_TOOLCHAIN.md);
`build.sh` produces an unsigned SYS. Never use or expect private artifacts or
the author's certificate.

Run elevated PowerShell on the running Windows installation:

```powershell
bcdedit /set testsigning on
$cert = New-SelfSignedCertificate -Type CodeSigningCert -Subject 'CN=Garnet miniPEP Test' -CertStoreLocation Cert:\LocalMachine\My
Export-Certificate -Cert $cert -FilePath C:\staging\GarnetMinipepTest.cer
Import-Certificate -FilePath C:\staging\GarnetMinipepTest.cer -CertStoreLocation Cert:\LocalMachine\Root
Import-Certificate -FilePath C:\staging\GarnetMinipepTest.cer -CertStoreLocation Cert:\LocalMachine\TrustedPublisher
# Copy minipep.inf and minipep-unsigned.sys from your build into C:\staging\minipep
Set-AuthenticodeSignature -FilePath C:\staging\minipep\minipep-unsigned.sys -Certificate $cert -HashAlgorithm SHA256
Rename-Item C:\staging\minipep\minipep-unsigned.sys minipep.sys
New-FileCatalog -Path C:\staging\minipep -CatalogFilePath C:\staging\minipep.cat -CatalogVersion 2.0
signtool sign /fd SHA256 /a /s My /sha1 $($cert.Thumbprint) C:\staging\minipep.cat
Move-Item -Force C:\staging\minipep.cat C:\staging\minipep\
```

Secure Boot must be off. HVCI compatibility with a test-signed boot-start
driver is unverified; reboot after enabling test-signing. The device RTC can
lag real time: certificate validity must cover the device's current date.

## Catalog acceptance

The catalog is generated over a folder holding only `minipep.sys` and
`minipep.inf`, signed, then moved next to the INF (commands above). Check it:

```powershell
Get-AuthenticodeSignature C:\staging\minipep\minipep.cat | Format-List Status,StatusMessage
```

Sign the SYS with the same certificate before catalog generation. `signtool`
is part of the Windows SDK.

**UNCERTAINTY:** `New-FileCatalog` produces a generic SHA-2 file catalog, not
an `Inf2Cat` driver package catalog. PnP acceptance is **not established**.
`Inf2Cat.exe` only ships as an x86 Windows binary in the WDK NuGet package;
there is no verified Linux fallback. If `pnputil` rejects the catalog, do not
invent a workaround — stop and reassess.

## 4. Install

```powershell
pnputil /add-driver C:\staging\minipep\minipep.inf /install
pnputil /enum-devices /instanceid 'ACPI\GRNT0001'
pnputil /enum-interfaces /class '{55BECA03-BA2C-4FBC-9EFC-EE8ECA56F0C7}'
```

## 5. Read diagnostics over SSH

```powershell
Get-ItemProperty -Path 'HKLM:\SYSTEM\CurrentControlSet\Enum\ACPI\GRNT0001\<instance>\Device Parameters' |
  Select-Object MinipepAddDevice,MinipepIfStatus,MinipepQiStatus,MinipepQiCount,MinipepCbCount,MinipepCbInputLen,MinipepCbInput64
```

Values are ULONG except `MinipepCbInput64` (REG_BINARY, first 64 bytes of the
most recent callback input if readable). `MinipepIfStatus` is the NTSTATUS of
`WdfDeviceCreateDeviceInterface` as unsigned hex. A nonzero `MinipepCbCount`
with `MinipepQiCount = 0` means the callback ran without this driver serving
the query — correlate per boot before drawing conclusions.

## 6. v0 → v1 upgrade (done on G26; kept as the procedure for future rebuilds)

Outcome (G26, the per-boot image history): v1 0.2.0.0 registered as PEP
but matched the wrong device ID (ACPI path `\_SB.SP12`, not `QCOM0C0E`); fixed
in v1.1 0.2.1.0. v1.1 then reached `PEP_DPM_PREPARE_DEVICE` but SP12 still
failed before `PoFxRegisterDevice` — the ACPI `_DEP`/`_STR` fix in G27 (not
minipep) made SP12 work. Follow the same staging/reboot steps below for any
future minipep version bump.

Version history after 0.2.1.0 (SYS hashes/evidence: the per-boot image history):

| Version | Package | Change |
|---|---|---|
| 0.2.2.0 | `oem12.inf` | Single touch SP12 perf state 19.2 MHz (`86675e66…`). |
| 0.2.3.0 | `oem17.inf` | UART custom control GUID `3404daac-…` accepts `(0,0/1)`, returns `(3,0,arg)`; no hardware change (`aaf8be10…`). |
| 0.2.4.0 | `oem21.inf` | DIAG trace bounded to 256 DPM records; BTH0 match, F0-only, no hardware action (`78024083…`). |
| 0.2.5.0 | `oem22.inf` | UAR9 control args extended to 0/1/2 (`76252ac4…`). |
| 0.2.6.0 | `oem23.inf` | SE5 RCG switching for qcuart: maps GCC SE5 RCG `0x128618`, control index 2–12, 48 MHz idx 6; BT BaudRate 3000000; 3 Mbaud works on G63 (`dff18fcb…`). |

1. Keep the existing v0 installation untouched until the v1 package is staged
   and its hash recorded. Copy the signed `minipep.sys` (v1), `minipep.inf`
   (DriverVer 0.2.0.0) and a freshly generated signed `minipep.cat` into a new
   staging folder; do not overwrite the v0 folder.
2. From elevated PowerShell: `pnputil /add-driver C:\staging-v1\minipep.inf /install`.
   This updates the driver package in place; do not use `/delete-driver` on the
   running v0 package first.
3. **Reboot G26.** `PoFxRegisterPluginEx` has no unregister API: once v1
   registers as a PEP it stays resident until reboot. A driver replaced in a
   live boot may leave stale plugin state; a clean boot is required before
   interpreting v1 diagnostics. Secure Boot off / test signing still applies.
4. After reboot, start/check the service if demand-start did not do it:
   `pnputil /enum-devices /instanceid 'ACPI\GRNT0001'`. With `StartType=3`
   (demand), the PEP is registered only after the MPEP device starts. Then
   restart the SPI device so it registers with PoFx **after** the plugin:
   `pnputil /restart-device /instanceid '<ACPI\QCOM0C0E\C instance ID>'`
   (enumerate the exact instance ID first with
   `pnputil /enum-devices /class System` or the device's hardware ID).
   Never restart the device while a dump is pending.
5. Read v1 breadcrumbs from the same device Parameters key:

```powershell
Get-ItemProperty -Path 'HKLM:\SYSTEM\CurrentControlSet\Enum\ACPI\GRNT0001\<instance>\Device Parameters' |
  Select-Object PepRegisterStatus,PepPluginSeen,PepRegCount,PepPerfQueries,PepPowerReq,PepDStateReq,PepLastNotif,PepUnhandledMask,PepIdMatchSeen,PepCurrentState
```

`PepRegisterStatus=0` proves plugin registration only. `PepRegCount>=1` with
`PepIdMatchSeen` ending in the QCOM0C0E instance proves device ownership.
`PepPerfQueries>0` proves perf callbacks, not a working SPI or desktop.
`PepUnhandledMask` is a bitmask of `1 << (notification & 0x1F)` for unknown
types; `PepNotifCounts` is a REG_BINARY array of 41 ULONGs, indexed by DPM
notification number, counting **every** notification type (handled or not).
`PepLastNotif` is the last notification number (hex in PowerShell).
Correlate everything with the v1 SYS hash and one boot only.

