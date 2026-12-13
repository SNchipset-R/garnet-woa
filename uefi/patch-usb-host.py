#!/usr/bin/env python3
"""Reproduce small host-mode byte edits on pinned upstream binaries."""
import hashlib
import json
import os
from pathlib import Path
import sys
import tempfile

if len(sys.argv) not in (2, 3):
    sys.exit("usage: patch-usb-host.py PATH_TO_BINARY [CONFIG_JSON]")

path = Path(sys.argv[1])
data = bytearray(path.read_bytes())
config_path = (Path(sys.argv[2]) if len(sys.argv) == 3
               else Path(__file__).resolve().parent / "usb-host.json")
config = json.loads(config_path.read_text())
if hashlib.sha256(data).hexdigest() != config["original_sha256"]:
    sys.exit(f"unexpected {path.name}: refusing to patch")

for offset, value in config["edits"]:
    data[offset] = value
if hashlib.sha256(data).hexdigest() != config["patched_sha256"]:
    sys.exit(f"patched {path.name} hash mismatch")

fd, temporary = tempfile.mkstemp(dir=path.parent, prefix=".usb-host-")
try:
    with os.fdopen(fd, "wb") as out:
        out.write(data)
    os.chmod(temporary, path.stat().st_mode)
    os.replace(temporary, path)
finally:
    if os.path.exists(temporary):
        os.unlink(temporary)
