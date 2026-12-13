/**
 * GarnetUsbPushLib.h - PC-to-RAM USB Device-Mode RamDisk Loader for Xiaomi garnet
 *
 * Uses Qualcomm UsbfnDwc3Dxe (EFI_USBFN_IO_PROTOCOL) + Project Mu RamDiskDxe
 * (EFI_RAM_DISK_PROTOCOL) to receive a bootable FAT32 EFI image (e.g. Tiny11
 * ARM64 WinPE) straight from a PC over a standard USB cable into RAM and boot
 * \efi\boot\bootaa64.efi with ZERO internal storage writes and NO OTG drive.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 garnet-woa contributors
 */
#ifndef _GARNET_USB_PUSH_LIB_H_
#define _GARNET_USB_PUSH_LIB_H_

#include <Uefi.h>

VOID
EFIAPI
GarnetUsbPushRun (
  VOID
  );

#endif /* _GARNET_USB_PUSH_LIB_H_ */
