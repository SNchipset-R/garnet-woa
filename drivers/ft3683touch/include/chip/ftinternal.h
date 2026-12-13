/*++
	Copyright (c) Microsoft Corporation. All Rights Reserved.
	Sample code. Dealpoint ID #843729.

	Module Name:

		ftinternal.h

	Abstract:

		FT3683G chip types/definitions (SPI v2 frame, controller context).

	Environment:

		Kernel mode

	Revision History:

--*/

#pragma once

#include <wdm.h>
#include <wdf.h>
#include <controller.h>
#include <resolutions.h>
#include <report.h>

#define FTS_CMD_START1  0x55
#define FTS_CMD_START2  0xAA
#define FTS_CMD_READ_ID 0x90

#define FTS_REG_CHIP_ID 0xA3
#define FTS_REG_CHIP_ID2 0x9F
#define FTS_REG_FW_VERSION 0xA6
#define FTS_REG_POWER_MODE 0xA5
#define FTS_REG_GESTURE_ENABLE 0xD0
#define FTS_REG_DIFFDATA_ENABLE 0x9E
#define FTS_REG_CHARGER_MODE_ENABLE 0x8B
#define FTS_REG_TOUCH_DATA 0x01
#define FTS_POWER_MODE_SLEEP 0x03
// Chip ID (regs 0xA3/0x9F). garnet vendor ctype table expects 0x56/0x52
// (normal) and 0x56/0xB2 (ROM/boot); docs/informes/_research_fts_spi.md:17.
// Mainline FT3683G's 0x56/0x72 stays accepted (harmless legacy value).
#define FTS_CHIP_ID_HIGH 0x56
#define FTS_CHIP_ID_LOW_NORMAL 0x52
#define FTS_CHIP_ID_LOW_ROM 0xB2
#define FTS_CHIP_ID_LOW_LEGACY 0x72
// FtChipMode registry values: raw ID is always kept in FtChipId.
#define FTS_CHIP_MODE_OTHER 0
#define FTS_CHIP_MODE_NORMAL 1
#define FTS_CHIP_MODE_ROM 2
// FT3683G SPI v2 report: 4-byte header (reserved, protocol<<4|count, 2
// unused) then MAX_TOUCHES * 8-byte records, read in one FTS_Read(reg 0x01)
// starting at the "point" buffer's byte 1 (byte 0 is the FTS_Read address
// placeholder, not device data) -- ft3683g_irq()/FT3683G_TOUCH_* in the
// reference driver cited above, not FT3658U's 6-byte/3-byte-header layout.
// FT3683G v2: 12-bit wire fields already in display pixels (1.0.9.0 live
// frames: 691,1549 on 1220x2712). 1.0.10.0: no x16 super-resolution.
#define FTS_TOUCH_WIRE_RANGE 4096
#define FTS_TOUCH_X_RANGE 1220
#define FTS_TOUCH_Y_RANGE 2712
#define FTS_TOUCH_HEADER_LENGTH 4
#define FTS_TOUCH_RECORD_LENGTH 8
#define FTS_PROTOCOL_V2 0x02
#define FTS_TOUCH_BUFFER_LENGTH \
    (MAX_TOUCHES * FTS_TOUCH_RECORD_LENGTH + FTS_TOUCH_HEADER_LENGTH + 1)

// Ignore warning C4152: nonstandard extension, function/data pointer conversion in expression
#pragma warning (disable : 4152)

// Ignore warning C4201: nonstandard extension used : nameless struct/union
#pragma warning (disable : 4201)

// Ignore warning C4201: nonstandard extension used : bit field types other than in
#pragma warning (disable : 4214)

// Ignore warning C4324: 'xxx' : structure was padded due to __declspec(align())
#pragma warning (disable : 4324)


typedef enum _FOCAL_TECH_EVENT_FLAG
{
      FOCAL_TECH_EVENT_PRESS_DOWN = 0,
      FOCAL_TECH_EVENT_LIFT_UP = 1,
      FOCAL_TECH_EVENT_CONTACT = 2,
      FOCAL_TECH_EVENT_NONE = 3
} FOCAL_TECH_EVENT_FLAG;

typedef struct _FT3683_CONTROLLER_CONTEXT
{
	WDFDEVICE FxDevice;
	WDFWAITLOCK ControllerLock;

	//
	// Power state
	//
	DEVICE_POWER_STATE DevicePowerState;

    BOOLEAN DisplayOff;
    BOOLEAN ChargerConnected;

	BYTE MaxFingers;

	UCHAR FirmwareVersion;

    // G29: set once the chip-ID probe is given up on (or FtDisableSpi is
    // set at boot) - no further SPI transfers are issued for this boot.
    BOOLEAN SpiDisabled;

    // 1.0.11.0 release telemetry: confirmed chip ID; publish-once flag
    // (context lives PrepareHardware..ReleaseHardware, so once per start).
    USHORT ChipId;
    BOOLEAN TelemetryPublished;
} FT3683_CONTROLLER_CONTEXT;

NTSTATUS
Ft3683ProbeChipId(
	IN FT3683_CONTROLLER_CONTEXT* ControllerContext,
	IN SPB_CONTEXT* SpbContext
);

NTSTATUS
Ft3683ServiceInterrupts(
	IN FT3683_CONTROLLER_CONTEXT* ControllerContext,
	IN SPB_CONTEXT* SpbContext,
	IN PREPORT_CONTEXT ReportContext
);

// Ft3683ChangeSleepState() argument.
#define FT3683_SLEEP_MODE_OPERATING  0
#define FT3683_SLEEP_MODE_SLEEPING   1

NTSTATUS
Ft3683ChangeChargerConnectedState(
    IN FT3683_CONTROLLER_CONTEXT* ControllerContext,
    IN SPB_CONTEXT* SpbContext,
    IN UCHAR ChargerConnectedState
);

NTSTATUS
Ft3683ChangeSleepState(
    IN FT3683_CONTROLLER_CONTEXT* ControllerContext,
    IN SPB_CONTEXT* SpbContext,
    IN UCHAR SleepState
);

NTSTATUS
Ft3683GetFirmwareVersion(
    IN FT3683_CONTROLLER_CONTEXT* ControllerContext,
    IN SPB_CONTEXT* SpbContext
);
