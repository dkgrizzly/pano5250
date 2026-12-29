#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Convert a flat little-endian binary image into a 32-bit hex word file."""

import argparse
import os
import struct


def main():
    p = argparse.ArgumentParser(description="Convert binary to $readmemh 32-bit word hex.")
    p.add_argument("input", help="Input raw binary file")
    p.add_argument("-o", "--output", required=True, help="Output hex file")
    p.add_argument("--words", type=int, default=4096, help="Total SRAM words to pad to")
    args = p.parse_args()

    with open(args.input, "rb") as f:
        data = f.read()

    pad_len = (-len(data)) % 4
    if pad_len:
        data += b"\x00" * pad_len

    n_words = len(data) // 4
    if n_words > args.words:
        raise SystemExit(f"ERROR: image has {n_words} words, exceeds --words={args.words}")

    out_dir = os.path.dirname(args.output)
    if out_dir:
        os.makedirs(out_dir, exist_ok=True)

    with open(args.output, "w", encoding="ascii") as f:
        for i in range(n_words):
            word = struct.unpack_from("<I", data, i * 4)[0]
            f.write(f"{word:08x}\n")
        for _ in range(args.words - n_words):
            f.write("00000000\n")

    print(f"Wrote {args.output}: {n_words} code/data words (padded to {args.words})")


if __name__ == "__main__":
    main()
