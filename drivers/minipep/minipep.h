/* garnetminipep: diagnostic BSRC-provider stub. No MMIO, no hardware access. */
#pragma once

#include <ntddk.h>
#include <wdf.h>
#include <pepfx.h>   /* v1: DPM-only PEP plugin; PEPFX avoids legacy pep_x.h defines */

/* {55BECA03-BA2C-4FBC-9EFC-EE8ECA56F0C7}: discoverable device interface class. */
DEFINE_GUID(GUID_MINIPEP_DEVIF,
    0x55beca03, 0xba2c, 0x4fbc, 0x9e, 0xfc, 0xee, 0x8e, 0xca, 0x56, 0xf0, 0xc7);

/* {A0E1DD36-DFB9-4C0E-BBAA-78F0746BE181}: 0x28-byte v1 query interface. */
DEFINE_GUID(GUID_MINIPEP_QUERY,
    0xa0e1dd36, 0xdfb9, 0x4c0e, 0xbb, 0xaa, 0x78, 0xf0, 0x74, 0x6b, 0xe1, 0x81);

typedef NTSTATUS (*PFN_MINIPEP_SUBMIT)(_In_ PVOID Input);

/* ARM64 layout recovered from qcpep/qcspi; exactly 0x28 bytes. */
typedef struct _MINIPEP_INTERFACE_V1 {
    USHORT                  Size;                  /* +0x00 = 0x28 */
    USHORT                  Version;               /* +0x02 = 1 */
    /* +0x04..+0x07: ABI padding */
    PVOID                   Context;               /* +0x08 = NULL */
    PINTERFACE_REFERENCE    InterfaceReference;    /* +0x10 */
    PINTERFACE_DEREFERENCE  InterfaceDereference;  /* +0x18 */
    PFN_MINIPEP_SUBMIT      Submit;                /* +0x20 */
} MINIPEP_INTERFACE_V1, *PMINIPEP_INTERFACE_V1;

C_ASSERT(sizeof(MINIPEP_INTERFACE_V1) == 0x28);

#define MINIPEP_TAG 'pemG'
#define MINIPEP_SNAPSHOT_BYTES 64

EVT_WDF_DRIVER_DEVICE_ADD MinipepEvtDeviceAdd;
