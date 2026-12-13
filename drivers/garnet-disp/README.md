# GarnetDisp (Route R2 — Safe Native WDDM KMDOD Display Driver)

Clean-room MIT WDDM Kernel-Mode Display-Only Driver (`DxgkInitializeDisplayOnlyDriver`) for Xiaomi Redmi Note 13 Pro 5G / POCO X6 5G (`garnet`, `SM7435`).

## What It Provides
- Binds to `ACPI\QCOM0710` / `ACPI\GRNT0710` (`GPU0` device node).
- Acquires the active UEFI GOP / SimpleFB display (`1220x2712 @ 32bpp` at `0xB8000000`) via `DxgkCbAcquirePostDisplayOwnership` with write-combined mapping.
- Full VidPn negotiation including native portrait (`1220x2712`) and landscape (`2712x1220`) modes with hardware-free rotation (`0/90/180/270`).
- Fast dirty-rect and move-rect `PresentDisplayOnly` framebuffer blitter.
- Bugcheck / shutdown screen support (`DxgkDdiSystemDisplayEnable` + `DxgkDdiSystemDisplayWrite`).
- Read-only `DxgkDdiEscape` (`GDISP_ESCAPE_MAGIC = 0x47524E54`) returning GPUCC CX GDSCR/HW_STATUS (`0x03D99108`/`0x03D9953C`) and SMEM `cmd-db` (`0x80860000`) snapshots with **zero hardware register writes** and **zero APPS RPMh access**.

## Build
```sh
./build.sh
```
Produces `GarnetDisp.sys` (ARM64 Native, imports `dxgkrnl.sys`).
