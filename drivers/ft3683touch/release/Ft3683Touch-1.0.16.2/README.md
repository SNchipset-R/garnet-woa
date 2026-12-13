# Ft3683Touch 1.0.16.2 — garnet release

ARM64 KMDF HID minidriver for the FocalTech FT3683G touch controller over SPI on Xiaomi Redmi Note 13 Pro 5G (`garnet`, SM7435).

## Package and requirements

- Build `Ft3683Touch.sys` from the source in `drivers/ft3683touch`; this release directory contains instructions, not a SYS payload. Sign your build and generate its catalog with **your own** test certificate.
- Windows 11 ARM64 with test-signing enabled.
- KMDF 1.15 (requested by `Ft3683Touch.inf`).
- A Mu-Silicium garnet image with the touch KEP setup and DSDT `TCH0` node: build it from [`uefi/`](../../../../uefi/README.md).
- The device must enumerate as `ACPI\FTTS3683`.

No `.cat` is shipped: the catalog is specific to your signing certificate. No Qualcomm binary is included.

## Build and install

Build from source with `drivers/ft3683touch/build.sh` and the prerequisites in
`docs/informes/KMDF_TOOLCHAIN.md`. Stage the resulting SYS and INF before signing:

Run these commands in an elevated PowerShell session in the running Windows installation. Adapt the certificate subject and staging path as needed.

```powershell
bcdedit /set testsigning on
$cert = New-SelfSignedCertificate -Type CodeSigningCert -Subject 'CN=Garnet FT3683 Test' -CertStoreLocation Cert:\LocalMachine\My
Export-Certificate -Cert $cert -FilePath C:\staging\GarnetFt3683Test.cer
Import-Certificate -FilePath C:\staging\GarnetFt3683Test.cer -CertStoreLocation Cert:\LocalMachine\Root
Import-Certificate -FilePath C:\staging\GarnetFt3683Test.cer -CertStoreLocation Cert:\LocalMachine\TrustedPublisher

$stage = 'C:\staging\Ft3683Touch-1.0.16.2'
# Copy Ft3683Touch.sys and Ft3683Touch.inf from this package to $stage first.
Set-AuthenticodeSignature -FilePath "$stage\Ft3683Touch.sys" -Certificate $cert -HashAlgorithm SHA256
New-FileCatalog -Path $stage -CatalogFilePath "$stage\Ft3683Touch.cat" -CatalogVersion 2.0
Set-AuthenticodeSignature -FilePath "$stage\Ft3683Touch.cat" -Certificate $cert -HashAlgorithm SHA256
pnputil /add-driver "$stage\Ft3683Touch.inf" /install
```

Reboot after enabling test-signing if Windows reports it is off. `New-FileCatalog` must run after both the INF and the signed SYS are in the staging directory.

## Known limits

- No pressure or contact-area HID usages.
- Chip-side palm rejection can emit a brief three-contact touch before it lifts.
- Win32k event 263 pointer-monitor mapping is cosmetic.
- VERSIONINFO is correct in this release.
- **Do not enable Driver Verifier on garnet.** Kernel verifier initialization hangs before the Windows spinner even when this driver and the touch node are absent.

## Uninstall / recovery

For a normal uninstall, identify the published INF with `pnputil /enum-drivers`, then run:

```powershell
pnputil /delete-driver oemNN.inf /uninstall
```

If the touch stack prevents a normal boot, boot a g8b-like image without `TCH0`, then run the same command to remove the phantom-device package.

## Evidence

G48 with 1.0.16.2: DIAG corpus completed; 30-minute touch plus screen-off/on soak passed without driver errors; five reboot checks passed. Driver Verifier was deliberately skipped after the platform-level verifier hang.
