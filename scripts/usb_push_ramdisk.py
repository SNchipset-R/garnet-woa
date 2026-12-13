#!/usr/bin/env python3
"""
usb_push_ramdisk.py — PC-to-RAM USB Push Uploader for Xiaomi garnet (SM7435)

Streams a bootable FAT32 EFI image (e.g. out/garnet-tiny11-winpe.img) straight
from your PC over a normal USB cable into the phone's RAM while running
Mu-garnet-usbpush-{ft3683,gt9916r}.img — NO USB-C OTG drive needed and ZERO
internal flash writes!

Works out-of-the-box on Linux (zero third-party packages via usbdevfs ioctls),
and on Windows/macOS when pyusb (`pip install pyusb`) is installed.

Usage:
    python3 scripts/usb_push_ramdisk.py out/garnet-tiny11-winpe.img
"""
import argparse
import ctypes
import fcntl
import os
import pathlib
import struct
import sys
import time

GARNET_VID = 0x18D1
GARNET_PID = 0xD00D
EP_OUT = 0x01
EP_IN = 0x81
CHUNK_SIZE = 1024 * 1024  # 1 MiB per transfer (16 KiB per usbdevfs ioctl on Linux)
LINUX_BULK_SLICE = 16384  # Safe maximum for USBDEVFS_BULK across all kernels

# Linux usbdevfs ioctl numbers (x86_64 / arm64)
_USBDEVFS_BULK = 0xC0185502
_USBDEVFS_CLAIMINTERFACE = 0x8004550F
_USBDEVFS_RELEASEINTERFACE = 0x80045510


class _UsbDevFsBulkTransfer(ctypes.Structure):
    _fields_ = [
        ("ep", ctypes.c_uint),
        ("len", ctypes.c_uint),
        ("timeout", ctypes.c_uint),
        ("data", ctypes.c_void_p),
    ]


class LinuxUsbDev:
    """Zero-dependency Linux usbdevfs bulk transport."""

    def __init__(self, dev_path: str):
        self.dev_path = dev_path
        self.fd = os.open(dev_path, os.O_RDWR)
        iface = struct.pack("I", 0)
        fcntl.ioctl(self.fd, _USBDEVFS_CLAIMINTERFACE, iface)

    def write(self, data: bytes, timeout_ms: int = 10000) -> int:
        mv = memoryview(data)
        total = 0
        while total < len(mv):
            chunk = bytes(mv[total : total + LINUX_BULK_SLICE])
            buf = ctypes.create_string_buffer(chunk, len(chunk))
            req = _UsbDevFsBulkTransfer(EP_OUT, len(chunk), timeout_ms, ctypes.addressof(buf))
            n = fcntl.ioctl(self.fd, _USBDEVFS_BULK, req)
            if n < 0:
                raise OSError(f"USB bulk write failed ({n})")
            total += n
            if n == 0:
                break
        return total

    def read(self, size: int = 512, timeout_ms: int = 15000) -> bytes:
        buf = ctypes.create_string_buffer(size)
        req = _UsbDevFsBulkTransfer(EP_IN, size, timeout_ms, ctypes.addressof(buf))
        n = fcntl.ioctl(self.fd, _USBDEVFS_BULK, req)
        if n < 0:
            raise OSError(f"USB bulk read failed ({n})")
        return buf.raw[:n]

    def close(self):
        try:
            fcntl.ioctl(self.fd, _USBDEVFS_RELEASEINTERFACE, struct.pack("I", 0))
        except OSError:
            pass
        os.close(self.fd)


def find_linux_usbdev(vid: int, pid: int) -> str | None:
    sys_usb = pathlib.Path("/sys/bus/usb/devices")
    if not sys_usb.is_dir():
        return None
    vid_s = f"{vid:04x}"
    pid_s = f"{pid:04x}"
    for dev in sys_usb.iterdir():
        v_file = dev / "idVendor"
        p_file = dev / "idProduct"
        if not (v_file.is_file() and p_file.is_file()):
            continue
        if v_file.read_text().strip().lower() == vid_s and p_file.read_text().strip().lower() == pid_s:
            bus = int((dev / "busnum").read_text().strip())
            addr = int((dev / "devnum").read_text().strip())
            return f"/dev/bus/usb/{bus:03d}/{addr:03d}"
    return None


class PyUsbDev:
    """Cross-platform fallback using pyusb."""

    def __init__(self, dev):
        import usb.util
        self.dev = dev
        self._util = usb.util
        self.dev.set_configuration()
        self._util.claim_interface(self.dev, 0)

    def write(self, data: bytes, timeout_ms: int = 10000) -> int:
        return self.dev.write(EP_OUT, data, timeout=timeout_ms)

    def read(self, size: int = 512, timeout_ms: int = 15000) -> bytes:
        return bytes(self.dev.read(EP_IN, size, timeout=timeout_ms))

    def close(self):
        try:
            self._util.release_interface(self.dev, 0)
        except Exception:
            pass


def open_garnet_device(wait_seconds: int):
    deadline = time.monotonic() + wait_seconds
    printed_wait = False
    while True:
        if sys.platform.startswith("linux"):
            path = find_linux_usbdev(GARNET_VID, GARNET_PID)
            if path:
                try:
                    return LinuxUsbDev(path), path
                except PermissionError:
                    sys.exit(
                        f"Permission denied opening {path}.\n"
                        f"Run with sudo:  sudo python3 {' '.join(sys.argv)}"
                    )
        else:
            try:
                import usb.core
            except ImportError:
                sys.exit("Install pyusb on Windows/macOS: pip install pyusb")
            dev = usb.core.find(idVendor=GARNET_VID, idProduct=GARNET_PID)
            if dev is not None:
                return PyUsbDev(dev), f"usb:{GARNET_VID:04x}:{GARNET_PID:04x}"

        if time.monotonic() >= deadline:
            sys.exit(
                f"Timed out waiting for Xiaomi garnet USB Push Loader ({GARNET_VID:04X}:{GARNET_PID:04X}).\n"
                "Make sure you ran: fastboot boot out/Mu-garnet-usbpush-<panel>.img"
            )
        if not printed_wait:
            print(f"Waiting for garnet USB Push Loader ({GARNET_VID:04X}:{GARNET_PID:04X})...")
            printed_wait = True
        time.sleep(0.5)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=pathlib.Path, help="Path to garnet-tiny11-winpe.img")
    parser.add_argument("--wait", type=int, default=60, help="Seconds to wait for device (default: 60)")
    args = parser.parse_args()

    if not args.image.is_file():
        sys.exit(f"Image not found: {args.image}")

    total_size = args.image.stat().st_size
    if total_size < 1024 * 1024:
        sys.exit(f"Image too small ({total_size} bytes): {args.image}")

    dev, loc = open_garnet_device(args.wait)
    print(f"Connected to garnet USB Push Loader at {loc}")
    print(f"Image: {args.image.name} ({total_size / (1024 * 1024):.1f} MiB)")

    try:
        cmd = f"GARNETPUSH {total_size}\n".encode("ascii")
        dev.write(cmd)
        reply = dev.read(512).decode("ascii", errors="replace").strip()
        if not reply.startswith("READY"):
            sys.exit(f"Phone rejected push command: {reply!r}")

        print("Phone allocated RAM buffer! Streaming image over USB...")
        sent = 0
        t0 = time.monotonic()
        with args.image.open("rb") as f:
            while sent < total_size:
                chunk = f.read(CHUNK_SIZE)
                if not chunk:
                    break
                dev.write(chunk, timeout_ms=20000)
                sent += len(chunk)
                elapsed = max(time.monotonic() - t0, 0.001)
                mb_s = (sent / (1024 * 1024)) / elapsed
                pct = (sent * 100.0) / total_size
                bar_len = 28
                filled = int(bar_len * sent // total_size)
                bar = "=" * filled + ">" + " " * max(0, bar_len - filled - 1)
                print(
                    f"\r  [{bar}] {pct:5.1f}%  {sent / (1024*1024):6.1f} / {total_size / (1024*1024):.1f} MiB  ({mb_s:5.1f} MiB/s)",
                    end="",
                    flush=True,
                )
        print()

        done = dev.read(512, timeout_ms=30000).decode("ascii", errors="replace").strip()
        if not done.startswith("DONE"):
            sys.exit(f"Unexpected completion response from phone: {done!r}")

        elapsed = time.monotonic() - t0
        print(f"SUCCESS! Uploaded {total_size / (1024*1024):.1f} MiB in {elapsed:.1f}s.")
        print("Your phone is now mounting the RAM disk and launching Tiny11 ARM64 WinPE!")
    finally:
        dev.close()


if __name__ == "__main__":
    main()
