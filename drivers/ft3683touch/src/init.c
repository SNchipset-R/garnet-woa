/*++
    Copyright (c) Microsoft Corporation. All Rights Reserved.
    Copyright (c) Bingxing Wang. All Rights Reserved.
    Copyright (c) LumiaWoA authors. All Rights Reserved.

	Module Name:

		init.c

	Abstract:

		FT3683G controller start/stop and context allocation

	Environment:

		Kernel mode

	Revision History:

--*/

#include <_spb.h>
#include <chip/ftinternal.h>
#include <breadcrumbs.h>

NTSTATUS
TchStartDevice(
	IN VOID* ControllerContext,
	IN SPB_CONTEXT* SpbContext
)
/*++

  Routine Description:

	This routine is called in response to the KMDF prepare hardware call
	to initialize the touch controller for use.

  Arguments:

	ControllerContext - A pointer to the current touch controller
	context

	SpbContext - SPI (SPB) target context

  Return Value:

	NTSTATUS indicating success or failure

--*/
{
	FT3683_CONTROLLER_CONTEXT* controller;
	NTSTATUS status;

	controller = (FT3683_CONTROLLER_CONTEXT*)ControllerContext;
	status = STATUS_SUCCESS;

	//
	// Chip-ID probe; arms the IRQ on success, goes inert on failure
	//
	status = Ft3683ProbeChipId(
		ControllerContext,
		SpbContext);

	if (!NT_SUCCESS(status))
	{
		Trace(
			TRACE_LEVEL_ERROR,
			TRACE_INTERRUPT,
			"Could not configure chip - 0x%08lX",
			status);

		goto exit;
	}

	//
	// Read and store the firmware version
	//
	status = Ft3683GetFirmwareVersion(
		ControllerContext,
		SpbContext);

#if !FT_DIAG
	// 1.0.11.0 release: one-time init telemetry (PASSIVE, D0Entry path).
	// Skipped when inert (no confirmed chip ID).
	if (!controller->SpiDisabled && !controller->TelemetryPublished)
	{
		controller->TelemetryPublished = TRUE;
		FtTelemetryPublishInit(controller->FxDevice, controller->ChipId,
			(BOOLEAN)NT_SUCCESS(status), controller->FirmwareVersion);
	}
#endif

	if (!NT_SUCCESS(status))
	{
		Trace(
			TRACE_LEVEL_ERROR,
			TRACE_INIT,
			"Could not get FT3683G firmware version - 0x%08lX",
			status);
		goto exit;
	}

exit:
	return status;
}

NTSTATUS
TchStopDevice(
	IN VOID* ControllerContext,
	IN SPB_CONTEXT* SpbContext
)
/*++

Routine Description:

	This routine cleans up the device that is stopped.

Argument:

	ControllerContext - Touch controller context

	SpbContext - SPI (SPB) target context

Return Value:

	NTSTATUS indicating sucess or failure
--*/
{
	FT3683_CONTROLLER_CONTEXT* controller;

	UNREFERENCED_PARAMETER(SpbContext);

	controller = (FT3683_CONTROLLER_CONTEXT*)ControllerContext;

	return STATUS_SUCCESS;
}

NTSTATUS
TchAllocateContext(
	OUT VOID** ControllerContext,
	IN WDFDEVICE FxDevice
)
/*++

Routine Description:

	This routine allocates a controller context.

Argument:

	ControllerContext - Touch controller context
	FxDevice - Framework device object

Return Value:

	NTSTATUS indicating sucess or failure
--*/
{
	FT3683_CONTROLLER_CONTEXT* context;
	NTSTATUS status;
	
	context = ExAllocatePoolWithTag(
		NonPagedPoolNx,
		sizeof(FT3683_CONTROLLER_CONTEXT),
		TOUCH_POOL_TAG);

	if (NULL == context)
	{
		Trace(
			TRACE_LEVEL_ERROR,
			TRACE_INIT,
			"Could not allocate controller context!");

		status = STATUS_UNSUCCESSFUL;
		goto exit;
	}

	RtlZeroMemory(context, sizeof(FT3683_CONTROLLER_CONTEXT));
	context->FxDevice = FxDevice;

	//
	// Allocate a WDFWAITLOCK for guarding access to the
	// controller HW and driver controller context
	//
	status = WdfWaitLockCreate(
		WDF_NO_OBJECT_ATTRIBUTES,
		&context->ControllerLock);

	if (!NT_SUCCESS(status))
	{
		Trace(
			TRACE_LEVEL_ERROR,
			TRACE_INIT,
			"Could not create lock - 0x%08lX",
			status);

		TchFreeContext(context);
		goto exit;

	}

	*ControllerContext = context;

exit:

	return status;
}

NTSTATUS
TchFreeContext(
	IN VOID* ControllerContext
)
/*++

Routine Description:

	This routine frees a controller context.

Argument:

	ControllerContext - Touch controller context

Return Value:

	NTSTATUS indicating sucess or failure
--*/
{
	FT3683_CONTROLLER_CONTEXT* controller;

	controller = (FT3683_CONTROLLER_CONTEXT*)ControllerContext;

	if (controller != NULL)
	{

		if (controller->ControllerLock != NULL)
		{
			WdfObjectDelete(controller->ControllerLock);
		}

		ExFreePoolWithTag(controller, TOUCH_POOL_TAG);
	}

	return STATUS_SUCCESS;
}
