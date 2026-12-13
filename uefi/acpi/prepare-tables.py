#!/usr/bin/env python3
"""Reconstruct non-DSDT tables from pinned upstream and compiled ASL."""
import hashlib
import json
from pathlib import Path
import sys

if len(sys.argv) != 3:
    sys.exit("usage: prepare-tables.py ACPI_REPO OUTPUT_DIR")
repo, out = map(Path, sys.argv[1:])
kona = repo / "Silicon/Qualcomm/Kona"
config = json.loads((Path(__file__).resolve().parent / "tables.json").read_text())

def checked(data, expected, label):
    actual = hashlib.sha256(data).hexdigest()
    if actual != expected:
        sys.exit(f"{label}: expected {expected}, got {actual}")
    return data

apic_config = config["APIC"]
apic = bytearray(checked((kona / "APIC.aml").read_bytes(),
                         apic_config["original_sha256"], "upstream APIC"))
for start, end, replacement in reversed(apic_config["edits"]):
    apic[start:end] = bytes.fromhex(replacement)
(out / "APIC.aml").write_bytes(checked(apic, apic_config["sha256"], "APIC"))
facp = checked((kona / "FACP.aml").read_bytes(), config["FACP"]["sha256"], "FACP")
(out / "FACP.aml").write_bytes(facp)
for name in ("GTDT", "PPTT"):
    path = out / (name + ".aml")
    data = bytearray(path.read_bytes())
    data[9] = config[name]["checksum"]
    data[28:36] = bytes.fromhex(config[name]["compiler"])
    path.write_bytes(checked(data, config[name]["sha256"], name))
