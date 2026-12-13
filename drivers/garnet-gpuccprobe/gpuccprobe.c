/* Garnet GPUCC read-only probe (G95-B Windows check).
 * One IOCTL: maps GPU_CC page 0x3d99000 READONLY, single-reads CX GDSCR
 * (+0x108) and CX HW_STATUS (+0x53c). No writes, no loops, no user address.
 * Pattern: drivers/garnet-smemprobe (MmMapIoSpaceEx READONLY). */
#include <ntddk.h>

#define GPUCC_READ CTL_CODE(FILE_DEVICE_UNKNOWN, 0x803, METHOD_BUFFERED, FILE_READ_DATA)
#define GPUCC_PAGE_BASE 0x3d99000ULL
#define GPUCC_PAGE_SIZE 0x1000u
#define GDSCR_OFF 0x108u /* 0x3d99108 CX GDSCR */
#define HW_OFF 0x53cu    /* 0x3d9953c CX HW_STATUS */

typedef struct { ULONG gdscr, hw; } GPUCC_REPLY;
C_ASSERT(sizeof(GPUCC_REPLY) == 8);

static UNICODE_STRING linkname = RTL_CONSTANT_STRING(L"\\DosDevices\\GarnetGpucc");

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
    GPUCC_REPLY *reply = (GPUCC_REPLY *)irp->AssociatedIrp.SystemBuffer;
    PHYSICAL_ADDRESS address;
    PVOID mapping;
    UNREFERENCED_PARAMETER(dev);
    if (s->Parameters.DeviceIoControl.IoControlCode != GPUCC_READ ||
        s->Parameters.DeviceIoControl.InputBufferLength != 0 ||
        s->Parameters.DeviceIoControl.OutputBufferLength != sizeof(*reply) || !reply)
        return complete(irp, STATUS_INVALID_PARAMETER, 0);
    address.QuadPart = GPUCC_PAGE_BASE;
    mapping = MmMapIoSpaceEx(address, GPUCC_PAGE_SIZE, PAGE_READONLY);
    if (!mapping) return complete(irp, STATUS_INSUFFICIENT_RESOURCES, 0);
    reply->gdscr = READ_REGISTER_ULONG((volatile ULONG *)((PUCHAR)mapping + GDSCR_OFF));
    reply->hw = READ_REGISTER_ULONG((volatile ULONG *)((PUCHAR)mapping + HW_OFF));
    MmUnmapIoSpace(mapping, GPUCC_PAGE_SIZE);
    DbgPrint("GarnetGpucc: gdscr=%08x hw=%08x\n", reply->gdscr, reply->hw);
    return complete(irp, STATUS_SUCCESS, sizeof(*reply));
}
static VOID unload(PDRIVER_OBJECT driver) {
    IoDeleteSymbolicLink(&linkname);
    IoDeleteDevice(driver->DeviceObject);
}
NTSTATUS DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry) {
    UNICODE_STRING name = RTL_CONSTANT_STRING(L"\\Device\\GarnetGpucc");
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
