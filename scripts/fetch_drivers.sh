#!/usr/bin/env bash
set -euo pipefail

REPO_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT_ROOT="${1:-$REPO_DIR/../garnet-drivers}"

python3 - "$OUT_ROOT" <<'PY'
import concurrent.futures
import os
import subprocess
import sys
import urllib.request

out_root = sys.argv[1]
base_7280 = "https://raw.githubusercontent.com/WOA-Project/Qualcomm-Reference-Drivers/master/7280_WINDOWS_CLS/200.0.15.0"
base_8280 = "https://raw.githubusercontent.com/WOA-Project/Qualcomm-Reference-Drivers/master/8280_QRD/200.0.68.0"

cabs = {
    "core": [
        (base_7280, "qcabd.cab"),
        (base_7280, "qcscm.cab"),
        (base_7280, "qcgpio7280.cab"),
        (base_7280, "qcgpi7280.cab"),
        (base_7280, "qci2c7280.cab"),
        (base_7280, "qcuart7280.cab"),
        (base_7280, "qcspmi7280.cab"),
        (base_7280, "qcpmic7280.cab"),
        (base_7280, "QcPmicApps7280.cab"),
        (base_7280, "qcpmicgpio7280.cab"),
        (base_7280, "qcipcc7280.cab"),
        (base_7280, "qcglink7280.cab"),
        (base_7280, "qcipcrouter7280.cab"),
        (base_7280, "qcrpen.cab"),
        (base_7280, "QcTftpKmdf.cab"),
        (base_7280, "QcSOCPartition.cab"),
        (base_7280, "qckmbam7280.cab"),
        (base_7280, "QcXhciFilter7280.cab"),
        (base_7280, "QcUsbFnSsFilter7280.cab"),
        (base_7280, "qcusbcucsi7280.cab"),
        (base_7280, "qcadc7280.cab"),
        (base_8280, "qcspi8280.cab"),
        (base_8280, "qcursext.cab"),
        (base_8280, "QcPmicGlink8280.cab"),
    ],
    "connectivity": [
        (base_7280, "qcbtfmuart_hsp7280.cab"),
        (base_7280, "qcbtaddvscregistry7280.cab"),
        (base_7280, "qcpil.cab"),
        (base_7280, "qcpdsr.cab"),
        (base_7280, "qcsubsys7280.cab"),
        (base_7280, "qcwlan7280.cab"),
    ],
    "experimental": [
        (base_7280, "HalExtQCWdogTimer7280.cab"),
        (base_7280, "qcpep.wd7280.cab"),
    ],
}

tasks = [(tier, base, name) for tier, items in cabs.items() for base, name in items]

def fetch(t):
    tier, base, name = t
    cab_dir = os.path.join(out_root, "cabs", tier)
    ext_dir = os.path.join(out_root, "extracted", tier, name[:-4])
    os.makedirs(cab_dir, exist_ok=True)
    os.makedirs(ext_dir, exist_ok=True)
    cab_path = os.path.join(cab_dir, name)
    if not os.path.exists(cab_path) or os.path.getsize(cab_path) == 0:
        urllib.request.urlretrieve(f"{base}/{name}", cab_path)
    subprocess.run(["7z", "x", "-y", f"-o{ext_dir}", cab_path], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return f"  [OK] {tier}/{name}"

print(f"Fetching {len(tasks)} Microsoft WHQL-signed Qualcomm ARM64 CABs into {out_root}...")
with concurrent.futures.ThreadPoolExecutor(max_workers=8) as ex:
    for line in ex.map(fetch, tasks):
        print(line)

# Goodix GT9916R SPI Touchscreen driver (ACPI\GTX09916)
gt_zip = os.path.join(out_root, "cabs", "goodix9916r.zip")
gt_dir = os.path.join(out_root, "extracted", "core", "goodix9916r")
os.makedirs(os.path.dirname(gt_zip), exist_ok=True)
os.makedirs(gt_dir, exist_ok=True)
if not os.path.exists(gt_zip) or os.path.getsize(gt_zip) == 0:
    urllib.request.urlretrieve(
        "https://github.com/NikkaGames/GT9916R-Windows-driver/releases/download/rel/goodix9916r.zip",
        gt_zip,
    )
subprocess.run(["7z", "x", "-y", f"-o{gt_dir}", gt_zip], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
print("  [OK] core/goodix9916r (Goodix GT9916R SPI Touch)")
PY
