#!/usr/bin/env python3
"""Reassemble archived Garnet WPSS split ELF without changing signed content."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import tarfile

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("archive", type=Path)
parser.add_argument("output", type=Path, help="new private directory; must not exist")
args = parser.parse_args()
prefix = "vendor/firmware_mnt/image/adrastea/"
base, reservation = 0x85300000, 0x1900000

with tarfile.open(args.archive) as archive:
    def read(name):
        member = archive.getmember(prefix + name)
        if not member.isfile() or not 0 < member.size <= reservation:
            raise ValueError(f"Invalid archive member: {name}")
        with archive.extractfile(member) as stream:
            return stream.read()

    mdt = read("wpss.mdt")
    if mdt[:7] != b"\x7fELF\x01\x01\x01":
        raise ValueError("Expected little-endian ELF32")
    header = struct.unpack_from("<16sHHIIIIIHHHHHH", mdt)
    _, elf_type, machine, _, entry, phoff, _, _, ehsize, phsize, phcount, *_ = header
    if (elf_type, machine, entry, ehsize, phsize, phcount) != (2, 164, base, 52, 32, 11):
        raise ValueError("Unexpected Garnet WPSS ELF header")
    header_end = phoff + phsize * phcount
    if header_end > len(mdt):
        raise ValueError("Truncated program headers")
    phdrs = [struct.unpack_from("<IIIIIIII", mdt, phoff + i * phsize)
             for i in range(phcount)]
    end = max(offset + size for _, offset, _, _, size, _, _, _ in phdrs)
    if not header_end <= end <= reservation:
        raise ValueError("Invalid reconstructed file size")
    image = bytearray(end)
    files = {"wpss.mdt": mdt}
    spans = []
    for i, (kind, offset, _, physical, size, memsize, _, _) in enumerate(phdrs):
        if kind == 1 and (size > memsize or physical < base or physical + memsize > base + reservation):
            raise ValueError(f"LOAD segment {i} exceeds Garnet reservation")
        if not size:
            continue
        data = read(f"wpss.b{i:02d}")
        if len(data) != size:
            raise ValueError(f"Segment {i} size mismatch")
        if any(offset < stop and offset + size > start for start, stop in spans):
            raise ValueError(f"Overlapping file segment {i}")
        spans.append((offset, offset + size))
        image[offset:offset + size] = data
        files[f"wpss.b{i:02d}"] = data
    if image[:header_end] != mdt[:header_end]:
        raise ValueError("ELF headers differ from MDT")
    if files["wpss.b10"] != mdt[header_end:]:
        raise ValueError("MDT hash/signature segment mismatch")

# No extraction of archive-controlled paths; outputs have fixed basenames.
args.output.mkdir(mode=0o700, parents=False, exist_ok=False)
for name, data in {**files, "wpss.mbn": image}.items():
    with (args.output / name).open("xb") as stream:
        stream.write(data)
manifest = {
    "source": str(args.archive),
    "prefix": prefix,
    "base": hex(base),
    "reservation": hex(reservation),
    "files": {name: {"size": len(data), "sha256": hashlib.sha256(data).hexdigest()}
              for name, data in {**files, "wpss.mbn": image}.items()},
}
(args.output / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
print(json.dumps(manifest["files"]["wpss.mbn"]))
