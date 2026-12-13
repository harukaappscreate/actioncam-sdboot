#!/usr/bin/env python3
"""Pack boot_stub.bin (252 B) + 4B len + launcher_main.bin into APP.BIN and verify stub."""

import argparse
import os
import struct


def main() -> int:
    ap = argparse.ArgumentParser(description="Pack APP.BIN self-relocating launcher.")
    ap.add_argument("--stub", required=True, help="Path to boot_stub.bin")
    ap.add_argument("--main", required=True, help="Path to launcher_main.bin")
    ap.add_argument("--out", required=True, help="Output path for APP.BIN")
    args = ap.parse_args()

    with open(args.stub, "rb") as f:
        stub = f.read()
    with open(args.main, "rb") as f:
        payload = bytearray(f.read())

    if not (0 < len(stub) <= 252):
        raise RuntimeError(f"boot_stub size {len(stub)} out of range (1..252)")
    if len(stub) % 4 != 0:
        raise RuntimeError(f"boot_stub size {len(stub)} not 4-byte aligned")

    while len(payload) % 4 != 0:
        payload.append(0)

    if len(payload) == 0 or len(payload) > 98304:
        raise RuntimeError(f"launcher_main size {len(payload)} out of range (1..98304)")

    # Verify stub ends with `l.jr r11` (0x44005800) so r9/r1 tail-call returns cleanly
    last_word = struct.unpack_from("<I", stub, len(stub) - 4)[0]
    if last_word != 0x44005800:
        raise RuntimeError(f"Expected l.jr r11 (0x44005800) at end of stub, got 0x{last_word:08x}")

    image = bytearray(256 + len(payload))
    image[0 : len(stub)] = stub
    struct.pack_into("<I", image, 252, len(payload))
    image[256:] = payload

    if len(image) > 262144:
        raise RuntimeError(f"Packed APP.BIN exceeds 256 KiB sd_hook limit: {len(image)}")

    out_dir = os.path.dirname(os.path.abspath(args.out))
    if out_dir:
        os.makedirs(out_dir, exist_ok=True)
    with open(args.out, "wb") as f:
        f.write(image)

    print(f"Packed {args.out}: stub={len(stub)} B + payload={len(payload)} B -> total={len(image)} B")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
