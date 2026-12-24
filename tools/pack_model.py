#!/usr/bin/env python3
"""Pack the model files into one image for Sundial OS.

Sundial OS has no file system. The Pi firmware (or QEMU) loads this image at a
fixed physical address before the kernel starts, and the kernel maps it into
the inference program. The format is in kernel/model.h:

  page 0      header: nine little-endian 64-bit numbers, then zeros
  page 1...   the weights file
  next page   the tokenizer file (starts on a page boundary)

usage: pack_model.py <weights.bin> <tokenizer.bin> <out.bin>
"""

import struct
import sys
import zlib

PAGE = 4096
MAGIC = int.from_bytes(b"SUNDMODL", "little")
VERSION = 1


def round_up(n):
    return (n + PAGE - 1) // PAGE * PAGE


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    weights_path, tokenizer_path, out_path = sys.argv[1:]
    with open(weights_path, "rb") as f:
        weights = f.read()
    with open(tokenizer_path, "rb") as f:
        tokenizer = f.read()
    if not weights or not tokenizer:
        sys.exit("pack_model.py: a model file is empty")

    weights_offset = PAGE
    tokenizer_offset = weights_offset + round_up(len(weights))
    total_size = tokenizer_offset + round_up(len(tokenizer))
    weights_crc = zlib.crc32(weights)
    tokenizer_crc = zlib.crc32(tokenizer)

    header = struct.pack(
        "<9Q",
        MAGIC, VERSION, total_size,
        weights_offset, len(weights), weights_crc,
        tokenizer_offset, len(tokenizer), tokenizer_crc,
    )

    image = bytearray(total_size)
    image[: len(header)] = header
    image[weights_offset : weights_offset + len(weights)] = weights
    image[tokenizer_offset : tokenizer_offset + len(tokenizer)] = tokenizer
    with open(out_path, "wb") as f:
        f.write(image)

    print(f"{out_path}: {total_size} bytes ({total_size // PAGE} pages)")
    print(f"  weights    offset {weights_offset:#x}  size {len(weights)}  crc32 {weights_crc:#010x}")
    print(f"  tokenizer  offset {tokenizer_offset:#x}  size {len(tokenizer)}  crc32 {tokenizer_crc:#010x}")


if __name__ == "__main__":
    main()
