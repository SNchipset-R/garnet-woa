# Xiaomi `garnet` (SM7435) — Safe Non-Destructive Flashing & Booting Guide

> [!CAUTION]
> **DISCLAIMER OF NON-RESPONSIBILITY — READ THIS BEFORE DOING ANYTHING:**
> 1. **THIS IS AN EXPERIMENTAL TEST BUILD.** It is intended for testing, debugging, and development — **not daily use**.
> 2. **NEVER run `fastboot flash boot ...` with these UEFI images!** Always use **`fastboot boot ...`** (RAM-only boot). Flashing a UEFI image to your `boot` partition will prevent Android from booting until you restore stock `boot.img`.
> 3. **NEVER format or partition your phone's internal UFS storage (`userdata`)** unless you explicitly intend to wipe Android. The G89 UEFI images deliberately omit `UFS0` from ACPI DSDT to protect Android, and this guide runs Windows strictly from an **external USB-C drive / WinPE RAMdisk**.
> 4. **NON-RESPONSIBILITY:** Everything in this repository and release is provided **"AS IS"** with no warranty whatsoever. **Neither the repository owner nor any upstream contributor is responsible for bricked devices, data loss, dead flash drives, voided warranties, hardware damage, or any other issue** caused by following (or failing to follow) this guide. **Back up your data first — you are solely responsible for your own device.**

---

## What You Need

1. **Unlocked bootloader** on **Xiaomi Redmi Note 13 Pro 5G** or **POCO X6 5G** (`garnet`, `SM7435`).
2. A PC with **`fastboot`** (`android-tools` / Android Platform Tools) installed and a working USB cable.
3. A **USB-C OTG flash drive** (at least 2 GB for WinPE RAMdisk testing, or 32 GB+ USB 3.0 drive for full Tiny11 Windows-To-Go). A **powered USB-C OTG hub** is strongly recommended so you can connect USB storage + keyboard/mouse at the same time.
4. Release test files from the [**Releases page**](https://github.com/SNchipset-R/garnet-woa/releases):
   - One UEFI RAM-boot image matching your touchscreen panel:
     - `Mu-garnet-g89-ft3683.img` — for **FocalTech FT3683G** panels (Tianma / Visionox)
     - `Mu-garnet-g89-gt9916r.img` — for **Goodix GT9916R** panels (CSOT)
     - `Mu-garnet-safe.img` — minimal fallback if G89 fails to boot
   - `garnet-tiny11-winpe.img` — pre-built bootable Tiny11 ARM64 WinPE RAMdisk with all drivers pre-injected.
   - *(Optional)* `garnet-open-drivers-arm64.zip` — standalone compiled & test-signed open-source ARM64 drivers + `garnet-test.cer`.

---

## Step 1 — Check Which Touchscreen Panel Your Phone Has

Xiaomi `garnet` ships with **two different SPI touch controllers** (FocalTech `FT3683G` or Goodix `GT9916R`).

In Android (with ADB enabled) or in recovery/Termux, run:
```bash
adb shell "cat /proc/bus/input/devices | grep -iE 'Name=|focal|ft3683|goodix|gt9916'"
```
- If you see **`fts_ts` / `focaltech` / `ft3683`** → use **`Mu-garnet-g89-ft3683.img`**.
- If you see **`goodix` / `gt9916`** → use **`Mu-garnet-g89-gt9916r.img`**.
- If you are unsure, both images are 100% safe to test with `fastboot boot` — both touch drivers have safe inert fallbacks and will not crash or hang if the other panel is installed.

---

## Method 1 (Easiest — NO USB-C OTG Drive Needed!): Push Tiny11 Straight From Your PC

Inspired by HakiOS's PC-tethered RAM push, `Mu-garnet-usbpush-*.img` keeps USB in **Device Mode** (`UsbfnDwc3Dxe`), receives `garnet-tiny11-winpe.img` straight into phone RAM over your normal PC USB cable, mounts it with `RamDiskDxe`, and launches `\efi\boot\bootaa64.efi` directly!

1. Put your phone into **Fastboot mode** (`Volume Down + Power`) and connect it to your PC.
2. RAM-boot the USB-Push UEFI image (matching your touch panel):
   ```bash
   # FocalTech FT3683G panel:
   fastboot boot Mu-garnet-usbpush-ft3683.img

   # OR Goodix GT9916R panel:
   fastboot boot Mu-garnet-usbpush-gt9916r.img
   ```
3. **Keep the PC USB cable plugged in!** Your phone will display:
   `Xiaomi garnet (SM7435) - PC-to-RAM USB Push Loader` (`VID 18D1 : PID D00D`).
4. On your PC, stream `garnet-tiny11-winpe.img` straight into RAM (no third-party Python packages needed on Linux):
   ```bash
   sudo python3 scripts/usb_push_ramdisk.py garnet-tiny11-winpe.img
   ```
   *(On Windows/macOS, install `pip install pyusb` and run `python usb_push_ramdisk.py garnet-tiny11-winpe.img`.)*
5. Wait ~20–40 seconds for the 708 MB transfer to reach 100% — your phone automatically mounts the virtual FAT32 RAM disk and boots straight into Tiny11 ARM64 WinPE!

---

## Method 2 — Flash `garnet-tiny11-winpe.img` to a USB-C OTG Drive

> [!WARNING]
> Double-check your USB drive letter/device before flashing — **all existing data on the USB drive will be erased**.

### Option A — Linux (`dd`)
```bash
lsblk   # Identify your USB drive, e.g. /dev/sdX (NOT your PC's internal drive!)
sudo dd if=garnet-tiny11-winpe.img of=/dev/sdX bs=4M status=progress conv=fsync
sync
```

### Option B — Windows (Rufus or BalenaEtcher)
1. Download **Rufus** or **BalenaEtcher**.
2. Select `garnet-tiny11-winpe.img` as the image and your USB flash drive as the target.
3. Click **Start / Flash** (write in DD Image mode if prompted).

---

## Step 3 — Boot UEFI in RAM (Non-Destructive)

1. Power off your phone and hold **Volume Down + Power** to enter **Fastboot mode**.
2. Connect the phone to your PC via USB.
3. Verify fastboot sees your device:
   ```bash
   fastboot devices
   ```
4. **RAM-boot** the UEFI image (remember: `fastboot boot`, **NEVER** `fastboot flash`):
   ```bash
   # FocalTech FT3683G panel:
   fastboot boot Mu-garnet-g89-ft3683.img

   # OR Goodix GT9916R panel:
   fastboot boot Mu-garnet-g89-gt9916r.img
   ```
5. **Immediately unplug** the PC cable and **plug in your USB-C OTG drive / hub** containing `garnet-tiny11-winpe.img`.
6. Project Mu UEFI will initialize USB Host Mode (G89 open-source `XhciDxe`), detect the FAT32 USB partition, and launch `\efi\boot\bootaa64.efi`.

---

## Step 4 — Inside Tiny11 ARM64 WinPE RAMdisk

Once Windows Boot Manager loads `sources\boot.wim` into RAM:
1. A Command Prompt window automatically runs **`X:\garnet\garnet_init.cmd`**, which:
   - Initializes WinPE (`wpeinit`) and applies TPM/RAM/SecureBoot bypass registry keys.
   - Installs the public test-signing certificate (`X:\garnet\certs\garnet-test.cer`) into `Root` and `TrustedPublisher`.
   - Loads `minipep.inf` + all 16 core Qualcomm SM7435 bus/GPIO/SPI/PMIC/Battery/IPC drivers.
   - Loads both touch drivers (`Ft3683Touch.inf` + `Gt9916rTouch.inf`).
   - Loads the safe native WDDM Display-Only driver (`GarnetDisp.inf`, Route R2 KMDOD).
   - Displays connected hardware status and logs everything to `X:\garnet\boot.log`.
2. **Test checklist inside WinPE:**
   - Test touchscreen input (tap/drag the Command Prompt window).
   - Run `type X:\garnet\boot.log` to check which drivers loaded cleanly.
   - Run `pnputil /enum-devices /problem` to inspect any missing/problem devices.
   - *(Optional GPU R4 test)* Run `X:\garnet\load_adreno710_r4.cmd` to test loading `Adreno710.sys` (defaults safely to GOP mode with `EnableGmu3DBringup=0`).

---

## Step 5 — Full Tiny11 ARM64 Windows-To-Go on External USB (Optional)

If you want a persistent, full Windows 11 desktop running completely off a 32 GB+ USB drive (still keeping Android 100% untouched):

1. Obtain `tiny11a64 r1.iso` (by NTDEV) or an official Windows 11 ARM64 ISO.
2. On Linux, run the automated USB-To-Go deployer:
   ```bash
   sudo ./scripts/deploy_tiny11_usb.sh /dev/sdX "/path/to/tiny11a64 r1.iso"
   ```
3. Boot the phone via `fastboot boot Mu-garnet-g89-*.img` with that USB drive attached.
4. In WinPE, assign drive letters with `diskpart` if needed (e.g., `S:` for the FAT32 ESP, `D:` for the NTFS `Tiny11Garnet` partition), then run:
   ```cmd
   X:\garnet\inject_to_windows.cmd D:\
   bcdboot D:\Windows /s S: /f UEFI
   bcdedit /store S:\EFI\Microsoft\Boot\BCD /set {default} testsigning on
   bcdedit /store S:\EFI\Microsoft\Boot\BCD /set {default} nointegritychecks on
   ```
5. Reboot, run `fastboot boot Mu-garnet-g89-*.img` again, and Windows 11 ARM64 will boot straight into OOBE from your USB drive!

---

## Step 6 — Adding Wi-Fi, Bluetooth & Adreno 710 Firmware (From Your Own Phone)

Proprietary firmware blobs extracted from Xiaomi stock Android are **not** redistributed here. To enable Wi-Fi, Bluetooth, or experimental Adreno 710 GMU bring-up inside installed Windows:

- **Wi-Fi (`qcwlan7180`):** Copy `bd_n16g.bin` (or `bdwlan.bin`) from Android `/vendor/firmware_mnt/` into `C:\garnet\drivers\needs-android-fw\qcwlan7180\` as `bdwlan.bin`, `bdwlanu.bin`, `bdwlan.bff`, and `bdwlanu.bff`, then run:
  ```cmd
  pnputil /add-driver C:\garnet\drivers\needs-android-fw\qcwlan7180\qcwlan7180-garnet.inf /install
  ```
- **Bluetooth 3 Mbaud (`qcbt7180`):** Copy `crnv32.bin` and `crnv32u.bin` from Android `/vendor/firmware_mnt/` into `C:\garnet\drivers\needs-android-fw\qcbt7180\`, then run:
  ```cmd
  pnputil /add-driver C:\garnet\drivers\needs-android-fw\qcbt7180\qcbtfmuart7180.inf /install
  ```
- **Experimental Adreno 710 GMU/SQE bring-up (`Adreno710.sys`, opt-in only):**
  1. Copy `gmu_gen70000.bin` and `a710_sqe.fw` from Android `/vendor/firmware/` to `C:\Windows\System32\drivers\adreno710\`.
  2. Set `HKLM\SYSTEM\CurrentControlSet\Services\Adreno710\Parameters\EnableGmu3DBringup` (`REG_DWORD`) = `1`.
  3. Restart the display adapter. *(If anything hangs, reboot into Safe Mode or WinPE and reset it back to `0`, or switch back to `GarnetDisp.sys`.)*

---

## How to Return to Android

Simply hold **Power** (for ~10 seconds) to force reboot or run `wpeutil reboot` / `shutdown /r /t 0`. Because UEFI was only loaded into RAM via `fastboot boot` and internal UFS was never modified, your phone boots straight back into Android normally.
