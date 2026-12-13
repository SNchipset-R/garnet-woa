#!/usr/bin/env python3
"""Build Qualcomm driver packages from pinned sources (work in progress)."""
import argparse
import csv
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import urllib.request

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
SOURCES = json.loads((HERE / "sources.json").read_text())
RECIPES = json.loads((HERE / "recipes.json").read_text())


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def checked(path, expected):
    if not path.is_file() or digest(path) != expected:
        raise ValueError(f"{path.name}: SHA-256 mismatch or file missing")


def configured_mac(name):
    sys.path.insert(0, str(ROOT / "tools/pc"))
    import localenv
    value = localenv.get(name).strip()
    if not value:
        return None
    parts = value.replace("-", ":").split(":")
    if len(parts) != 6 or any(len(part) != 2 for part in parts):
        raise ValueError(f"{name} must be a six-byte MAC address")
    try:
        mac = bytes(int(part, 16) for part in parts)
    except ValueError as exc:
        raise ValueError(f"{name} must be a six-byte MAC address") from exc
    if mac == bytes(6) or mac[0] & 1:
        raise ValueError(f"{name} must be a nonzero unicast MAC address")
    return mac


def fetch(url, name, expected):
    cache = HERE / "cache"
    cache.mkdir(mode=0o700, parents=True, exist_ok=True)
    target = cache / name
    if target.exists():
        checked(target, expected)
        return target
    with tempfile.NamedTemporaryFile(dir=cache, delete=False) as tmp:
        name = Path(tmp.name)
        try:
            with urllib.request.urlopen(url, timeout=120) as source:
                shutil.copyfileobj(source, tmp)
            tmp.flush()
            checked(name, expected)
            os.replace(name, target)
        finally:
            name.unlink(missing_ok=True)
    return target


def archive(package):
    spec = SOURCES[package]
    return fetch(SOURCES["_base_url"] + spec["cab"], Path(spec["cab"]).name, spec["sha256"])


def transform_inf(src, dst, rules):
    data = src.read_bytes()
    encoding = "utf-16" if data.startswith(b"\xff\xfe") else "utf-8-sig"
    sections = rules["sections"]
    pending = {key: list(value.get("remove", [])) for key, value in sections.items()}
    seen = set()
    result = []
    section = ""
    for line in data.decode(encoding).splitlines():
        stripped = line.strip()
        if stripped.startswith("[") and stripped.endswith("]"):
            if section in sections and not sections[section].get("delete"):
                result.extend(sections[section].get("add", []))
            section = stripped[1:-1].lower()
            seen.add(section)
        if section in sections and sections[section].get("delete"):
            continue
        normalized = normalize_inf_line(line)
        if section in pending and normalized in pending[section]:
            pending[section].remove(normalized)
            continue
        result.append(line)
    if section in sections and not sections[section].get("delete"):
        result.extend(sections[section].get("add", []))
    for section, rule in sections.items():
        if section not in seen:
            if not rule.get("new"):
                raise ValueError(f"INF section missing: {section}")
            result.extend([f"[{section}]", *rule.get("add", [])])
        elif rule.get("new"):
            raise ValueError(f"INF section already exists: {section}")
        if pending[section]:
            raise ValueError(f"INF entries missing in {section}: {pending[section]}")
    dst.write_text("\n".join(result) + "\n", encoding=encoding)


# Unmodified, Microsoft-signed packages: every CAB file is copied out as published.
STOCK = [name for name, spec in SOURCES.items() if isinstance(spec, dict) and spec.get("stock")]

def build_stock(package, out_root=None):
    out = (out_root or HERE / "out") / package
    out.mkdir(parents=True, exist_ok=True)
    cab = archive(package)
    with tempfile.TemporaryDirectory(dir=HERE / "cache") as tmp:
        subprocess.run(["cabextract", "-q", "-d", tmp, str(cab)], check=True)
        for name, sha in SOURCES[package]["files"].items():
            checked(Path(tmp) / name, sha)
            shutil.copyfile(Path(tmp) / name, out / name)
    return out

def verify_stock(package, out, reference):
    """Reference: the package files, or a SHA256SUMS list, in <reference>/<package>/."""
    refdir = reference / package
    listing = refdir / "SHA256SUMS"
    if listing.is_file():
        expected = {name: sha for sha, name in
                    (line.split() for line in listing.read_text().splitlines() if line.strip())}
    else:
        expected = {path.name: digest(path) for path in refdir.glob("*") if path.is_file()}
    if not any(name.lower().endswith(".inf") for name in expected):
        raise ValueError(f"no reference INF in {refdir}")
    for name, sha in expected.items():
        checked(out / name, sha)
    return len(expected)

FILES = {
    "qcpmic": ("qcpmic7280.sys", "qcpmic-patch/qcpmic7280.sys"),
    "qcipcc": ("qcipcc8280.sys", "qcipcc-patch/out/c24/qcipcc8280.sys"),
    "qcglink7280": ("qcglink7280.sys", None),
    "qcsubsys7280": ("qcsubsys7280.sys", "qcsubsys7280-garnet/qcsubsys7280.sys"),
    "qcpdsr": ("qcpdsr.sys", "qcpdsr-garnet/qcpdsr.sys"),
    "qcipcrouter7280": ("qcipcrouter7280.sys", "qcipcrouter7280-garnet/qcipcrouter7280.sys"),
    "qcwlan7180": ("qcwlan7180.sys", "qcwlan7180-garnet-4406/qcwlan7180.sys"),
    "qcbt7180": ("qcbtfmuart7180.sys", "qcbt7180_garnet/qcbtfmuart7180.sys"),
}


def build(package, firmware_dir=None, out_root=None):
    spec = SOURCES["_historical_qcglink7280"] if package == "qcglink7280" else SOURCES[package]
    filename, _ = FILES[package]
    out = (out_root or HERE / "out") / package
    out.mkdir(mode=0o700, parents=True, exist_ok=True)
    if package == "qcglink7280":
        historical = SOURCES["_historical_qcglink7280"]
        g7 = fetch(historical["source"], filename, historical["sha256"])
        inf = fetch(historical["inf_source"], "qcglink7280.inf", historical["inf_sha256"])
        dst = out / filename
        subprocess.run([sys.executable, "-I", str(ROOT / "tools/pc/patch_qcglink7280.py"),
                        str(g7), str(dst), "--expect-sha256", historical["sha256"],
                        "--output-dir", str(out)], check=True)
        checked(dst, SOURCES["qcglink8280"]["g7_patched_sha256"])
        transform_inf(inf, out / "qcglink7280.inf", RECIPES[package])
        rollback = out / "rollback-8280"
        rollback.mkdir(mode=0o700, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=HERE / "cache") as tmp:
            subprocess.run(["cabextract", "-q", "-d", tmp, str(archive("qcglink8280"))], check=True)
            for name, sha in SOURCES["qcglink8280"]["files"].items():
                checked(Path(tmp) / name, sha)
                shutil.copyfile(Path(tmp) / name, rollback / name)
        return dst
    wlan_mac = configured_mac("GARNET_WLAN_MAC") if package == "qcwlan7180" else None
    bt_mac = configured_mac("GARNET_BT_MAC") if package == "qcbt7180" else None
    cab = archive(package)
    with tempfile.TemporaryDirectory(dir=HERE / "cache") as tmp:
        subprocess.run(["cabextract", "-q", "-d", tmp, str(cab)], check=True)
        src = Path(tmp) / filename
        checked(src, spec["files"][filename])
        dst = out / filename
        if package == "qcglink8280":
            for name in ("qcglink8280.inf", "qcglink8280.cat", filename):
                checked(Path(tmp) / name, spec["files"][name])
                shutil.copyfile(Path(tmp) / name, out / name)
            g7 = fetch(spec["g7_source"], "qcglink7280.sys", spec["g7_sha256"])
            patched = out / "qcglink-g7-patched.sys"
            subprocess.run([sys.executable, "-I", str(ROOT / "tools/pc/patch_qcglink7280.py"),
                            str(g7), str(patched), "--expect-sha256", spec["g7_sha256"],
                            "--output-dir", str(out)], check=True)
            checked(patched, spec["g7_patched_sha256"])
            return dst
        if package in ("qcsubsys7280", "qcipcrouter7280", "qcwlan7180"):
            inf = Path(tmp) / (package + ".inf")
            checked(inf, spec["files"][inf.name])
            transform_inf(inf, out / (package + "-garnet.inf"), RECIPES[package])
        if package == "qcsubsys7280":
            resource_cab = fetch(SOURCES["_base_url"] + spec["resource_cab"],
                                 Path(spec["resource_cab"]).name, spec["resource_cab_sha256"])
            resource_dir = Path(tmp) / "resource"
            resource_dir.mkdir()
            subprocess.run(["cabextract", "-q", "-d", str(resource_dir), str(resource_cab)], check=True)
            checked(resource_dir / "RWPS.bin", spec["resource_sha256"])
            shutil.copyfile(resource_dir / "RWPS.bin", out / "RWPS.bin")
        if package == "qcwlan7180":
            checked(Path(tmp) / "Data.msc", spec["files"]["Data.msc"])
            shutil.copyfile(Path(tmp) / "Data.msc", out / "Data.msc")
            if not firmware_dir:
                raise ValueError("qcwlan7180 requires --firmware-dir containing bd_n16g.bin or bdwlan.bin")
            bdf = next((firmware_dir / name for name in ("bd_n16g.bin", "bdwlan.bin")
                        if (firmware_dir / name).is_file()), None)
            if not bdf or not bdf.stat().st_size:
                raise ValueError("missing WLAN board data bd_n16g.bin or bdwlan.bin")
            for name in ("bdwlan.bin", "bdwlanu.bin", "bdwlan.bff", "bdwlanu.bff"):
                shutil.copyfile(bdf, out / name)
        if package == "qcipcrouter7280":
            dll = Path(tmp) / "qsocketipcrum.dll"
            checked(dll, spec["files"][dll.name])
            shutil.copyfile(dll, out / dll.name)
        if package == "qcpdsr":
            config_cab = fetch(SOURCES["_base_url"] + spec["config_cab"],
                               Path(spec["config_cab"]).name, spec["config_cab_sha256"])
            config_dir = Path(tmp) / "config"
            config_dir.mkdir()
            subprocess.run(["cabextract", "-q", "-d", str(config_dir), str(config_cab)], check=True)
            checked(config_dir / "wpssr.jsn", spec["config_sha256"])
            shutil.copyfile(config_dir / "wpssr.jsn", out / "wpssr.jsn")
            inf = Path(tmp) / "qcpdsr.inf"
            checked(inf, spec["files"][inf.name])
            data = inf.read_bytes()
            encoding = "utf-16" if data.startswith(b"\xff\xfe") else "utf-8-sig"
            rules = RECIPES["qcpdsr"]
            values = {("version", "driverver"): rules["driverver"],
                      ("version", "catalogfile"): rules["catalogfile"],
                      ("pdsr_device.nt.hw", "addreg"): rules["addreg"]}
            additions = {"sourcedisksfiles": "wpssr.jsn=1",
                         "drivers_dir_12": "wpssr.jsn",
                         "pdsrreg": ",".join(rules["registry"])}
            section = ""
            lines = []
            applied = set()
            for line in data.decode(encoding).splitlines():
                stripped = line.strip()
                if stripped.startswith("[") and stripped.endswith("]"):
                    section = stripped[1:-1].lower()
                    lines.append(line)
                    if section in additions:
                        lines.append(additions[section])
                        applied.add(section)
                    continue
                if "=" in line:
                    left = line.split("=", 1)[0]
                    key = (section, left.strip().lower())
                    if key in values:
                        line = left + "=" + values[key]
                        applied.add(key)
                lines.append(line)
            if applied != set(values) | set(additions):
                raise ValueError("PDSR INF rules did not all match")
            (out / "qcpdsr-garnet.inf").write_text("\n".join(lines) + "\n", encoding=encoding)
        if package == "qcbt7180":
            if not firmware_dir:
                raise ValueError("qcbt7180 requires --firmware-dir with pre-provisioned crnv32.bin and crnv32u.bin")
            for name in ("crnv32.bin", "crnv32u.bin"):
                firmware = firmware_dir / name
                if not firmware.is_file() or not firmware.stat().st_size:
                    raise ValueError(f"missing firmware {name}")
                shutil.copyfile(firmware, out / name)
                if bt_mac:
                    data = bytearray((out / name).read_bytes())
                    if len(data) < 0x1a:
                        raise ValueError(f"{name}: too short for NVM tag 2")
                    data[0x14:0x1a] = bt_mac[::-1]
                    (out / name).write_bytes(data)
            for name in ("qcbtfmuart7180.inf", "crbtfw32.tlv"):
                checked(Path(tmp) / name, spec["files"][name])
            shutil.copyfile(Path(tmp) / "crbtfw32.tlv", out / "crbtfw32.tlv")
            inf = Path(tmp) / "qcbtfmuart7180.inf"
            text = inf.read_text(encoding="utf-16")
            rules = RECIPES["qcbt7180"]
            random_enabled = rules["random_address_with_nvm"]
            changes = {("version", "driverver"): rules["version"],
                       ("btuart.addreg", "baudrate"): str(rules["baud_rate"]),
                       ("btuart.addreg", "randombtaddrenabled"): str(random_enabled)}
            section = ""
            lines = []
            applied = set()
            for line in text.splitlines():
                stripped = line.strip()
                if stripped.startswith("[") and stripped.endswith("]"):
                    section = stripped[1:-1].lower()
                if section == "version" and "=" in line:
                    left, right = line.split("=", 1)
                    key = (section, left.strip().lower())
                    if key in changes:
                        line = left + "= " + changes[key]
                        applied.add(key)
                elif section == "btuart.addreg":
                    fields = line.split(",")
                    if len(fields) == 5:
                        key = (section, fields[2].strip().lower())
                        if key in changes:
                            fields[4] = changes[key]
                            line = ",".join(fields)
                            applied.add(key)
                lines.append(line)
            if applied != set(changes):
                raise ValueError("BT INF rules did not all match")
            (out / inf.name).write_text("\n".join(lines) + "\n", encoding="utf-16")
        if package == "qcwlan7180" and wlan_mac:
            (out / "macaddress.txt").write_bytes(
                ":".join(f"{byte:02X}" for byte in wlan_mac).encode("ascii"))
        if package == "qcpmic":
            command = ["qcpmic_patch.py", str(src), str(dst)]
        elif package in ("qcipcc", "qcwlan7180"):
            script = "patch_qcipcc.py" if package == "qcipcc" else "patch_qcwlan7180_trwait.py"
            command = [script, str(src), str(dst), "--expect-sha256", digest(src),
                       "--output-dir", str(out)]
            if package == "qcipcc":
                command.append("--client24")
        else:
            shutil.copyfile(src, dst)
            return dst
        subprocess.run([sys.executable, "-I", str(ROOT / "tools/pc" / command[0]), *command[1:]], check=True)
    return dst


def normalize_inf_line(line):
    normalized = []
    quoted = False
    for char in line:
        if char == '"':
            quoted = not quoted
        if char == ";" and not quoted:
            break
        if quoted or not char.isspace():
            normalized.append(char.lower())
    return "".join(normalized)


def inf_lines(path):
    # Compare entries per section; keep duplicates.
    lines = {}
    section = ""
    data = path.read_bytes()
    text = data.decode("utf-16" if data.startswith(b"\xff\xfe") else "utf-8-sig")
    for line in text.splitlines():
        line = normalize_inf_line(line)
        if line:
            if line.startswith("[") and line.endswith("]"):
                section = line
                lines.setdefault(section, [])
            else:
                lines.setdefault(section, []).append(line)
    return {key: sorted(value) for key, value in lines.items()}


def verify_signed_g7(signed, unsigned):
    """Compare PE content, ignoring only Authenticode directory, checksum and signature."""
    data = bytearray(signed.read_bytes())
    expected = bytearray(unsigned.read_bytes())
    if data[:2] != b"MZ" or len(data) < 0x1a0:
        raise ValueError("active GLINK SYS is not the expected PE")
    offset, size = struct.unpack_from("<II", data, 0x198)
    if offset != len(expected) or not size or offset + size != len(data):
        raise ValueError("active GLINK signature layout differs")
    del data[offset:]
    data[0x148:0x14c] = expected[0x148:0x14c]
    data[0x198:0x1a0] = expected[0x198:0x1a0]
    if data != expected:
        raise ValueError("active signed GLINK SYS differs from patched G7")


def verify_glink_registry(inf, active_dir):
    import re
    expected = {}
    for section, prefix in (("garnet_parameters", ""), ("garnet_device", "")):
        text = inf.read_bytes().decode("utf-16" if inf.read_bytes().startswith(b"\xff\xfe") else "utf-8-sig")
        current = ""
        for line in text.splitlines():
            line = line.strip()
            if line.startswith("[") and line.endswith("]"):
                current = line[1:-1].lower()
            elif current == section and line and not line.startswith(";"):
                fields = next(csv.reader([line], skipinitialspace=True))
                if len(fields) != 5 or fields[0].lower() != "hkr" or fields[3].lower() != "%reg_dword%":
                    raise ValueError("unexpected GLINK registry directive")
                key = (fields[1].strip().lower(), fields[2].strip().lower())
                if key in expected:
                    raise ValueError("duplicate GLINK registry directive")
                expected[key] = int(fields[4], 0)
    observed = {}
    for name, anchor in (("qcGLINK.reg", "\\services\\qcglink\\"),
                         ("QCOM0684-DeviceParameters.reg", "\\qcom0684\\0\\")):
        text = (active_dir / name).read_text(encoding="utf-16")
        current = ""
        for line in text.splitlines():
            if line.startswith("[") and line.endswith("]"):
                path = line[1:-1].lower()
                current = path.split(anchor, 1)[1] if anchor in path else ""
            match = re.fullmatch(r'"([^"]+)"=dword:([0-9a-fA-F]{8})', line)
            if match:
                observed[(current, match[1].lower())] = int(match[2], 16)
    for key, value in expected.items():
        if observed.get(key) != value:
            raise ValueError(f"captured GLINK registry mismatch: {key}")
    if len(expected) != 18:
        raise ValueError("unexpected GLINK registry directive count")


def build_amssstats(out_root=None):
    """Own driver, built from repo source (needs the KMDF toolchain)."""
    out = (out_root or HERE / "out") / "amssstats"
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        run = subprocess.run(["sh", str(ROOT / "drivers/garnet-amssstats/build.sh"), tmp],
                             capture_output=True, text=True)
        if run.returncode:
            raise ValueError("AMSSStats build failed:\n" + run.stderr[-2000:])
        shutil.copyfile(Path(tmp) / "amssstats.sys", out / "amssstats.sys")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--package", choices=[*STOCK, *FILES, "amssstats"])
    parser.add_argument("--verify-against", type=Path)
    parser.add_argument("--firmware-dir", type=Path)
    parser.add_argument("--out-dir", type=Path)
    parser.add_argument("--glink-active-dir", type=Path,
                        help="read-only capture containing active qcglink8280.inf/.cat/.sys")
    args = parser.parse_args()
    failed = False
    for package in [args.package] if args.package else [*STOCK, *FILES, "amssstats"]:
      try:
        if package in STOCK:
            out = build_stock(package, args.out_dir)
            if args.verify_against:
                count = verify_stock(package, out, args.verify_against)
                print(f"{package}: PASS ({count}/{len(SOURCES[package]['files'])} files)")
            else:
                print(f"{package}: staged (unmodified)")
            continue
        if package == "amssstats":
            build_amssstats(args.out_dir)
            print("amssstats: built from repo source (no reference to verify)")
            continue
        result = build(package, args.firmware_dir, args.out_dir)
        if args.verify_against:
            if package == "qcglink7280":
                if not args.glink_active_dir:
                    raise ValueError("active GLINK verification requires --glink-active-dir with captured INF/CAT/SYS")
                verify_signed_g7(args.glink_active_dir / "qcglink8280.sys", result)
                verify_glink_registry(result.parent / "qcglink7280.inf", args.glink_active_dir)
                print("qcglink7280: PASS (signed G7 content, captured registry values)")
                continue
            reference = args.verify_against / FILES[package][1]
            checked(reference, digest(result))
            if package == "qcipcrouter7280":
                checked(reference.parent / "qsocketipcrum.dll",
                        digest(result.parent / "qsocketipcrum.dll"))
            if package == "qcbt7180":
                refdir = args.verify_against / "qcbt7180_garnet"
                mac = configured_mac("GARNET_BT_MAC")
                for name in ("crnv32.bin", "crnv32u.bin"):
                    expected = bytearray((refdir / name).read_bytes())
                    if mac:
                        if len(expected) < 0x1a:
                            raise ValueError(f"{name}: reference too short for NVM tag 2")
                        expected[0x14:0x1a] = mac[::-1]
                    if (result.parent / name).read_bytes() != expected:
                        raise ValueError(f"{name}: firmware mismatch")
                checked(refdir / "crbtfw32.tlv", digest(result.parent / "crbtfw32.tlv"))
                if inf_lines(refdir / "qcbtfmuart7180.inf") != inf_lines(result.parent / "qcbtfmuart7180.inf"):
                    raise ValueError("BT INF semantic mismatch")
                print("qcbt7180: PASS (SYS, INF, firmware)")
            elif package == "qcpdsr":
                refdir = args.verify_against / "qcpdsr-garnet"
                checked(refdir / "wpssr.jsn", digest(result.parent / "wpssr.jsn"))
                if inf_lines(refdir / "qcpdsr-garnet.inf") != inf_lines(result.parent / "qcpdsr-garnet.inf"):
                    raise ValueError("PDSR INF semantic mismatch")
                print("qcpdsr: PASS (SYS, INF, config)")
            elif package in ("qcsubsys7280", "qcipcrouter7280", "qcwlan7180"):
                infs = {
                    "qcsubsys7280": ("qcsubsys7280-garnet.inf", "qcsubsys7280-garnet.inf"),
                    "qcipcrouter7280": ("qcipcrouter7280-garnet.inf", "qcipcrouter7280-garnet.inf"),
                    "qcwlan7180": ("qcwlan7180-garnet.inf", "qcwlan7180-garnet.inf"),
                }
                ref_inf, out_inf = infs[package]
                if inf_lines(reference.parent / ref_inf) != inf_lines(result.parent / out_inf):
                    raise ValueError("INF semantic mismatch")
                extras = {"qcsubsys7280": ("RWPS.bin",),
                          "qcwlan7180": ("Data.msc", "bdwlan.bin", "bdwlanu.bin",
                                         "bdwlan.bff", "bdwlanu.bff")}.get(package, ())
                for name in extras:
                    checked(reference.parent / name, digest(result.parent / name))
                print(f"{package}: PASS (SYS, INF" + (", payloads)" if extras else ")"))
            elif package in ("qcpmic", "qcipcc"):
                print(f"{package}: PASS (reference contains unsigned SYS only)")
            else:
                print(f"{package}: SYS matches; package verification INCOMPLETE (INF/config/firmware not built)", file=sys.stderr)
                failed = True
        else:
            print(f"{package}: SYS staged; package and installation not implemented", file=sys.stderr)
            failed = True
      except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        print(f"{package}: FAIL: {exc}", file=sys.stderr)
        failed = True
    return int(failed)


if __name__ == "__main__":
    sys.exit(main())
