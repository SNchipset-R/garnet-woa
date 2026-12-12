#!/usr/bin/env python3
"""
In-place, checksum-verified Windows BCD Registry Hive patcher for garnet-woa.

Enables:
  - TestSigning (0x16000049 = 1) on {emssettings} (inherited globally by bootmgr & WinPE)
  - NoIntegrityChecks (0x16000048 = 1) on {7619dcc9-fafe-11d9-b411-000476eba25f} (WinPE loader)

Because both replace existing 8-character unused EMS boolean elements (16000020 & 260000b0)
in-place without reallocating hbin cells, the hive layout remains 100% intact, with
recomputed `lh` name hashes, strictly re-sorted subkey lists, and updated `regf` XOR-32 checksum.
"""
import shutil
import struct
import sys
from pathlib import Path


def lh_hash(name: str) -> int:
    h = 0
    for ch in name.upper():
        h = (h * 37 + ord(ch)) & 0xFFFFFFFF
    return h


def regf_checksum(buf: bytearray) -> int:
    xor_val = 0
    for off in range(0, 0x1FC, 4):
        xor_val ^= struct.unpack_from("<I", buf, off)[0]
    if xor_val == 0xFFFFFFFF:
        return 0xFFFFFFFE
    if xor_val == 0:
        return 1
    return xor_val


def get_nk_name(buf: bytes, nk_off: int) -> str:
    base = 0x1000 + nk_off
    assert buf[base + 4 : base + 6] == b"nk", f"Expected nk at {hex(nk_off)}"
    nlen = struct.unpack_from("<H", buf, base + 76)[0]
    return buf[base + 80 : base + 80 + nlen].decode("ascii")


def find_child_nk(buf: bytes, parent_off: int, target_name: str):
    pbase = 0x1000 + parent_off
    num_sub = struct.unpack_from("<I", buf, pbase + 24)[0]
    sub_off = struct.unpack_from("<I", buf, pbase + 32)[0]
    if num_sub == 0 or sub_off == 0xFFFFFFFF:
        return None
    sbase = 0x1000 + sub_off
    sig = buf[sbase + 4 : sbase + 6]
    cnt = struct.unpack_from("<H", buf, sbase + 6)[0]
    if sig in (b"lf", b"lh"):
        for i in range(cnt):
            c_off = struct.unpack_from("<I", buf, sbase + 8 + i * 8)[0]
            if get_nk_name(buf, c_off).lower() == target_name.lower():
                return c_off
    elif sig == b"li":
        for i in range(cnt):
            c_off = struct.unpack_from("<I", buf, sbase + 8 + i * 4)[0]
            if get_nk_name(buf, c_off).lower() == target_name.lower():
                return c_off
    return None


def find_path(buf: bytes, path: str):
    root_off = struct.unpack_from("<I", buf, 0x24)[0]
    cur = root_off
    for part in [p for p in path.split("\\") if p]:
        cur = find_child_nk(buf, cur, part)
        if cur is None:
            return None
    return cur


def set_inline_byte_element(buf: bytearray, nk_off: int, byte_val: int) -> None:
    base = 0x1000 + nk_off
    num_val = struct.unpack_from("<I", buf, base + 40)[0]
    val_off = struct.unpack_from("<I", buf, base + 44)[0]
    assert num_val > 0 and val_off != 0xFFFFFFFF
    vl_base = 0x1000 + val_off + 4
    for i in range(num_val):
        v_off = struct.unpack_from("<I", buf, vl_base + i * 4)[0]
        vb = 0x1000 + v_off
        vn_len, d_len, d_off, d_type = struct.unpack_from("<HIII", buf, vb + 6)
        vname = buf[vb + 24 : vb + 24 + vn_len].decode("ascii")
        if vname == "Element":
            inline = bool(d_len & 0x80000000)
            real_len = d_len & 0x7FFFFFFF
            assert real_len == 1 and d_type == 3, f"Unexpected Element format: type={d_type}, len={real_len}"
            if inline:
                struct.pack_into("<I", buf, vb + 12, byte_val & 0xFF)
            else:
                buf[0x1000 + d_off + 4] = byte_val & 0xFF
            return
    raise RuntimeError("Element value not found")


def rename_and_set_element(buf: bytearray, elements_path: str, old_name: str, new_name: str, byte_val: int) -> bool:
    assert len(old_name) == len(new_name) == 8
    elem_parent = find_path(buf, elements_path)
    if elem_parent is None:
        return False

    # Already patched?
    existing_new = find_child_nk(buf, elem_parent, new_name)
    if existing_new is not None:
        set_inline_byte_element(buf, existing_new, byte_val)
        return True

    target_nk = find_child_nk(buf, elem_parent, old_name)
    if target_nk is None:
        return False

    # 1. Update NK name in-place (same 8-byte ASCII length)
    tbase = 0x1000 + target_nk
    buf[tbase + 80 : tbase + 88] = new_name.encode("ascii")

    # 2. Set Element = byte_val
    set_inline_byte_element(buf, target_nk, byte_val)

    # 3. Rebuild parent subkey list sorted alphabetically with updated hashes
    pbase = 0x1000 + elem_parent
    sub_off = struct.unpack_from("<I", buf, pbase + 32)[0]
    sbase = 0x1000 + sub_off
    sig = bytes(buf[sbase + 4 : sbase + 6])
    cnt = struct.unpack_from("<H", buf, sbase + 6)[0]

    entries = []
    if sig in (b"lf", b"lh"):
        for i in range(cnt):
            c_off = struct.unpack_from("<I", buf, sbase + 8 + i * 8)[0]
            cname = get_nk_name(buf, c_off)
            if sig == b"lh":
                chash = lh_hash(cname)
            else:
                chash = struct.unpack("<I", cname[:4].encode("ascii").ljust(4, b"\x00"))[0]
            entries.append((cname.lower(), c_off, chash))
        entries.sort(key=lambda x: x[0])
        for i, (_, c_off, chash) in enumerate(entries):
            struct.pack_into("<II", buf, sbase + 8 + i * 8, c_off, chash)
    elif sig == b"li":
        for i in range(cnt):
            c_off = struct.unpack_from("<I", buf, sbase + 8 + i * 4)[0]
            cname = get_nk_name(buf, c_off)
            entries.append((cname.lower(), c_off))
        entries.sort(key=lambda x: x[0])
        for i, (_, c_off) in enumerate(entries):
            struct.pack_into("<I", buf, sbase + 8 + i * 4, c_off)
    else:
        raise RuntimeError(f"Unsupported subkey list signature: {sig!r}")

    return True


def verify_hive(buf: bytearray) -> None:
    assert buf[:4] == b"regf"
    stored_csum = struct.unpack_from("<I", buf, 0x1FC)[0]
    calc_csum = regf_checksum(buf)
    assert stored_csum == calc_csum, f"Checksum mismatch: {hex(stored_csum)} != {hex(calc_csum)}"

    for path, expect_name in [
        ("Objects\\{0ce4991b-e6b3-4b16-b23c-5e0d9250e5d9}\\Elements", "16000049"),
        ("Objects\\{7619dcc9-fafe-11d9-b411-000476eba25f}\\Elements", "16000048"),
    ]:
        p_off = find_path(buf, path)
        assert p_off is not None, f"Missing path {path}"
        pbase = 0x1000 + p_off
        sub_off = struct.unpack_from("<I", buf, pbase + 32)[0]
        sbase = 0x1000 + sub_off
        sig = bytes(buf[sbase + 4 : sbase + 6])
        cnt = struct.unpack_from("<H", buf, sbase + 6)[0]
        names = []
        for i in range(cnt):
            c_off = struct.unpack_from("<I", buf, sbase + 8 + i * (8 if sig in (b"lf", b"lh") else 4))[0]
            names.append(get_nk_name(buf, c_off))
        assert names == sorted(names, key=str.lower), f"Unsorted subkeys at {path}: {names}"
        assert expect_name in names, f"Expected {expect_name} in {names}"


def main() -> int:
    if len(sys.argv) < 2:
        print(f"Usage: {sys.argv[0]} <path/to/bcd> [output_bcd]")
        return 1

    in_path = Path(sys.argv[1])
    out_path = Path(sys.argv[2]) if len(sys.argv) > 2 else in_path
    if in_path == out_path:
        bak = in_path.with_suffix(".orig")
        if not bak.exists():
            shutil.copy2(in_path, bak)

    buf = bytearray(in_path.read_bytes())
    assert buf[:4] == b"regf", "Input is not a Windows Registry Hive (regf)"

    ok1 = rename_and_set_element(
        buf,
        "Objects\\{0ce4991b-e6b3-4b16-b23c-5e0d9250e5d9}\\Elements",
        "16000020",
        "16000049",  # TestSigning = True
        0x01,
    )
    ok2 = rename_and_set_element(
        buf,
        "Objects\\{7619dcc9-fafe-11d9-b411-000476eba25f}\\Elements",
        "260000b0",
        "16000048",  # NoIntegrityChecks = True
        0x01,
    )
    if not (ok1 and ok2):
        print(f"Warning: patch flags ok1(TestSigning)={ok1}, ok2(NoIntegrityChecks)={ok2}", file=sys.stderr)
        return 2

    # Increment hive sequence numbers and update regf header XOR checksum
    seq1 = struct.unpack_from("<I", buf, 0x04)[0] + 1
    struct.pack_into("<II", buf, 0x04, seq1, seq1)
    csum = regf_checksum(buf)
    struct.pack_into("<I", buf, 0x1FC, csum)

    verify_hive(buf)
    out_path.write_bytes(buf)
    print(f"Patched & verified BCD: {out_path} (TestSigning=1, NoIntegrityChecks=1, checksum={hex(csum)})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
