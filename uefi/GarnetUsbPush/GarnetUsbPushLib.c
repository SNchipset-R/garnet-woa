/**
 * GarnetUsbPushLib.c - PC-to-RAM USB Device-Mode RamDisk Receiver for Xiaomi garnet
 *
 * Protocol over USB Bulk (VID 0x18D1, PID 0xD00D, Class 0xFF/0x42/0x03, EP1 OUT/IN):
 *   1. Host -> Device (EP1 OUT): "GARNETPUSH <decimal_bytes>\n"
 *   2. Device -> Host (EP1 IN) : "READY\n" (or "ERROR <msg>\n")
 *   3. Host -> Device (EP1 OUT): Raw image bytes streamed in chunks (<= 1 MiB)
 *   4. Device -> Host (EP1 IN) : "DONE\n"
 *   5. Device registers RAM buffer via EFI_RAM_DISK_PROTOCOL (gEfiVirtualDiskGuid),
 *      connects PartitionDxe + FatDxe, and launches \efi\boot\bootaa64.efi!
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 garnet-woa contributors
 */
#include <Uefi.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/DevicePathLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Protocol/UsbIo.h>
/* Guard against older QcomPkg EFIUsbEx.h redefinitions of standard MdePkg USB 3.0 structs */
#define __USB_EX_H__
typedef USB_BOS_DESCRIPTOR EFI_USB_BOS_DESCRIPTOR;
typedef struct {
  UINT8   Length;
  UINT8   DescriptorType;
  UINT8   MaxBurst;
  UINT8   Attributes;
  UINT16  BytesPerInterval;
} EFI_USB_SS_ENDPOINT_COMPANION_DESCRIPTOR;
typedef struct {
  UINT8   Length;
  UINT8   DescriptorType;
  UINT16  BcdUSB;
  UINT8   DeviceClass;
  UINT8   DeviceSubClass;
  UINT8   DeviceProtocol;
  UINT8   MaxPacketSize0;
  UINT8   NumConfigurations;
  UINT8   Reserved;
} EFI_USB_DEVICE_QUALIFIER_DESCRIPTOR;
#include <Protocol/EFIUsbfnIo.h>
#include <Protocol/RamDisk.h>
#include <Protocol/SimpleFileSystem.h>
#include <Protocol/LoadedImage.h>
#include <Guid/FileInfo.h>

#include "GarnetUsbPushLib.h"

#define GARNET_USB_VID              0x18D1
#define GARNET_USB_PID              0xD00D
#define GARNET_BULK_EP              1
#define GARNET_MAX_CHUNK_SIZE       (1024 * 1024) /* 1 MiB per transfer */
#define GARNET_CMD_BUF_SIZE         512
#define GARNET_MIN_IMAGE_SIZE       (1024 * 1024)       /* 1 MiB */
#define GARNET_MAX_IMAGE_SIZE       (2048ULL * 1024ULL * 1024ULL) /* 2 GiB */

/* Standard USB 2.0 High-Speed Bulk Vendor-Class Descriptors */
STATIC EFI_USB_DEVICE_DESCRIPTOR mDeviceDesc = {
  sizeof (EFI_USB_DEVICE_DESCRIPTOR),
  USB_DESC_TYPE_DEVICE,
  0x0200,         /* bcdUSB 2.0 */
  0x00,           /* DeviceClass (per interface) */
  0x00,           /* DeviceSubClass */
  0x00,           /* DeviceProtocol */
  64,             /* MaxPacketSize0 */
  GARNET_USB_VID,
  GARNET_USB_PID,
  0x0100,         /* bcdDevice */
  0,              /* StrManufacturer */
  0,              /* StrProduct */
  0,              /* StrSerialNumber */
  1               /* NumConfigurations */
};

STATIC EFI_USB_CONFIG_DESCRIPTOR mConfigDesc = {
  sizeof (EFI_USB_CONFIG_DESCRIPTOR),
  USB_DESC_TYPE_CONFIG,
  sizeof (EFI_USB_CONFIG_DESCRIPTOR) +
    sizeof (EFI_USB_INTERFACE_DESCRIPTOR) +
    2 * sizeof (EFI_USB_ENDPOINT_DESCRIPTOR),
  1,              /* NumInterfaces */
  1,              /* ConfigurationValue */
  0,              /* Configuration string */
  0xC0,           /* Attributes: Self-powered */
  250             /* MaxPower: 500 mA */
};

STATIC EFI_USB_INTERFACE_DESCRIPTOR mInterfaceDesc = {
  sizeof (EFI_USB_INTERFACE_DESCRIPTOR),
  USB_DESC_TYPE_INTERFACE,
  0,              /* InterfaceNumber */
  0,              /* AlternateSetting */
  2,              /* NumEndpoints */
  0xFF,           /* InterfaceClass: Vendor Specific */
  0x42,           /* InterfaceSubClass: Fastboot-style */
  0x03,           /* InterfaceProtocol */
  0               /* Interface string */
};

STATIC EFI_USB_ENDPOINT_DESCRIPTOR mEpOutDesc = {
  sizeof (EFI_USB_ENDPOINT_DESCRIPTOR),
  USB_DESC_TYPE_ENDPOINT,
  0x01,           /* EP1 OUT */
  USB_ENDPOINT_BULK,
  512,            /* wMaxPacketSize (HS) */
  0
};

STATIC EFI_USB_ENDPOINT_DESCRIPTOR mEpInDesc = {
  sizeof (EFI_USB_ENDPOINT_DESCRIPTOR),
  USB_DESC_TYPE_ENDPOINT,
  0x81,           /* EP1 IN */
  USB_ENDPOINT_BULK,
  512,            /* wMaxPacketSize (HS) */
  0
};

STATIC EFI_USB_ENDPOINT_DESCRIPTOR *mEndpointTable[2] = {
  &mEpOutDesc,
  &mEpInDesc
};

STATIC EFI_USB_INTERFACE_INFO mInterfaceInfo = {
  &mInterfaceDesc,
  mEndpointTable
};

STATIC EFI_USB_INTERFACE_INFO *mInterfaceInfoTable[1] = {
  &mInterfaceInfo
};

STATIC EFI_USB_CONFIG_INFO mConfigInfo = {
  &mConfigDesc,
  mInterfaceInfoTable
};

STATIC EFI_USB_CONFIG_INFO *mConfigInfoTable[1] = {
  &mConfigInfo
};

STATIC EFI_USB_DEVICE_INFO mDeviceInfo = {
  &mDeviceDesc,
  mConfigInfoTable
};

typedef enum {
  PUSH_STATE_WAIT_HOST = 0,
  PUSH_STATE_WAIT_CMD,
  PUSH_STATE_RECV_DATA,
  PUSH_STATE_WAIT_DONE_TX,
  PUSH_STATE_COMPLETE
} GARNET_PUSH_STATE;

STATIC
EFI_STATUS
SendTxReply (
  IN EFI_USBFN_IO_PROTOCOL  *Usbfn,
  IN VOID                   *TxBuf,
  IN CONST CHAR8            *Msg
  )
{
  UINTN Len = AsciiStrLen (Msg);
  if (Len > GARNET_CMD_BUF_SIZE) {
    Len = GARNET_CMD_BUF_SIZE;
  }
  CopyMem (TxBuf, Msg, Len);
  return Usbfn->Transfer (
                  Usbfn,
                  GARNET_BULK_EP,
                  EfiUsbEndpointDirectionDeviceTx,
                  &Len,
                  TxBuf
                  );
}

STATIC
BOOLEAN
ParsePushCommand (
  IN  CONST CHAR8  *CmdBuf,
  IN  UINTN        Len,
  OUT UINT64       *SizeOut
  )
{
  CONST CHAR8  *Prefix = "GARNETPUSH ";
  UINTN        PrefixLen = 11;
  UINTN        i;
  UINT64       Val = 0;
  BOOLEAN      HasDigit = FALSE;

  if (Len <= PrefixLen) {
    return FALSE;
  }
  for (i = 0; i < PrefixLen; i++) {
    if (CmdBuf[i] != Prefix[i]) {
      return FALSE;
    }
  }
  for (i = PrefixLen; i < Len; i++) {
    CHAR8 c = CmdBuf[i];
    if (c >= '0' && c <= '9') {
      Val = Val * 10ULL + (UINT64)(c - '0');
      HasDigit = TRUE;
    } else if (c == '\r' || c == '\n' || c == ' ' || c == '\0') {
      break;
    } else {
      return FALSE;
    }
  }
  if (!HasDigit || Val < GARNET_MIN_IMAGE_SIZE || Val > GARNET_MAX_IMAGE_SIZE) {
    return FALSE;
  }
  *SizeOut = Val;
  return TRUE;
}

STATIC
EFI_STATUS
BootFromRamDisk (
  IN EFI_PHYSICAL_ADDRESS  RamDiskBase,
  IN UINT64                RamDiskSize
  )
{
  EFI_STATUS                Status;
  EFI_RAM_DISK_PROTOCOL     *RamDisk = NULL;
  EFI_DEVICE_PATH_PROTOCOL  *RamDiskPath = NULL;
  EFI_HANDLE                *Handles = NULL;
  UINTN                     HandleCount = 0;
  UINTN                     i;
  EFI_HANDLE                ImageHandle = NULL;

  Status = gBS->LocateProtocol (&gEfiRamDiskProtocolGuid, NULL, (VOID **)&RamDisk);
  if (EFI_ERROR (Status) || RamDisk == NULL) {
    Print (L"[ERROR] RamDiskDxe protocol not found: %r\n", Status);
    return Status;
  }

  Print (L"[BOOT] Registering %lu MB virtual FAT32 RAM disk at 0x%lx...\n",
         (UINT64)(RamDiskSize / (1024 * 1024)), (UINT64)RamDiskBase);

  Status = RamDisk->Register (
                      (UINT64)RamDiskBase,
                      RamDiskSize,
                      &gEfiVirtualDiskGuid,
                      NULL,
                      &RamDiskPath
                      );
  if (EFI_ERROR (Status)) {
    Print (L"[ERROR] RamDisk->Register failed: %r\n", Status);
    return Status;
  }

  /* Connect all handles so PartitionDxe + EnhancedFatDxe mount the RAM disk */
  Status = gBS->LocateHandleBuffer (AllHandles, NULL, NULL, &HandleCount, &Handles);
  if (!EFI_ERROR (Status) && Handles != NULL) {
    for (i = 0; i < HandleCount; i++) {
      gBS->ConnectController (Handles[i], NULL, NULL, TRUE);
    }
    FreePool (Handles);
  }

  /* Locate SimpleFileSystem containing \efi\boot\bootaa64.efi */
  Handles = NULL;
  HandleCount = 0;
  Status = gBS->LocateHandleBuffer (
                  ByProtocol,
                  &gEfiSimpleFileSystemProtocolGuid,
                  NULL,
                  &HandleCount,
                  &Handles
                  );
  if (EFI_ERROR (Status) || Handles == NULL) {
    Print (L"[ERROR] No FAT32 SimpleFileSystem mounted: %r\n", Status);
    return Status;
  }

  for (i = 0; i < HandleCount; i++) {
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  *Fs = NULL;
    EFI_FILE_PROTOCOL                *Root = NULL;
    EFI_FILE_PROTOCOL                *BootFile = NULL;
    EFI_DEVICE_PATH_PROTOCOL         *FilePath = NULL;

    if (EFI_ERROR (gBS->HandleProtocol (Handles[i], &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs))) {
      continue;
    }
    if (EFI_ERROR (Fs->OpenVolume (Fs, &Root))) {
      continue;
    }

    Status = Root->Open (Root, &BootFile, L"\\efi\\boot\\bootaa64.efi", EFI_FILE_MODE_READ, 0);
    if (EFI_ERROR (Status)) {
      Status = Root->Open (Root, &BootFile, L"\\EFI\\BOOT\\BOOTAA64.EFI", EFI_FILE_MODE_READ, 0);
    }
    if (!EFI_ERROR (Status)) {
      BootFile->Close (BootFile);
      Root->Close (Root);

      FilePath = FileDevicePath (Handles[i], L"\\efi\\boot\\bootaa64.efi");
      if (FilePath != NULL) {
        Print (L"[BOOT] Found \\efi\\boot\\bootaa64.efi on RAM disk! Launching Windows...\n");
        Status = gBS->LoadImage (TRUE, gImageHandle, FilePath, NULL, 0, &ImageHandle);
        FreePool (FilePath);
        if (!EFI_ERROR (Status)) {
          FreePool (Handles);
          Status = gBS->StartImage (ImageHandle, NULL, NULL);
          Print (L"[BOOT] bootaa64.efi returned: %r\n", Status);
          return Status;
        }
        Print (L"[ERROR] LoadImage failed: %r\n", Status);
      }
    } else {
      Root->Close (Root);
    }
  }

  FreePool (Handles);
  Print (L"[ERROR] Could not find \\efi\\boot\\bootaa64.efi on RAM disk.\n");
  return EFI_NOT_FOUND;
}

VOID
EFIAPI
GarnetUsbPushRun (
  VOID
  )
{
  EFI_STATUS                  Status;
  EFI_USBFN_IO_PROTOCOL       *Usbfn = NULL;
  VOID                        *RxBuf = NULL;
  VOID                        *TxBuf = NULL;
  UINTN                       MaxXfer = GARNET_MAX_CHUNK_SIZE;
  UINTN                       ChunkCap = GARNET_MAX_CHUNK_SIZE;
  EFI_PHYSICAL_ADDRESS        RamDiskBase = 0;
  UINT64                      TotalSize = 0;
  UINT64                      Received = 0;
  UINT64                      LastPctPrinted = 999;
  GARNET_PUSH_STATE           State = PUSH_STATE_WAIT_HOST;
  BOOLEAN                     RxPending = FALSE;
  EFI_INPUT_KEY               Key;

  if (gST != NULL && gST->ConOut != NULL) {
    gST->ConOut->ClearScreen (gST->ConOut);
  }

  Print (L"============================================================\n");
  Print (L"  Xiaomi garnet (SM7435) - PC-to-RAM USB Push Loader\n");
  Print (L"  Zero Internal Flash | Boots Tiny11 ARM64 directly in RAM\n");
  Print (L"============================================================\n\n");

  Status = gBS->LocateProtocol (&gEfiUsbfnIoProtocolGuid, NULL, (VOID **)&Usbfn);
  if (EFI_ERROR (Status) || Usbfn == NULL) {
    Print (L"[ERROR] EFI_USBFN_IO_PROTOCOL (UsbfnDwc3Dxe) not found: %r\n", Status);
    Print (L"Falling back to normal UEFI boot...\n");
    gBS->Stall (3000000);
    return;
  }

  if (!EFI_ERROR (Usbfn->GetMaxTransferSize (Usbfn, &MaxXfer)) && MaxXfer > 0 && MaxXfer < ChunkCap) {
    ChunkCap = MaxXfer;
  }

  Status = Usbfn->AllocateTransferBuffer (Usbfn, ChunkCap, &RxBuf);
  if (EFI_ERROR (Status)) {
    Print (L"[ERROR] AllocateTransferBuffer(RX %u) failed: %r\n", (UINT32)ChunkCap, Status);
    return;
  }

  Status = Usbfn->AllocateTransferBuffer (Usbfn, GARNET_CMD_BUF_SIZE, &TxBuf);
  if (EFI_ERROR (Status)) {
    Usbfn->FreeTransferBuffer (Usbfn, RxBuf);
    Print (L"[ERROR] AllocateTransferBuffer(TX) failed: %r\n", Status);
    return;
  }

  Status = Usbfn->StartController (Usbfn);
  if (EFI_ERROR (Status) && Status != EFI_ALREADY_STARTED) {
    Print (L"[WARN] StartController returned %r (continuing)\n", Status);
  }

  Status = Usbfn->ConfigureEnableEndpoints (Usbfn, &mDeviceInfo);
  if (EFI_ERROR (Status)) {
    Print (L"[ERROR] ConfigureEnableEndpoints failed: %r\n", Status);
    Usbfn->FreeTransferBuffer (Usbfn, TxBuf);
    Usbfn->FreeTransferBuffer (Usbfn, RxBuf);
    return;
  }

  Print (L"[USB] Device Mode ACTIVE (VID 18D1 : PID D00D, chunk %u KiB)\n", (UINT32)(ChunkCap / 1024));
  Print (L"[USB] Connect PC cable and run:\n");
  Print (L"      python3 scripts/usb_push_ramdisk.py out/garnet-tiny11-winpe.img\n\n");
  Print (L"[KEY] Press Volume Up at any time to skip to UEFI Boot Menu.\n\n");

  while (State != PUSH_STATE_COMPLETE) {
    EFI_USBFN_MESSAGE          Msg = EfiUsbMsgNone;
    EFI_USBFN_MESSAGE_PAYLOAD  Payload;
    UINTN                      PayloadSize = sizeof (Payload);

    /* Allow user to abort with Volume Up */
    if (gST->ConIn != NULL && !EFI_ERROR (gST->ConIn->ReadKeyStroke (gST->ConIn, &Key))) {
      if (Key.ScanCode == SCAN_UP || Key.ScanCode == SCAN_ESC) {
        Print (L"\n[KEY] Cancelled by user - returning to UEFI Boot Menu.\n");
        break;
      }
    }

    ZeroMem (&Payload, sizeof (Payload));
    Status = Usbfn->EventHandler (Usbfn, &Msg, &PayloadSize, &Payload);
    if (EFI_ERROR (Status)) {
      gBS->Stall (1000);
      continue;
    }

    switch (Msg) {
    case EfiUsbMsgNone:
      gBS->Stall (100);
      break;

    case EfiUsbMsgBusEventAttach:
      Print (L"[USB] Host attached.\n");
      break;

    case EfiUsbMsgBusEventReset:
      RxPending = FALSE;
      State = PUSH_STATE_WAIT_HOST;
      break;

    case EfiUsbMsgBusEventSpeed:
      Print (L"[USB] Link speed negotiated (%d). Ready for PC uploader!\n", (INT32)Payload.ubs);
      if (State == PUSH_STATE_WAIT_HOST || !RxPending) {
        UINTN CmdLen = GARNET_CMD_BUF_SIZE;
        State = PUSH_STATE_WAIT_CMD;
        if (!EFI_ERROR (Usbfn->Transfer (Usbfn, GARNET_BULK_EP, EfiUsbEndpointDirectionDeviceRx, &CmdLen, RxBuf))) {
          RxPending = TRUE;
        }
      }
      break;

    case EfiUsbMsgEndpointStatusChangedRx:
      if (Payload.utr.EndpointIndex != GARNET_BULK_EP) {
        break;
      }
      RxPending = FALSE;
      if (Payload.utr.TransferStatus != UsbTransferStatusComplete) {
        break;
      }

      if (State == PUSH_STATE_WAIT_CMD) {
        UINT64 ReqSize = 0;
        if (!ParsePushCommand ((CONST CHAR8 *)RxBuf, Payload.utr.BytesTransferred, &ReqSize)) {
          SendTxReply (Usbfn, TxBuf, "ERROR BADCMD\n");
          UINTN CmdLen = GARNET_CMD_BUF_SIZE;
          Usbfn->Transfer (Usbfn, GARNET_BULK_EP, EfiUsbEndpointDirectionDeviceRx, &CmdLen, RxBuf);
          RxPending = TRUE;
          break;
        }

        if (RamDiskBase != 0) {
          gBS->FreePages (RamDiskBase, EFI_SIZE_TO_PAGES (TotalSize));
          RamDiskBase = 0;
        }

        Status = gBS->AllocatePages (
                        AllocateAnyPages,
                        EfiReservedMemoryType,
                        EFI_SIZE_TO_PAGES (ReqSize),
                        &RamDiskBase
                        );
        if (EFI_ERROR (Status)) {
          Print (L"[ERROR] AllocatePages(%lu MB) failed: %r\n", ReqSize / (1024 * 1024), Status);
          SendTxReply (Usbfn, TxBuf, "ERROR NOMEM\n");
          UINTN CmdLen = GARNET_CMD_BUF_SIZE;
          Usbfn->Transfer (Usbfn, GARNET_BULK_EP, EfiUsbEndpointDirectionDeviceRx, &CmdLen, RxBuf);
          RxPending = TRUE;
          break;
        }

        TotalSize = ReqSize;
        Received = 0;
        LastPctPrinted = 999;
        State = PUSH_STATE_RECV_DATA;
        Print (L"[RAM] Allocated %lu MB at 0x%lx. Receiving image...\n",
               TotalSize / (1024 * 1024), (UINT64)RamDiskBase);

        SendTxReply (Usbfn, TxBuf, "READY\n");

        /* Queue first data chunk */
        {
          UINTN NextLen = (UINTN)((TotalSize - Received) > ChunkCap ? ChunkCap : (TotalSize - Received));
          Usbfn->Transfer (Usbfn, GARNET_BULK_EP, EfiUsbEndpointDirectionDeviceRx, &NextLen, RxBuf);
          RxPending = TRUE;
        }
      } else if (State == PUSH_STATE_RECV_DATA) {
        UINTN Got = Payload.utr.BytesTransferred;
        if (Received + Got > TotalSize) {
          Got = (UINTN)(TotalSize - Received);
        }
        CopyMem ((VOID *)(UINTN)(RamDiskBase + Received), RxBuf, Got);
        Received += Got;

        {
          UINT64 Pct = (Received * 100ULL) / TotalSize;
          if (Pct != LastPctPrinted && (Pct % 5 == 0 || Received == TotalSize)) {
            LastPctPrinted = Pct;
            Print (L"  Progress: %3lu%% (%lu / %lu MB)\n",
                   Pct, Received / (1024 * 1024), TotalSize / (1024 * 1024));
          }
        }

        if (Received >= TotalSize) {
          Print (L"[USB] Transfer complete! Sending DONE ack...\n");
          State = PUSH_STATE_WAIT_DONE_TX;
          SendTxReply (Usbfn, TxBuf, "DONE\n");
        } else {
          UINTN NextLen = (UINTN)((TotalSize - Received) > ChunkCap ? ChunkCap : (TotalSize - Received));
          Usbfn->Transfer (Usbfn, GARNET_BULK_EP, EfiUsbEndpointDirectionDeviceRx, &NextLen, RxBuf);
          RxPending = TRUE;
        }
      }
      break;

    case EfiUsbMsgEndpointStatusChangedTx:
      if (State == PUSH_STATE_WAIT_DONE_TX && Payload.utr.EndpointIndex == GARNET_BULK_EP) {
        State = PUSH_STATE_COMPLETE;
      }
      break;

    default:
      break;
    }
  }

  Usbfn->StopController (Usbfn);
  Usbfn->FreeTransferBuffer (Usbfn, TxBuf);
  Usbfn->FreeTransferBuffer (Usbfn, RxBuf);

  if (State == PUSH_STATE_COMPLETE && RamDiskBase != 0 && TotalSize > 0) {
    BootFromRamDisk (RamDiskBase, TotalSize);
  }
}
