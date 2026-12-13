#!/usr/bin/env python3
"""qcpmic7280.sys PM6450 subtype patch (garnet). Run with python3 -I.

Maps PMIC REVID subtype 0x4D (PM6450, SID1) to model 0x30 (PM7325) in the
subtype gate of qcpmic7280.sys 1.0.4056.4400, strips the old Authenticode
signature and recomputes the PE checksum. Output is UNSIGNED; sign on device
(tools/win/qcpmic_swap.ps1).

usage: qcpmic_patch.py <original qcpmic7280.sys> <output.sys>
Design/review: drivers/qcpmic-patch/README.md
"""
import hashlib
import struct
import sys

ORIG_SHA = "541b974b313654458e38c052a2c98b2fb26d646d08cf6843c3f95383483aaabd"
OUT_SHA = "ed8e1e91a7e5d54b6ff63571cf7eb407f197cfa8902d43409f681af7d09420a0"
PATCH_OFF = 0x1E358  # RVA 0x1EF58 (.text VA 0x1000, raw 0x400)
OLD = bytes.fromhex("680240F91F0113EB00010054E86240F9")  # ldr x8,[x19]; cmp x8,x19; b.eq 1EF80; ldr x8,[x23,#0xc0]
NEW = bytes.fromhex("BF3401712101005405068052F3FFFF17")  # cmp w5,#0x4d; b.ne 1EF80; mov w5,#0x30; b 1EF30
SECDIR = 0x1A8       # IMAGE_DIRECTORY_ENTRY_SECURITY {off,size}
CERT = (0x51A00, 0x4E80)
CHK = 0x158          # OptionalHeader.CheckSum


def pe_checksum(b):
    s = 0
    for i in range(0, len(b) - 1, 2):
        if i in (CHK, CHK + 2):
            continue
        s += struct.unpack_from("<H", b, i)[0]
        s = (s & 0xFFFF) + (s >> 16)
    if len(b) % 2:
        s += b[-1]
        s = (s & 0xFFFF) + (s >> 16)
    s = (s & 0xFFFF) + (s >> 16)
    return s + len(b)


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    src, dst = sys.argv[1], sys.argv[2]
    d = bytearray(open(src, "rb").read())
    h = hashlib.sha256(d).hexdigest()
    print("input  sha256", h)
    if h != ORIG_SHA:
        sys.exit("ERROR: input is not qcpmic7280.sys 1.0.4056.4400 (%s)" % ORIG_SHA)
    if d[PATCH_OFF:PATCH_OFF + 16] != OLD:
        sys.exit("ERROR: unexpected bytes at patch offset")
    if struct.unpack_from("<II", d, SECDIR) != CERT or len(d) != sum(CERT):
        sys.exit("ERROR: unexpected security directory layout")
    if struct.unpack_from("<I", d, CHK)[0] != pe_checksum(d):
        sys.exit("ERROR: original checksum mismatch (checksum routine wrong?)")
    d[PATCH_OFF:PATCH_OFF + 16] = NEW
    struct.pack_into("<II", d, SECDIR, 0, 0)
    del d[CERT[0]:]
    c = pe_checksum(d)
    struct.pack_into("<I", d, CHK, c)
    h2 = hashlib.sha256(d).hexdigest()
    print("output sha256", h2, "checksum 0x%X size 0x%X" % (c, len(d)))
    if h2 != OUT_SHA:
        sys.exit("ERROR: output hash != expected %s (not written)" % OUT_SHA)
    with open(dst, "wb") as f:
        f.write(d)
    print("OK written", dst)


if __name__ == "__main__":
    main()
