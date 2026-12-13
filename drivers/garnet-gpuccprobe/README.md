# garnet-gpuccprobe

Read-only Windows probe: maps GPU_CC page `0x3d99000` via `MmMapIoSpaceEx`
(PAGE_READONLY), single-reads CX GDSCR (`+0x108`) and CX HW_STATUS
(`+0x53c`), returns both via one IOCTL to `tools/win/gpucc_probe.ps1`.
No writes, no user-supplied address. Pattern: `drivers/garnet-smemprobe`.

Build: `./build.sh` (see `docs/informes/KMDF_TOOLCHAIN.md`). Run (elevated,
on device): copies signed at install time by the script with the
`CN=GARNET TEST SIGNING 2020` cert by thumbprint; demand-start kernel
service, removed in `finally`. Do not leave installed.
