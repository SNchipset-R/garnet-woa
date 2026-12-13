/* Garnet cmd-db read-only probe (G95-B follow-up).
 * One IOCTL: maps reserved DRAM 0x80860000+0x20000 READONLY, copies to user.
 * Allowlisted range only; no writes, no user address. Pattern: garnet-smemprobe. */
#include <ntddk.h>

#define CMDD_SIZE 0x20000u
#define CMDD_READ CTL_CODE(FILE_DEVICE_UNKNOWN, 0x804, METHOD_BUFFERED, FILE_READ_DATA)
#define CMDD_BASE 0x80860000ULL

static UNICODE_STRING linkname = RTL_CONSTANT_STRING(L"\\DosDevices\\GarnetCmddb");

static NTSTATUS complete(PIRP irp, NTSTATUS status, ULONG_PTR size) {
    irp->IoStatus.Status = status;
    irp->IoStatus.Information = size;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}
static NTSTATUS open_close(PDEVICE_OBJECT dev, PIRP irp) {
    UNREFERENCED_PARAMETER(dev);
    if (IoGetCurrentIrpStackLocation(irp)->MajorFunction == IRP_MJ_CREATE &&
        !SeSinglePrivilegeCheck(RtlConvertLongToLuid(SE_DEBUG_PRIVILEGE), irp->RequestorMode))
        return complete(irp, STATUS_PRIVILEGE_NOT_HELD, 0);
    return complete(irp, STATUS_SUCCESS, 0);
}
static NTSTATUS ioctl(PDEVICE_OBJECT dev, PIRP irp) {
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    PHYSICAL_ADDRESS address;
    PVOID mapping;
    UNREFERENCED_PARAMETER(dev);
    if (s->Parameters.DeviceIoControl.IoControlCode != CMDD_READ ||
        s->Parameters.DeviceIoControl.InputBufferLength != 0 ||
        s->Parameters.DeviceIoControl.OutputBufferLength != CMDD_SIZE ||
        !irp->AssociatedIrp.SystemBuffer)
        return complete(irp, STATUS_INVALID_PARAMETER, 0);
    address.QuadPart = CMDD_BASE;
    mapping = MmMapIoSpaceEx(address, CMDD_SIZE, PAGE_READONLY);
    if (!mapping) return complete(irp, STATUS_INSUFFICIENT_RESOURCES, 0);
    RtlCopyMemory(irp->AssociatedIrp.SystemBuffer, mapping, CMDD_SIZE);
    MmUnmapIoSpace(mapping, CMDD_SIZE);
    return complete(irp, STATUS_SUCCESS, CMDD_SIZE);
}
static VOID unload(PDRIVER_OBJECT driver) {
    IoDeleteSymbolicLink(&linkname);
    IoDeleteDevice(driver->DeviceObject);
}
NTSTATUS DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry) {
    UNICODE_STRING name = RTL_CONSTANT_STRING(L"\\Device\\GarnetCmddb");
    PDEVICE_OBJECT device;
    NTSTATUS st;
    UNREFERENCED_PARAMETER(registry);
    st = IoCreateDevice(driver, 0, &name, FILE_DEVICE_UNKNOWN,
                        FILE_DEVICE_SECURE_OPEN, FALSE, &device);
    if (!NT_SUCCESS(st)) return st;
    st = IoCreateSymbolicLink(&linkname, &name);
    if (!NT_SUCCESS(st)) { IoDeleteDevice(device); return st; }
    driver->MajorFunction[IRP_MJ_CREATE] = open_close;
    driver->MajorFunction[IRP_MJ_CLOSE] = open_close;
    driver->MajorFunction[IRP_MJ_DEVICE_CONTROL] = ioctl;
    driver->DriverUnload = unload;
    device->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}
