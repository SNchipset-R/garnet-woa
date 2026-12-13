/* Minimal \Device\AMSSStats for qcwlan7180 (normally provided by qcsubsys7180).
 * IOCTL 0x81290800 (kernel callers only): in = {GUID id; u64 size, low, high,
 * boundary; u32 cache} (>= 0x38), out = 8-byte kernel VA of a provider-owned
 * buffer. We always return NULL: the miniport then allocates its own aux buffer
 * and skips the state block; MSA comes from the third _CRS memory entry.
 * See docs/informes/WIFI_WCN399X_PLAN.md. */
#include <ntddk.h>

#define AMSS_IOCTL 0x81290800u

static NTSTATUS complete(PIRP irp, NTSTATUS status, ULONG_PTR info) {
    irp->IoStatus.Status = status;
    irp->IoStatus.Information = info;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}
static NTSTATUS open_close(PDEVICE_OBJECT dev, PIRP irp) {
    UNREFERENCED_PARAMETER(dev);
    return complete(irp, STATUS_SUCCESS, 0);
}
static NTSTATUS ioctl(PDEVICE_OBJECT dev, PIRP irp) {
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    UNREFERENCED_PARAMETER(dev);
    if (irp->RequestorMode != KernelMode ||
        s->Parameters.DeviceIoControl.IoControlCode != AMSS_IOCTL ||
        s->Parameters.DeviceIoControl.InputBufferLength < 0x38 ||
        s->Parameters.DeviceIoControl.OutputBufferLength < sizeof(ULONG64))
        return complete(irp, STATUS_INVALID_DEVICE_REQUEST, 0);
    *(PULONG64)irp->AssociatedIrp.SystemBuffer = 0;
    return complete(irp, STATUS_SUCCESS, sizeof(ULONG64));
}
static VOID unload(PDRIVER_OBJECT driver) {
    IoDeleteDevice(driver->DeviceObject);
}
NTSTATUS DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry) {
    UNICODE_STRING name = RTL_CONSTANT_STRING(L"\\Device\\AMSSStats");
    PDEVICE_OBJECT device;
    NTSTATUS st;

    UNREFERENCED_PARAMETER(registry);
    st = IoCreateDevice(driver, 0, &name, FILE_DEVICE_UNKNOWN,
                        FILE_DEVICE_SECURE_OPEN, FALSE, &device);
    if (!NT_SUCCESS(st)) return st;
    driver->MajorFunction[IRP_MJ_CREATE] = open_close;
    driver->MajorFunction[IRP_MJ_CLOSE] = open_close;
    driver->MajorFunction[IRP_MJ_CLEANUP] = open_close;
    driver->MajorFunction[IRP_MJ_DEVICE_CONTROL] = ioctl;
    driver->DriverUnload = unload;
    device->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}
