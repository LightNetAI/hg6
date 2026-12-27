#!/usr/bin/env python3
"""
Safely deploy/restore the custom application in app1 (0x200000).

Hard rules:
  * never writes the bootloader, partition table, app0, NVS or LittleFS;
  * only app1 and the otadata selector sector are written;
  * every write is verified by readback;
  * the original otadata is backed up before the first change.

Run as root on the host, where /dev/ttyUSB0 exists.
"""

import argparse
import hashlib
import os
import struct
import subprocess
import sys
import tempfile
import time
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
APP1_OFFSET = 0x200000
APP1_SIZE = 0x1F0000
OTADATA_OFFSET = 0xD000
OTADATA_SIZE = 0x2000
SECTOR = 0x1000
DEFAULT_ESPTOOL = "/home/ics/tasmota/esptool-linux-amd64/esptool"
ORIG_OTADATA = Path("/home/ics/8Mb_extracted/partitions/01_otadata_0x00d000.bin")
BACKUP_DIR = Path("/home/ics/custom_fw/backups")

PENDING_VERIFY = 1
VALID = 2
INVALID = 3


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def sha256_file(path):
    return sha256(Path(path).read_bytes())


def make_entry(seq, state):
    """ESP-IDF esp_ota_select_entry_t (32 bytes), CRC over ota_seq only."""
    if seq <= 0:
        raise ValueError("seq must be positive")
    crc = zlib.crc32(struct.pack("<I", seq), 0xFFFFFFFF) & 0xFFFFFFFF
    return struct.pack("<I20sII", seq, b"\xff" * 20, state, crc)


def make_otadata(seq, state, slot):
    """One 4 KiB selector sector, rest erased."""
    if slot not in (0, 1):
        raise ValueError("slot must be 0 or 1")
    sector = bytearray(b"\xff" * SECTOR)
    sector[:32] = make_entry(seq, state)
    return bytes(sector)


def parse_entries(data):
    out = []
    for i in range(2):
        s = data[i * SECTOR:(i + 1) * SECTOR]
        seq, label, state, crc = struct.unpack("<I20sII", s[:32])
        calc = zlib.crc32(struct.pack("<I", seq), 0xFFFFFFFF) & 0xFFFFFFFF
        out.append({
            "sector": i, "seq": seq, "state": state,
            "crc": crc, "crc_ok": crc == calc and seq != 0,
        })
    return out


class Tool:
    def __init__(self, port, baud, esptool):
        self.port, self.baud, self.esptool = port, str(baud), esptool

    def base(self):
        return [self.esptool, "--chip", "esp32", "--port", self.port,
                "--baud", self.baud]

    def wait(self, seconds=180):
        end = time.time() + seconds
        while time.time() < end:
            if os.path.exists(self.port):
                return True
            print(f"waiting for {self.port} ...", flush=True)
            time.sleep(2)
        return os.path.exists(self.port)

    def read(self, offset, size, attempts=8):
        tmp = Path(tempfile.mkstemp(prefix="app1_r_", suffix=".bin")[1])
        try:
            for n in range(1, attempts + 1):
                if not self.wait():
                    raise RuntimeError("serial port disappeared")
                cmd = self.base() + ["read-flash", hex(offset), hex(size), str(tmp)]
                p = subprocess.run(cmd, stdout=subprocess.PIPE,
                                   stderr=subprocess.STDOUT, text=True)
                if p.returncode == 0 and tmp.exists() and tmp.stat().st_size == size:
                    return tmp.read_bytes()
                tail = (p.stdout.strip().splitlines() or [""])[-1]
                print(f"read 0x{offset:06X} try {n}/{attempts}: {tail}", flush=True)
                time.sleep(1)
            raise RuntimeError(f"read failed at 0x{offset:06X}")
        finally:
            try:
                tmp.unlink()
            except FileNotFoundError:
                pass

    def write(self, offset, data, attempts=8):
        tmp = Path(tempfile.mkstemp(prefix="app1_w_", suffix=".bin")[1])
        tmp.write_bytes(data)
        try:
            for n in range(1, attempts + 1):
                if not self.wait():
                    raise RuntimeError("serial port disappeared")
                cmd = self.base() + [
                    "write-flash", "--flash_mode", "dio", "--flash_freq", "80m",
                    "--flash_size", "8MB", hex(offset), str(tmp)
                ]
                p = subprocess.run(cmd, stdout=subprocess.PIPE,
                                   stderr=subprocess.STDOUT, text=True, timeout=300)
                if p.returncode == 0:
                    return
                tail = (p.stdout.strip().splitlines() or [""])[-1]
                print(f"write 0x{offset:06X} try {n}/{attempts}: {tail}", flush=True)
                time.sleep(1)
            raise RuntimeError(f"write failed at 0x{offset:06X}")
        finally:
            try:
                tmp.unlink()
            except FileNotFoundError:
                pass

    def write_verified(self, offset, data, chunk=0x8000):
        off = 0
        while off < len(data):
            part = data[off:off + chunk]
            print(f"write 0x{offset + off:06X} {off}/{len(data)}", end="\r", flush=True)
            self.write(offset + off, part)
            got = self.read(offset + off, len(part))
            if got != part:
                raise RuntimeError(f"readback mismatch at 0x{offset + off:06X}")
            off += len(part)
        print()


def backup_otadata(tool):
    BACKUP_DIR.mkdir(parents=True, exist_ok=True)
    dest = BACKUP_DIR / "otadata_before_custom.bin"
    if dest.exists():
        print(f"backup already exists: {dest}")
        return
    data = tool.read(OTADATA_OFFSET, OTADATA_SIZE)
    dest.write_bytes(data)
    print(f"backed up otadata to {dest} sha256={sha256(data)}")


def status(tool):
    data = tool.read(OTADATA_OFFSET, OTADATA_SIZE)
    print(f"otadata sha256={sha256(data)}")
    for e in parse_entries(data):
        print(f"  sector {e['sector']}: seq={e['seq']} state={e['state']} "
              f"crc_ok={e['crc_ok']}")
    print("app1 header:", tool.read(APP1_OFFSET, 64).hex())


def deploy(tool, image, seq, state):
    data = Path(image).read_bytes()
    if len(data) > APP1_SIZE:
        sys.exit(f"image is {len(data)} bytes; app1 max is {APP1_SIZE}")
    print(f"image {image}: {len(data)} bytes sha256={sha256(data)}")
    backup_otadata(tool)

    print("writing app1 only (app0/bootloader/partition table untouched)")
    tool.write_verified(APP1_OFFSET, data)

    # Read the current selector. Put the new entry in the sector with the
    # lower sequence, so the old entry survives a power loss.
    cur = tool.read(OTADATA_OFFSET, OTADATA_SIZE)
    entries = parse_entries(cur)
    max_seq = max(e["seq"] for e in entries)
    if seq <= max_seq:
        # app1 requires an even sequence: (seq - 1) % 2 == 1
        seq = max_seq + 1
        if seq % 2:
            seq += 1
    if seq % 2 != 0:
        sys.exit(f"app1 requires an even ota_seq, got {seq}")
    print(f"otadata sequence: {seq} (app1)")
    slot = 0 if entries[0]["seq"] <= entries[1]["seq"] else 1
    new_otadata = bytearray(cur)
    new_otadata[slot * SECTOR:(slot + 1) * SECTOR] = make_otadata(seq, state, slot)
    print(f"otadata: writing seq={seq} state={state} to sector {slot}")
    tool.write(OTADATA_OFFSET + slot * SECTOR,
               bytes(new_otadata[slot * SECTOR:(slot + 1) * SECTOR]))

    # esptool resets the chip after writing. The bootloader may immediately
    # consume a pending entry and change state (for example to ABORTED), so
    # compare sequence/CRC rather than the exact state byte.
    got = tool.read(OTADATA_OFFSET, OTADATA_SIZE)
    entries = parse_entries(got)
    chosen = entries[slot]
    if chosen["seq"] != seq or not chosen["crc_ok"]:
        sys.exit(f"otadata verification failed: {chosen}")
    if state == PENDING_VERIFY and chosen["state"] not in (PENDING_VERIFY, 4, INVALID):
        sys.exit(f"unexpected pending state after write: {chosen}")
    if state == VALID and chosen["state"] != VALID:
        sys.exit(f"unexpected valid state after write: {chosen}")
    print(f"deploy verified (otadata state now {chosen['state']})")


def restore_otadata(tool):
    data = ORIG_OTADATA.read_bytes()
    tool.write_verified(OTADATA_OFFSET, data)
    print("original otadata restored; stock app0 will boot")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("action", choices=["status", "deploy", "restore-otadata", "read-app1"])
    ap.add_argument("image", nargs="?")
    ap.add_argument("--seq", type=int, default=0)
    ap.add_argument("--state", choices=["pending", "valid", "invalid"], default="pending")
    ap.add_argument("--port", default="/dev/ttyUSB0")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--esptool", default=DEFAULT_ESPTOOL)
    args = ap.parse_args()

    state = {"pending": PENDING_VERIFY, "valid": VALID, "invalid": INVALID}[args.state]
    t = Tool(args.port, args.baud, args.esptool)
    if not t.wait():
        sys.exit(f"no serial port {args.port}")

    if args.action == "status":
        status(t)
    elif args.action == "deploy":
        if not args.image:
            sys.exit("deploy needs an image")
        deploy(t, args.image, args.seq, state)
    elif args.action == "restore-otadata":
        restore_otadata(t)
    elif args.action == "read-app1":
        out = Path(args.image or (HERE / "app1_current.bin"))
        out.write_bytes(t.read(APP1_OFFSET, APP1_SIZE))
        print(f"saved {out} sha256={sha256_file(out)}")


if __name__ == "__main__":
    main()
