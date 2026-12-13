#!/usr/bin/env python3
"""qcglink7280.sys (yupik G7) TCSR-mutex scope patch for garnet: G7 power callbacks
scan HW mutex locks 1..7 (snapshot + remote-owner zero-write cleanup); G8 (proven
qcglink8280) scans only 2..3. Align both loops to 2..3; SMEM lock 3 paths untouched.
Experimental (BSOD 0x1AA lead, not proven cause). Audit drivers/qcglink7280-garnet/MUTEX_PATCH.md.
Run with python3 -I. Static-only. Output UNSIGNED: sign on Windows.

usage:
  python3 -I tools/pc/patch_qcglink7280.py <qcglink7280.sys> <output.sys> --expect-sha256 <sha>
Output must live under drivers/qcglink7280-garnet/out/.
"""
import argparse
import hashlib
import os
import struct
import sys

ORIG_SHA = "f5310c867ac725f7d7c167b8e2f23df3e8539cc2654ba7eb6eb65f9a5974f416"
CHK = 0x148                 # OptionalHeader.CheckSum (PE header at 0xF0)
SECDIR = 0x198              # security directory {file offset, dir size}
SEC_OFF, SEC_SIZE = 0x23A00, 0x2A28
CERT_LEN = SEC_SIZE         # certificate runs to EOF (0x26428)

# (file offset, RVA, old bytes, new bytes, purpose)
PATCHES = (
    (0x10AC0, 0x116C0, "2b008052", "4b008052", "snapshot loop mov w11,#1 -> #2"),
    (0x10AD0, 0x116D0, "7f210071", "7f110071", "snapshot loop cmp w11,#8 -> #4"),
    (0x10764, 0x11364, "0b213791", "0b413791", "cleanup table ptr +0xdc8 -> +0xdd0 (index 2)"),
    (0x1076C, 0x1136C, "ea008052", "4a008052", "cleanup count mov w10,#7 -> #2"),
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
    ap.add_argument("input", help="original qcglink7280.sys (unpatched)")
    ap.add_argument("output", help="patched sys, under drivers/qcglink7280-garnet/out/")
    ap.add_argument("--expect-sha256", required=True,
                    help="expected sha256 of the ORIGINAL sys (refuse otherwise)")
    ap.add_argument("--output-dir", help="explicit allowed output directory")
    a = ap.parse_args()

    root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    outdir = os.path.realpath(a.output_dir or os.path.join(root, "drivers", "qcglink7280-garnet", "out"))
    out = os.path.realpath(os.path.abspath(a.output))
    if os.path.commonpath((out, outdir)) != outdir:
        sys.exit("ERROR: output must be under %s" % outdir)

    d = bytearray(open(a.input, "rb").read())
    h = sha(d)
    print("input  sha256", h)
    if h != a.expect_sha256.lower():
        sys.exit("ERROR: input sha256 != --expect-sha256 (refusing)")
    if h != ORIG_SHA:
        sys.exit("ERROR: input is not the known qcglink7280.sys (%s)" % ORIG_SHA)
    if d[:2] != b"MZ" or struct.unpack_from("<I", d, 0x3C)[0] != 0xF0:
        sys.exit("ERROR: unexpected PE headers")
    if struct.unpack_from("<II", d, SECDIR) != (SEC_OFF, SEC_SIZE):
        sys.exit("ERROR: unexpected Authenticode layout")
    if len(d) != SEC_OFF + CERT_LEN:
        sys.exit("ERROR: unexpected file size")
    if struct.unpack_from("<I", d, CHK)[0] != pe_checksum(d):
        sys.exit("ERROR: original PE checksum mismatch (routine wrong? already patched?)")

    for off, rva, old, new, why in PATCHES:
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
