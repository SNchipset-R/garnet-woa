# Adreno710 (Route R4 — Open-Source SM7435 Adreno 710 WDDM KMD)

Clean-room MIT Full WDDM Kernel-Mode Driver (`DxgkInitialize`) targeting Qualcomm **Adreno 710 (`GEN7_3_0`, ChipID `0x07010000`)** on **Snapdragon 7s Gen 2 (`SM7435` / `Netrani` / `parrot`)** / Xiaomi `garnet`.

## Architecture
- **`a710_hw.h`**: SM7435 Adreno 710 physical MMIO map (`KGSL 0x03D00000`, `GMU_AO 0x03D40000`, GPU-local `RSCC 0x03D50000`, `GMU 0x03D68000`, `GPUCC 0x03D90000`, `SMMU 0x03DA0000`, GPU-local `PDC 0x0B270000`, SMEM `CMD_DB 0x80860000`). **APPS RPMh TCS is strictly excluded.**
- **`a710_cmddb.c`**: Complete SMEM `cmd-db` v1 binary parser (`0x80860000`, magic `0x0C0330DB`) extracting ARC (`cx.lvl`, `mx.lvl`, `ebi.lvl`, `gfx.lvl`) VLVL arrays and BCM (`MC0`, `SH0`, `CN0`, `ACV`) RPMh vote tables.
- **`a710_gmu.c`**: Opt-in GMU & CP/SQE bring-up engine:
  - Checks `EnableGmu3DBringup` registry DWORD (default **`0`** = safe GOP display + read-only telemetry).
  - Verifies GPUCC CX GDSC (`0x03D99108` bit 31 `PWR_ON`) before touching any GPU MMIO.
  - Loads `gmu_gen70000.bin` 16-byte block headers into GMU ITCM (`0x03D6D000`) & DTCM (`0x03D71000`).
  - Programs GPU-local RSCC (`0x03D50600`) & pre-start GMU registers (`CM3_CFG=0x4052`, `AHB_FENCE_RANGE_0=0x800C08A0`, `BOOT_CONFIG=2`).
  - Initializes contiguous 3-queue HFI v2.1.0 ring (`CMD`/`MSG`/`DBG`), sends `PERF_TABLE` (9 Adreno 710 OPP levels up to 940 MHz) + `START`.
  - Loads `a710_sqe.fw` into contiguous memory and initializes CP Ringbuffer 0 (`CP_SQE_INSTR_BASE`, `CP_RB_BASE`, `CP_SQE_CNTL=1`).
- **`a710_disp.c`**: UEFI GOP `0xB8000000` (`1220x2712`) preservation, VidPn stack, and `SystemDisplayWrite` bugcheck support.
- **`a710_ddi.c`**: Full WDDM DDI table + `DxgkDdiEscape` (`0x41373130` `'A710'`) for user-mode telemetry and experimental PM4 submission.

## Safety & Firmware Notes
- Default install (`EnableGmu3DBringup = 0`) is non-destructive and safe on every `garnet` unit.
- For daily safe display use before hardware 3D UMD (Mesa Freedreno/Turnip) is ported, prefer **[`GarnetDisp.sys`](../garnet-disp/README.md)** (Route R2 KMDOD).
- To test live GMU/SQE bring-up on-device:
  1. Extract `gmu_gen70000.bin` and `a710_sqe.fw` from your own phone's `/vendor/firmware/` into `C:\Windows\System32\drivers\adreno710\`.
  2. Ensure UEFI enabled CX GDSC (`0x03D99108` bit 31 set).
  3. Set `HKLM\SYSTEM\CurrentControlSet\Services\Adreno710\Parameters\EnableGmu3DBringup = 1` (DWORD) and restart the display adapter.

## Build
```sh
./build.sh
```
Produces `Adreno710.sys` (ARM64 Native, imports `ntoskrnl.exe` + `HAL.dll`, links `displib.lib` `DxgkInitialize`).
