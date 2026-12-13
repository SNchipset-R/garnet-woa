/*++
      Copyright (c) Microsoft Corporation. All Rights Reserved.
      Sample code. Dealpoint ID #843729.

      Module Name:

            ftinternal.c

      Abstract:

            FT3683G chip access: chip-ID probe, SPI v2 frame parse,
            interrupt service, sleep/wake

      Environment:

            Kernel mode

      Revision History:

--*/

#include <report.h>
#include <chip/ftinternal.h>
#include <device.h>
#include <breadcrumbs.h>
#include <_spb.h>

// 1.0.8.0: vendor-style chip-ID poll - up to 5 tries, 200 ms apart
// (docs/informes/_research_fts_spi.md:18-19).
#define FTS_CHIP_ID_POLL_ATTEMPTS 5
#define FTS_CHIP_ID_POLL_INTERVAL_MS 200

NTSTATUS
Ft3683ProbeChipId(
    IN FT3683_CONTROLLER_CONTEXT* ControllerContext,
    IN SPB_CONTEXT* SpbContext
)
/*++

  garnet deviation: this reads only the chip ID (0xA3/0x9F) and leaves the
  controller at its power-on defaults. It does NOT write
  FTS_REG_GESTURE_ENABLE/FTS_REG_DIFFDATA_ENABLE/FTS_REG_CHARGER_MODE_ENABLE
  (0xD0/0x9E/0x8B): whether those FT3658U register writes are safe on
  FT3683G silicon is UNKNOWN (TOUCH_NEXT_STEPS.md Sec.4), so this driver
  defers them until basic chip-ID + report-mode reads are confirmed on
  real hardware. Never issues any flash/firmware-upload command (the
  dead ftfwupdate.c ROMBOOT loader was dropped, not ported).

  1.0.8.0: up to FTS_CHIP_ID_POLL_ATTEMPTS (5) reads, 200 ms apart,
  stopping at the first read that is not all 0x00/0xFF (the vendor's
  not-ready sentinels). Every FTS_Read still has its own timeout/retry,
  so a wedged bus is not hammered without bound. FtDisableSpi
  (HKLM\SYSTEM\CurrentControlSet\Services\Ft3683Touch\
  Parameters) lets the SPI probe be skipped entirely for fast recovery.
  A post-reset settle delay is applied before the first attempt, citing
  the public garnet-linux ft3683g_power_on() (garnet-linux/linux commit
  6732aa83, drivers/input/touchscreen/focaltech_ft3683g.c): msleep(50)
  after deasserting reset, before any SPI access - our own
  TchResetController's existing 200 ms post-deassert wait (device.c)
  already exceeds that, so this is a cited floor, not an additional wait
  in practice.

  Accepted raw IDs: 0x5652 normal (FtChipMode=1), 0x56B2 ROM/boot
  (FtChipMode=2), 0x5672 legacy (FtChipMode=0). Any other ID goes inert.

--*/
{
      NTSTATUS status = STATUS_DEVICE_NOT_READY;
      UINT8 chipId[2] = { 0 };
      UINT8 command;
      LARGE_INTEGER interval;
      ULONG attempts = 0;
      ULONG chipMode = FTS_CHIP_MODE_OTHER;
      const ULONG postResetSettleMs = 50; // garnet-linux ft3683g_power_on()

      ControllerContext->MaxFingers = MAX_TOUCHES;
      ControllerContext->SpiDisabled = FALSE;

      if (FtBreadcrumbIsSpiDisabled(ControllerContext->FxDevice))
      {
            ControllerContext->SpiDisabled = TRUE;
            FtBreadcrumbSetDeviceStage(ControllerContext->FxDevice, 23, L"ChipIdPoll:SkippedByFtDisableSpi", STATUS_SUCCESS);
            return STATUS_SUCCESS;
      }

      interval.QuadPart = -(LONGLONG)postResetSettleMs * 10000;
      KeDelayExecutionThread(KernelMode, FALSE, &interval);

      for (attempts = 1; attempts <= FTS_CHIP_ID_POLL_ATTEMPTS; attempts++)
      {
            BOOLEAN notReady;

            chipId[0] = 0;
            chipId[1] = 0;
            command = FTS_REG_CHIP_ID;
            status = FTS_Read(SpbContext, &command, &chipId[0], 1);
            if (NT_SUCCESS(status))
            {
                  command = FTS_REG_CHIP_ID2;
                  status = FTS_Read(SpbContext, &command, &chipId[1], 1);
            }

            FtBreadcrumbSetSpiStatus(ControllerContext->FxDevice, status);
            FtBreadcrumbSetDeviceStage(ControllerContext->FxDevice, 34, L"ChipIdPoll:ReadDone", status);

            // Not ready: read failed, or both bytes are 0x00/0xFF sentinels.
            notReady = !NT_SUCCESS(status) ||
                       ((chipId[0] == 0x00 || chipId[0] == 0xFF) &&
                        (chipId[1] == 0x00 || chipId[1] == 0xFF));

            if (!notReady)
            {
                  break;
            }

            status = STATUS_DEVICE_NOT_READY;
            FtBreadcrumbSetDeviceStage(ControllerContext->FxDevice, 34, L"ChipIdPoll:NotReady", status);
            if (attempts < FTS_CHIP_ID_POLL_ATTEMPTS)
            {
                  interval.QuadPart = -(LONGLONG)FTS_CHIP_ID_POLL_INTERVAL_MS * 10000;
                  KeDelayExecutionThread(KernelMode, FALSE, &interval);
            }
      }

      // A fully exhausted loop leaves attempts at 6 (post-increment).
      if (attempts > FTS_CHIP_ID_POLL_ATTEMPTS)
      {
            attempts = FTS_CHIP_ID_POLL_ATTEMPTS;
      }
      FtBreadcrumbSetChipTries(ControllerContext->FxDevice, attempts);

      if (NT_SUCCESS(status))
      {
            if (chipId[0] == FTS_CHIP_ID_HIGH &&
                (chipId[1] == FTS_CHIP_ID_LOW_NORMAL ||
                 chipId[1] == FTS_CHIP_ID_LOW_ROM ||
                 chipId[1] == FTS_CHIP_ID_LOW_LEGACY))
            {
                  if (chipId[1] == FTS_CHIP_ID_LOW_ROM)
                  {
                        chipMode = FTS_CHIP_MODE_ROM;
                  }
                  else if (chipId[1] == FTS_CHIP_ID_LOW_NORMAL)
                  {
                        chipMode = FTS_CHIP_MODE_NORMAL;
                  }
            }
            else
            {
                  status = STATUS_DEVICE_NOT_READY;
                  FtBreadcrumbSetDeviceStage(ControllerContext->FxDevice, 34, L"ChipIdPoll:Mismatch", status);
            }
      }

      FtBreadcrumbSetChipMode(ControllerContext->FxDevice, chipMode);
      FtBreadcrumbSetChipId(ControllerContext->FxDevice, chipId[0], chipId[1]);
      FtBreadcrumbSetLastStatus(ControllerContext->FxDevice, status);
      FtBreadcrumbSetDeviceStage(ControllerContext->FxDevice, 23, L"ChipIdPoll", status);

      if (!NT_SUCCESS(status))
      {
            Trace(TRACE_LEVEL_ERROR, TRACE_INTERRUPT,
                  "FT3683G application not ready, ID: 0x%02x%02x, status: 0x%08lX",
                  chipId[0], chipId[1], status);
            // garnet deviation: do NOT fail the device start on a chip-ID
            // mismatch/timeout. A hard failure here aborts D0Entry before
            // any further breadcrumb (or the bus/SPI state itself) can be
            // observed; SP12/GPI/minipep are confirmed OK independently,
            // so the open question is this chip's SPI response, not the
            // bus. FtChipId/FtSpiStatus/FtLastStatus above already record
            // the failure for diagnosis - let the device start anyway.
            //
            // After exhausting the poll above, go inert instead of
            // leaving interrupts live on an unresponsive/wedged bus -
            // ServiceInterrupts (ftinternal.c) and the ISR check
            // SpiDisabled and stop issuing SPI transfers.
            FtBreadcrumbSetDeviceStage(ControllerContext->FxDevice, 35, L"ChipIdPoll:GoingInert", status);
            ControllerContext->SpiDisabled = TRUE;
            FtBreadcrumbSetDeviceStage(ControllerContext->FxDevice, 23, L"ChipIdPoll:Inert", status);
            return STATUS_SUCCESS;
      }

      if (chipMode == FTS_CHIP_MODE_ROM)
      {
            Trace(TRACE_LEVEL_INFORMATION, TRACE_INTERRUPT,
                  "FT3683G chip ID 0x%02x%02x confirmed: ROM/boot mode", chipId[0], chipId[1]);
      }
      else
      {
            Trace(TRACE_LEVEL_INFORMATION, TRACE_INTERRUPT,
                  "FT3683G chip ID confirmed: 0x%02x%02x", chipId[0], chipId[1]);
      }

#if !FT_DIAG
      ControllerContext->ChipId = (USHORT)(((USHORT)chipId[0] << 8) | chipId[1]);
#endif

      // G29b: only now arm the interrupt OnInterruptEnable left masked.
      TchArmInterruptAfterChipId(ControllerContext->FxDevice);

      return status;
}

NTSTATUS
Ft3683ReadFrame(
      IN VOID* ControllerContext,
      IN SPB_CONTEXT* SpbContext,
      IN DETECTED_OBJECTS* Data
)
/*++

Routine Description:

      This routine reads raw touch messages from hardware. If there is
      no touch data available (if a non-touch interrupt fired), the
      function will not return success and no touch data was transferred.

Arguments:

      ControllerContext - Touch controller context
      SpbContext - SPI (SPB) target context
      Data - decoded contacts (zeroed first)

Return Value:

      NTSTATUS, where only success indicates data was returned

--*/
/*++

  garnet FT3683G SPI v2 report format (8 bytes/contact, 4-byte header),
  NOT FT3658U's 6-byte/3-byte-header layout. Verified against the public
  garnet-linux focaltech_ft3683g.c driver (ft3683g_irq, garnet-linux/linux
  commit 6732aa83), ported independently (not copied: that file is
  GPL-2.0, this driver is MIT).

  point[0] is the FTS_Read address placeholder (not device data); received
  bytes start at point[1]. Header: point[1]=reserved, point[2]=
  (protocol<<4)|contactCount. Record base for contact i (0-based) is
  FTS_TOUCH_HEADER_LENGTH + FTS_TOUCH_RECORD_LENGTH*i + 1 (that +1 is the
  same point[0] placeholder offset). Per record: XH=point[base+0],
  XL=point[base+1], YH=point[base+2], YL=point[base+3]; event=XH>>6;
  id=YH>>4; X=((XH&0xF)<<8)|XL; Y=((YH&0xF)<<8)|YL (12-bit fields, 0-4095).

--*/
{
      NTSTATUS status;
      UINT8 point[FTS_TOUCH_BUFFER_LENGTH] = { 0 };
      UINT8 protocol;
      UINT8 pointCount = 0;
      UINT8 activeCount = 0;
      UINT32 seenIds = 0;

      RtlZeroMemory(Data, sizeof(*Data));
      point[0] = FTS_REG_TOUCH_DATA;

      status = FTS_Read(SpbContext, point, point + 1, sizeof(point) - 1);
      FtBreadcrumbSetSpiStatus(((FT3683_CONTROLLER_CONTEXT*)ControllerContext)->FxDevice, status);
      if (!NT_SUCCESS(status)) {
          Trace(TRACE_LEVEL_ERROR, TRACE_INTERRUPT, "failed to read finger status data 0x%08lX", status);
          goto exit;
      }

      // 1.0.10.0: header 0xFF (FW_INIT / no-touch frame) = all lifted.
      // Data is zeroed (all NOT_PRESENT); report.c lifts every SlotValid
      // contact with tip=0. Mainline: buf[1]==0xFF -> empty sync.
      if (point[2] == 0xFF)
      {
            status = STATUS_SUCCESS;
            goto exit;
      }

      protocol = (point[2] >> 4) & 0x0F;
      pointCount = point[2] & 0x0F;
      if (protocol != FTS_PROTOCOL_V2)
      {
            status = STATUS_DATA_ERROR;
            goto exit;
      }
      if (pointCount > MAX_TOUCHES)
      {
            pointCount = MAX_TOUCHES;
      }

      // 1.0.10.0: bad records are skipped, never the whole frame (a
      // rejected frame would drop lifts -> stuck contact).
      for (UINT32 slot = 0; slot < pointCount; slot++)
      {
            UINT32 base = FTS_TOUCH_HEADER_LENGTH + FTS_TOUCH_RECORD_LENGTH * slot + 1;
            UINT8 xh = point[base + 0];
            UINT8 xl = point[base + 1];
            UINT8 yh = point[base + 2];
            UINT8 yl = point[base + 3];
            UINT8 inputId = yh >> 4;
            UINT8 event = xh >> 6;

            if (inputId >= MAX_TOUCHES || (seenIds & (1UL << inputId)) != 0)
            {
                  continue;
            }
            seenIds |= 1UL << inputId;

            if (event == FOCAL_TECH_EVENT_PRESS_DOWN || event == FOCAL_TECH_EVENT_CONTACT)
            {
                  // Wire = display px (factor 1); clamp, don't reject.
                  int positionX = ((xh & 0x0F) << 8) | xl;
                  int positionY = ((yh & 0x0F) << 8) | yl;

                  if (positionX >= FTS_TOUCH_X_RANGE)
                  {
                        positionX = FTS_TOUCH_X_RANGE - 1;
                  }
                  if (positionY >= FTS_TOUCH_Y_RANGE)
                  {
                        positionY = FTS_TOUCH_Y_RANGE - 1;
                  }

                  Data->States[inputId] = OBJECT_STATE_FINGER_PRESENT_WITH_ACCURATE_POS;
                  Data->Positions[inputId].X = positionX;
                  Data->Positions[inputId].Y = positionY;
                  activeCount++;
            }
            // LIFT_UP (1): slot stays NOT_PRESENT -> report.c sends tip=0.
            // NONE (3): ignored record.
      }

      UNREFERENCED_PARAMETER(activeCount);
      status = STATUS_SUCCESS;

#if FT_DIAG
    FtFrameRingAppend(
        ((FT3683_CONTROLLER_CONTEXT*)ControllerContext)->FxDevice,
        pointCount,
        &point[1],
        FTS_TOUCH_HEADER_LENGTH + MAX_TOUCHES * FTS_TOUCH_RECORD_LENGTH);
#endif

exit:
    return status;
}

NTSTATUS
TchServiceObjectInterrupts(
      IN FT3683_CONTROLLER_CONTEXT* ControllerContext,
      IN SPB_CONTEXT* SpbContext,
      IN PREPORT_CONTEXT ReportContext
)
{
      NTSTATUS status = STATUS_SUCCESS;
      DETECTED_OBJECTS data;

      RtlZeroMemory(&data, sizeof(data));

      //
      // See if new touch data is available
      //
      status = Ft3683ReadFrame(
            ControllerContext,
            SpbContext,
            &data
      );

       if (!NT_SUCCESS(status))
       {
             TchNoteFrameFailure(ControllerContext->FxDevice, status);
             Trace(
                  TRACE_LEVEL_VERBOSE,
                  TRACE_SAMPLES,
                  "No object data to report - 0x%08lX",
                  status);

             goto exit;
       }
       TchNoteFrameSuccess(ControllerContext->FxDevice);

      status = ReportObjects(
            ReportContext,
            data);

      if (!NT_SUCCESS(status))
      {
            Trace(
                  TRACE_LEVEL_VERBOSE,
                  TRACE_SAMPLES,
                  "Error while reporting objects - 0x%08lX",
                  status);

            goto exit;
      }

      FtBreadcrumbIncrementReportCount(ControllerContext->FxDevice);

exit:
      return status;
}


NTSTATUS
Ft3683ServiceInterrupts(
      IN FT3683_CONTROLLER_CONTEXT* ControllerContext,
      IN SPB_CONTEXT* SpbContext,
      IN PREPORT_CONTEXT ReportContext
)
{
      NTSTATUS status = STATUS_SUCCESS;

      // G29: inert mode (FtDisableSpi or a failed first chip-ID probe) -
      // no further SPI I/O, no retry storm on every IRQ.
      if (ControllerContext->SpiDisabled)
      {
            return STATUS_SUCCESS;
      }

      WdfWaitLockAcquire(ControllerContext->ControllerLock, NULL);
      if (ControllerContext->DevicePowerState == PowerDeviceD0 && !ControllerContext->DisplayOff)
      {
            status = TchServiceObjectInterrupts(ControllerContext, SpbContext, ReportContext);
            FtBreadcrumbSetLastStatus(ControllerContext->FxDevice, status);
      }
      WdfWaitLockRelease(ControllerContext->ControllerLock);
      return status;
}

NTSTATUS
Ft3683ChangeChargerConnectedState(
    IN FT3683_CONTROLLER_CONTEXT* ControllerContext,
    IN SPB_CONTEXT* SpbContext,
    IN UCHAR ChargerConnectedState
)
/*++

  garnet deviation: does not write FTS_REG_CHARGER_MODE_ENABLE (0x8B) -
  whether that FT3658U register write is safe on FT3683G silicon is
  UNKNOWN (see Ft3683ProbeChipId). State is tracked for completeness
  only; no SPI transfer is issued.

--*/
{
      UNREFERENCED_PARAMETER(SpbContext);

      WdfWaitLockAcquire(ControllerContext->ControllerLock, NULL);
      ControllerContext->ChargerConnected = (ChargerConnectedState != 0);
      WdfWaitLockRelease(ControllerContext->ControllerLock);

      return STATUS_SUCCESS;
}

NTSTATUS
Ft3683ChangeSleepState(
    IN FT3683_CONTROLLER_CONTEXT* ControllerContext,
    IN SPB_CONTEXT* SpbContext,
    IN UCHAR SleepState
)
{
      UINT8 command[2] = { FTS_REG_POWER_MODE, FTS_POWER_MODE_SLEEP };
      NTSTATUS status;

      if (SleepState == FT3683_SLEEP_MODE_SLEEPING)
      {
            return FTS_Write(SpbContext, command, sizeof(command));
      }
      if (SleepState != FT3683_SLEEP_MODE_OPERATING)
      {
            return STATUS_INVALID_PARAMETER;
      }

      status = TchResetController(ControllerContext->FxDevice);
      if (!NT_SUCCESS(status))
      {
            return status;
      }
      return TchStartDevice(ControllerContext, SpbContext);
}

NTSTATUS
Ft3683GetFirmwareVersion(
    IN FT3683_CONTROLLER_CONTEXT* ControllerContext,
    IN SPB_CONTEXT* SpbContext
)
{
      UINT8 command = FTS_REG_FW_VERSION;
      NTSTATUS status = FTS_Read(SpbContext, &command, &ControllerContext->FirmwareVersion, 1);

      if (NT_SUCCESS(status))
      {
            Trace(TRACE_LEVEL_INFORMATION, TRACE_INTERRUPT,
                  "FT3683G application ID: 0x5672, firmware version: 0x%02x",
                  ControllerContext->FirmwareVersion);
      }
      return status;
}
