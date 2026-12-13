#!/usr/bin/env python3
"""Patch a verified stock SPI Flash backup into a cold-boot microSD DestBin.bin image."""

import argparse
import hashlib
import os
import struct

EXPECTED_SPI_SIZE = 1048576
EXPECTED_SPI_SHA256 = "8858820c68c323be3c2d89156815d1fc9c30002e90745f2e44b6011b9129888c"

PATCH_CALL_SPI_OFF = 0x002950
OLD_JAL_INSN = 0x040007E9  # l.jal 0x020024f4 (from PC 0x02000550)
NEW_JAL_INSN = 0x04009CE8  # l.jal 0x020278f0 (from PC 0x02000550)

CAVE_SPI_OFF = 0x029CF0
CAVE_MAX_BYTES = 1076


def main() -> int:
    ap = argparse.ArgumentParser(description="Build cold-boot DestBin.bin from verified SPI Flash backup.")
    ap.add_argument("--backup", required=True, help="Path to verified 1 MiB stock spi_flash_backup.bin")
    ap.add_argument("--hook", required=True, help="Path to compiled sd_hook.bin")
    ap.add_argument("--out", required=True, help="Output path for DestBin.bin")
    args = ap.parse_args()

    with open(args.backup, "rb") as f:
        spi = bytearray(f.read())

    if len(spi) != EXPECTED_SPI_SIZE:
        raise RuntimeError(f"Unexpected backup size: {len(spi)} != {EXPECTED_SPI_SIZE}")

    spi_sha = hashlib.sha256(spi).hexdigest()
    if spi_sha != EXPECTED_SPI_SHA256:
        raise RuntimeError(f"Backup SHA-256 mismatch: {spi_sha} != {EXPECTED_SPI_SHA256}")

    with open(args.hook, "rb") as f:
        hook = f.read()

    if not (0 < len(hook) <= CAVE_MAX_BYTES):
        raise RuntimeError(f"Hook size {len(hook)} out of range (1..{CAVE_MAX_BYTES})")
    if len(hook) % 4 != 0:
        raise RuntimeError(f"Hook size {len(hook)} is not 4-byte aligned")

    cur_insn = struct.unpack_from("<I", spi, PATCH_CALL_SPI_OFF)[0]
    if cur_insn != OLD_JAL_INSN:
        raise RuntimeError(
            f"Unexpected instruction at SPI 0x{PATCH_CALL_SPI_OFF:06x}: 0x{cur_insn:08x} != 0x{OLD_JAL_INSN:08x}"
        )

    orig = bytes(spi)
    struct.pack_into("<I", spi, PATCH_CALL_SPI_OFF, NEW_JAL_INSN)
    spi[CAVE_SPI_OFF : CAVE_SPI_OFF + len(hook)] = hook

    out_dir = os.path.dirname(os.path.abspath(args.out))
    if out_dir:
        os.makedirs(out_dir, exist_ok=True)
    with open(args.out, "wb") as f:
        f.write(spi)

    diff_bytes = sum(1 for a, b in zip(orig, spi) if a != b)
    out_sha = hashlib.sha256(spi).hexdigest()
    print(f"Created {args.out} ({len(spi)} bytes)")
    print(f"  sd_hook.bin : {len(hook)} / {CAVE_MAX_BYTES} bytes")
    print(f"  SPI 0x{PATCH_CALL_SPI_OFF:06x}: 0x{OLD_JAL_INSN:08x} -> 0x{NEW_JAL_INSN:08x}")
    print(f"  SPI 0x{CAVE_SPI_OFF:06x}..0x{CAVE_SPI_OFF + len(hook):06x}: {len(hook)} bytes written")
    print(f"  Diff bytes  : {diff_bytes} / {len(spi)} (BLDR 0x0000..0x01ff untouched)")
    print(f"  DestBin SHA256: {out_sha}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
