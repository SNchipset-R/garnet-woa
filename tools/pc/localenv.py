"""Read private tools/local.env values; process environment always wins."""
import os
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]


def get(key, default=""):
    value = os.environ.get(key)
    if value is not None:
        return value
    path = ROOT / "tools/local.env"
    if not path.is_file():
        return default
    for line in path.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        if line.startswith("export "):
            line = line[7:].lstrip()
        name, sep, value = line.partition("=")
        if sep and name.strip() == key:
            value = value.strip()
            if len(value) >= 2 and value[0] == value[-1] and value[0] in "\"'":
                value = value[1:-1]
            return value.split(" #", 1)[0].strip()
    return default
