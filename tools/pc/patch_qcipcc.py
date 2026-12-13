#!/usr/bin/env python3
"""qcipcc8280.sys MMIO-base patch for garnet (SM7435 IPCC at 0x0ED18000).
Run with python3 -I. Static-only; no network, no phone, no install.

Rewires the driver's static physical mapping from SC8280XP 0x400000/0xfd000 to
garnet 0x0ED10000/0x9000 so client-0 register accesses land in the real IPCC
page (base+0x8000..+0x8FFF). The old mapping probe reads base+0xfc000, outside
the new mapping, so its guard branch is forced to the success path. Authenticode
is stripped; the PE checksum is recomputed. Output is UNSIGNED: sign on Windows
per drivers/qcipcc-patch/README.md.

usage:
  python3 -I tools/pc/patch_qcipcc.py <original.sys> <output.sys> \
      --expect-sha256 <sha256 of original>

Output must live under drivers/qcipcc-patch/out/ (local, never redistributed).
Design: docs/informes/_qcipcc_re.md + drivers/qcipcc-patch/README.md.
"""
import argparse
import hashlib
import os
import struct
import sys

ORIG_SHA = "bce9d92de4e0af4e3fbe80f66d3d8e2be4191bac5d165e273408212aa30b3502"
CHK = 0x140                 # OptionalHeader.CheckSum (PE32+, optsz 0xF0)
SECDIR = 0x190              # security directory {file offset, dir size}
SEC_OFF, SEC_SIZE = 0x6800, 0x4EF0
CERT_LEN = SEC_SIZE         # WIN_CERTIFICATE.dwLength -> EOF (0xB6F0)

# (file offset, RVA, old bytes, new bytes, purpose)
PATCHES = (
    (0x397C, 0x457C, "a9010035", "0d000014",
     "cbnz w9,0x45b0 -> b 0x45b0: skip probe read at base+0xfc000, force x10=1"),
    (0x3A00, 0x4600, "00d00f00", "00900000",
     "MmMapIoSpaceEx NumberOfBytes 0xfd000 -> 0x9000"),
    (0x4EF0, 0x70F0, "0000400000000000", "0000d10e00000000",
     "MmMapIoSpaceEx PhysicalAddress 0x400000 -> 0x0ED10000"),
)

# --client24 (Wi-Fi gate, 2026-12-07; audit collect/2026-12-07-qcipcc-client24.md):
# accept remote client 24 (WPSS) = raise the 23-client bound to 25 everywhere it
# is fixed. Heads for remote 23/24 fit (+0x10 stride, end before 0x7f00);
# pending words +0x85c/+0x860 lie inside the 0x9000 mapping.
CLIENT24 = tuple(
    (0x4F14 + i * 0x18, 0x7114 + i * 0x18, "17", "19",
     "descriptor local%d +4 remote-client bound 0x17 -> 0x19" % i)
    for i in range(4)
) + (
    (0x2CE8, 0x38E8, "df5e0071", "df660071",
     "pending scan: cmp w22,#0x17 -> #0x19"),
    (0x3890, 0x4490, "f7028052", "37038052",
     "reset cleanup: mov w23,#0x17 -> #0x19"),
)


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


def sha(b):
    return hashlib.sha256(b).hexdigest()


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("input", help="original qcipcc8280.sys (unpatched)")
    ap.add_argument("output", help="patched sys, under drivers/qcipcc-patch/out/")
    ap.add_argument("--expect-sha256", required=True,
                    help="expected sha256 of the ORIGINAL sys (refuse otherwise)")
    ap.add_argument("--client24", action="store_true",
                     help="also accept IPCC remote client 24 (WPSS)")
    ap.add_argument("--output-dir", help="explicit allowed output directory")
    a = ap.parse_args()

    root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    outdir = os.path.realpath(a.output_dir or os.path.join(root, "drivers", "qcipcc-patch", "out"))
    out = os.path.realpath(os.path.abspath(a.output))
    if os.path.commonpath((out, outdir)) != outdir:
        sys.exit("ERROR: output must be under %s" % outdir)

    d = bytearray(open(a.input, "rb").read())
    h = sha(d)
    print("input  sha256", h)
    if h != a.expect_sha256.lower():
        sys.exit("ERROR: input sha256 != --expect-sha256 (refusing)")
    if h != ORIG_SHA:
        sys.exit("ERROR: input is not the known qcipcc8280.sys (%s)" % ORIG_SHA)
    if d[:2] != b"MZ" or struct.unpack_from("<I", d, 0x3C)[0] != 0xE8:
        sys.exit("ERROR: unexpected PE headers")
    if struct.unpack_from("<II", d, SECDIR) != (SEC_OFF, SEC_SIZE):
        sys.exit("ERROR: unexpected Authenticode layout")
    if len(d) != SEC_OFF + CERT_LEN:
        sys.exit("ERROR: unexpected file size")
    if struct.unpack_from("<I", d, CHK)[0] != pe_checksum(d):
        sys.exit("ERROR: original PE checksum mismatch (routine wrong? already patched?)")

    for off, rva, old, new, why in PATCHES + (CLIENT24 if a.client24 else ()):
        oldb, newb = bytes.fromhex(old), bytes.fromhex(new)
        got = bytes(d[off:off + len(oldb)])
        if got != oldb:
            sys.exit("ERROR: offset 0x%X (RVA 0x%X) bytes %s != %s" %
                     (off, rva, got.hex(), old))
        d[off:off + len(newb)] = newb
        print("patch RVA 0x%X file 0x%X: %s -> %s  # %s" % (rva, off, old, new, why))

    struct.pack_into("<II", d, SECDIR, 0, 0)
    del d[SEC_OFF:]
    c = pe_checksum(d)
    struct.pack_into("<I", d, CHK, c)
    outb = bytes(d)
    h2 = sha(outb)
    print("output sha256", h2, "PE checksum 0x%X size 0x%X" % (c, len(d)))

    os.makedirs(outdir, mode=0o700, exist_ok=True)
    with open(out, "wb") as f:
        f.write(outb)
    print("OK written", out)


if __name__ == "__main__":
    main()
