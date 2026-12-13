#!/usr/bin/env python3
"""qcwlan7180.sys (G79) Tree-interface wait patch for garnet: cnss_open_ac_target
waits 120000 ms on NdisWaitEvent for both Tree Pass Through and Tree SK interface
PnP arrivals; the literal is hardcoded and no registry value controls it
(docs/informes/WIFI_QCWLAN_GAP.md). Patch to 2000 ms. Experimental: bypasses
waiting, not the missing interface. Run with python3 -I. Static-only. Output
UNSIGNED: sign on Windows.

usage:
  python3 -I tools/pc/patch_qcwlan7180_trwait.py <qcwlan7180.sys> <output.sys> --expect-sha256 <sha>
Output must live under drivers/qcwlan7180-garnet-4406/.
"""
import argparse
import hashlib
import os
import struct
import sys

ORIG_SHA = "17aa64242ab11c69c0248f432a90b5ec1e6f8f0c32186c6160bf2e370a0357a5"
CHK = 0x150                 # OptionalHeader.CheckSum (PE header at 0xF8)
SECDIR = 0x1A0              # security directory {file offset, dir size}
SEC_OFF, SEC_SIZE = 0x275400, 0x4EF0
CERT_LEN = SEC_SIZE         # certificate runs to EOF (0x27A2F0)
REF_OFF, REF_RVA, REF_INS = 0xDBD98, 0xDC998, "c1030018"  # ldr w1, 0xdca10

# (file offset, RVA, old bytes, new bytes, purpose)
PATCHES = (
    (0xDBE10, 0xDCA10, "c0d40100", "d0070000", "NdisWaitEvent Tree wait 120000 -> 2000 ms"),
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
    ap.add_argument("input", help="original qcwlan7180.sys (unpatched)")
    ap.add_argument("output", help="patched sys, under drivers/qcwlan7180-garnet-4406/")
    ap.add_argument("--expect-sha256", required=True,
                    help="expected sha256 of the ORIGINAL sys (refuse otherwise)")
    ap.add_argument("--output-dir", help="explicit allowed output directory")
    a = ap.parse_args()

    root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    outdir = os.path.realpath(a.output_dir or os.path.join(root, "drivers", "qcwlan7180-garnet-4406"))
    out = os.path.realpath(os.path.abspath(a.output))
    if os.path.commonpath((out, outdir)) != outdir:
        sys.exit("ERROR: output must be under %s" % outdir)

    d = bytearray(open(a.input, "rb").read())
    h = sha(d)
    print("input  sha256", h)
    if h != a.expect_sha256.lower():
        sys.exit("ERROR: input sha256 != --expect-sha256 (refusing)")
    if h != ORIG_SHA:
        sys.exit("ERROR: input is not the known qcwlan7180.sys (%s)" % ORIG_SHA)
    if d[:2] != b"MZ" or struct.unpack_from("<I", d, 0x3C)[0] != 0xF8:
        sys.exit("ERROR: unexpected PE headers")
    if struct.unpack_from("<II", d, SECDIR) != (SEC_OFF, SEC_SIZE):
        sys.exit("ERROR: unexpected Authenticode layout")
    if len(d) != SEC_OFF + CERT_LEN:
        sys.exit("ERROR: unexpected file size")
    if struct.unpack_from("<I", d, CHK)[0] != pe_checksum(d):
        sys.exit("ERROR: original PE checksum mismatch (routine wrong? already patched?)")
    ref = bytes(d[REF_OFF:REF_OFF + 4])
    if ref.hex() != REF_INS:
        sys.exit("ERROR: RVA 0x%X is not ldr w1, 0xdca10 (%s)" % (REF_RVA, ref.hex()))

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

    os.makedirs(os.path.dirname(out), mode=0o700, exist_ok=True)
    with open(out, "wb") as f:
        f.write(outb)
    print("OK written", out)


if __name__ == "__main__":
    main()
