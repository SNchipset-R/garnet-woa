# garnet-cmddbprobe

Read-only Windows probe: maps reserved DRAM `0x80860000`+0x20000
(cmd-db region, `qcom,cmd-db`) via `MmMapIoSpaceEx` (PAGE_READONLY),
returns the raw bytes via one IOCTL to `tools/win/cmddb_dump.ps1`,
which saves them to a file for offline parsing (Linux `cmd-db.c` layout).
No writes, no user-supplied address. Pattern: `drivers/garnet-smemprobe`.

Build: `./build.sh` (see `docs/informes/KMDF_TOOLCHAIN.md`). Run (elevated,
on device): signed at install time by the script with the
`CN=GARNET TEST SIGNING 2020` cert by thumbprint; demand-start kernel
service, removed in `finally`. Do not leave installed.
