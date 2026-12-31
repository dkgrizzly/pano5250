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
    p.add_argument("--skip-words", type=int, default=0, help="Leading 32-bit words to skip")
    p.add_argument("--slice", action="store_true", help="Allow truncating trailing words beyond --words")
    args = p.parse_args()

    with open(args.input, "rb") as f:
        data = f.read()

    pad_len = (-len(data)) % 4
    if pad_len:
        data += b"\x00" * pad_len

    skip_bytes = args.skip_words * 4
    if skip_bytes >= len(data):
        data = b""
    elif skip_bytes > 0:
        data = data[skip_bytes:]

    n_words = len(data) // 4
    if not args.slice and args.skip_words == 0 and n_words > args.words:
        raise SystemExit(f"ERROR: image has {n_words} words, exceeds --words={args.words}")
    if n_words > args.words:
        n_words = args.words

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
