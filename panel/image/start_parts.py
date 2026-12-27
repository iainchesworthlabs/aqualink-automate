#!/usr/bin/env python3
"""Pack U-Boot and the secure firmware so that the first loader of the frame starts them from a card.

usage: start_parts.py <u-boot.bin> <bl31.elf> <output folder>

The first loader is on the internal storage of the frame. It prepares the memory and looks at the
card. When sector 64 has the right mark, it loads two partitions from the card:
  uboot  the "LOADER" header and U-Boot
  trust  the "BL3X" header and the secure firmware (TF-A BL31), one part for each segment
The card needs no loader of its own. These formats come from the tools in Rockchip's U-Boot.
"""
import hashlib
import pathlib
import struct
import sys

SECTOR = 512
MARK_MAGIC = 0xFCDC8C3B
MARK_AT = 0x268
# 1 = start from this card. 0 = "update card": the loader of the frame could then write to the
# internal storage. So this program can only write 1.
START_CARD = 1
UBOOT_ADDRESS = 0x200000
UBOOT_HEADER = 2048
TRUST_HEADER = 2048
TRUST_HASHES_AT = 800
SIGNATURE = 256
SHA256 = 3


def mark():
    """Return the sectors for sector 64 of the card."""
    data = bytearray(2 * SECTOR)
    struct.pack_into("<I", data, 0, MARK_MAGIC)
    struct.pack_into("<I", data, MARK_AT, START_CARD)
    return bytes(data)


def crc32(data):
    """The checksum of Rockchip: polynomial 0x04C10DB7, start 0, not reflected."""
    table = []
    for index in range(256):
        value = index << 24
        for _ in range(8):
            value = (value << 1) ^ (0x04C10DB7 if value & 0x80000000 else 0)
        table.append(value & 0xFFFFFFFF)
    result = 0
    for byte in data:
        result = (result << 8 & 0xFFFFFFFF) ^ table[(result >> 24) ^ byte]
    return result


def uboot_part(program):
    """Return the uboot partition: a header with the address and checksums, then U-Boot."""
    program += b"\0" * (-len(program) % 4)
    place = struct.pack("<II", UBOOT_ADDRESS, len(program))
    length = struct.pack("<I", hashlib.sha256().digest_size)
    digest = hashlib.sha256(program + place + length).digest()
    header = b"LOADER  " + bytes(8) + place + struct.pack("<I", crc32(program)) + length + digest
    return header.ljust(UBOOT_HEADER, b"\0") + program


def segments(elf):
    """Return (address, data) of each part of an AArch64 program that goes into the memory."""
    if elf[:7] != b"\x7fELF\2\1\1" or struct.unpack_from("<H", elf, 18)[0] != 183:
        raise ValueError("The secure firmware is not an AArch64 ELF file.")
    entry, table = struct.unpack_from("<QQ", elf, 24)
    size, count = struct.unpack_from("<HH", elf, 54)
    found = []
    for index in range(count):
        kind, _, at, _, address, length = struct.unpack_from("<IIQQQQ", elf, table + index * size)
        if kind == 1 and length:
            found.append((address, elf[at:at + length]))
    # The loader starts the first part at its first byte.
    if not found or found[0][0] != entry:
        raise ValueError("The secure firmware does not start at its first part.")
    return found


def trust_part(elf):
    """Return the trust partition: a header with one entry for each segment, then the segments."""
    parts = segments(elf)
    entries_at = -(-(TRUST_HASHES_AT + 48 * len(parts)) // 4) * 4
    header = bytearray(TRUST_HEADER)
    struct.pack_into("<4sIII", header, 0, b"BL3X", 0x100, SHA256, len(parts) << 16 | entries_at // 4)
    body = b""
    for index, (address, data) in enumerate(parts):
        data += b"\0" * (-len(data) % SECTOR)
        start = (TRUST_HEADER + len(body)) // SECTOR
        struct.pack_into("<32sII", header, TRUST_HASHES_AT + 48 * index, hashlib.sha256(data).digest(), address, 0)
        struct.pack_into("<4sII", header, entries_at + SIGNATURE + 16 * index, b"BL31", start, len(data) // SECTOR)
        body += data
    return bytes(header) + body


if __name__ == "__main__":
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    output = pathlib.Path(sys.argv[3])
    (output / "uboot.img").write_bytes(uboot_part(pathlib.Path(sys.argv[1]).read_bytes()))
    (output / "trust.img").write_bytes(trust_part(pathlib.Path(sys.argv[2]).read_bytes()))
    (output / "mark.img").write_bytes(mark())
