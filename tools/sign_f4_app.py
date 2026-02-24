#!/usr/bin/env python3
"""
Sign (hash) STM32 f4_app image for bootloader verification.

Phase-1 format:
- app header at APP_BASE + 0x200
- image_size_bytes populated with binary length
- image_hash populated with SHA-256 over image with hash field zeroed
"""

from __future__ import annotations

import argparse
import hashlib
import os
import struct
import subprocess
import sys
import tempfile


APP_BASE_ADDR = 0x08004000
APP_MAX_SIZE_BYTES = 0x000FC000
APP_HEADER_OFFSET_BYTES = 0x00000200
APP_IMAGE_MAGIC = 0x41505031  # "APP1"

HEADER_SIZE = 112
IMAGE_SIZE_OFFSET_IN_HEADER = 12
HASH_OFFSET_IN_HEADER = 16
HASH_LEN = 32


def _run(cmd: list[str]) -> None:
    subprocess.run(cmd, check=True)


def _load_image(args: argparse.Namespace) -> tuple[bytearray, str]:
    if args.input_bin:
        with open(args.input_bin, "rb") as f:
            return bytearray(f.read()), args.input_bin

    with tempfile.NamedTemporaryFile(delete=False, suffix=".bin") as tmp:
        tmp_path = tmp.name
    _run([args.objcopy, "-O", "binary", args.input_elf, tmp_path])
    with open(tmp_path, "rb") as f:
        data = bytearray(f.read())
    os.unlink(tmp_path)
    return data, args.input_elf


def _validate_and_patch(image: bytearray) -> bytes:
    if len(image) == 0:
        raise ValueError("Input image is empty.")
    if len(image) > APP_MAX_SIZE_BYTES:
        raise ValueError(f"Image size {len(image)} exceeds app slot {APP_MAX_SIZE_BYTES} bytes.")
    if len(image) < APP_HEADER_OFFSET_BYTES + HEADER_SIZE:
        raise ValueError("Image is too small to contain app header at offset 0x200.")

    header_base = APP_HEADER_OFFSET_BYTES
    magic = struct.unpack_from("<I", image, header_base)[0]
    if magic != APP_IMAGE_MAGIC:
        raise ValueError(
            f"Bad app magic at header offset 0x{header_base:X}: got 0x{magic:08X}, expected 0x{APP_IMAGE_MAGIC:08X}."
        )

    struct.pack_into("<I", image, header_base + IMAGE_SIZE_OFFSET_IN_HEADER, len(image))

    hash_start = header_base + HASH_OFFSET_IN_HEADER
    hash_end = hash_start + HASH_LEN
    image[hash_start:hash_end] = b"\x00" * HASH_LEN

    digest = hashlib.sha256(image).digest()
    image[hash_start:hash_end] = digest

    return bytes(image)


def _build_arg_parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(description="Patch f4_app header with image size + SHA-256.")
    p.add_argument("--input-bin", help="Input binary image (from app base).")
    p.add_argument("--input-elf", help="Input ELF; script will run objcopy to produce binary first.")
    p.add_argument("--output-bin", required=True, help="Output signed binary path.")
    p.add_argument("--output-hex", help="Optional output Intel HEX path with base address applied.")
    p.add_argument("--objcopy", default="arm-none-eabi-objcopy", help="objcopy executable path/name.")
    return p


def main() -> int:
    parser = _build_arg_parser()
    args = parser.parse_args()

    if bool(args.input_bin) == bool(args.input_elf):
        parser.error("Provide exactly one of --input-bin or --input-elf.")

    image, source = _load_image(args)
    signed = _validate_and_patch(image)

    os.makedirs(os.path.dirname(os.path.abspath(args.output_bin)), exist_ok=True)
    with open(args.output_bin, "wb") as f:
        f.write(signed)

    print(f"Signed image written: {args.output_bin}")
    print(f"Source image: {source}")
    print(f"Image size: {len(signed)} bytes")

    if args.output_hex:
        _run(
            [
                args.objcopy,
                "-I",
                "binary",
                "-O",
                "ihex",
                "--change-addresses",
                f"0x{APP_BASE_ADDR:08X}",
                args.output_bin,
                args.output_hex,
            ]
        )
        print(f"Signed HEX written: {args.output_hex}")

    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except subprocess.CalledProcessError as exc:
        print(f"Command failed: {exc}", file=sys.stderr)
        raise
    except ValueError as exc:
        print(str(exc), file=sys.stderr)
        raise SystemExit(2)
