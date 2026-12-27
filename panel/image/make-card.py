#!/usr/bin/env python3
"""Make the SD card image of the panel. People write it to a card with Raspberry Pi Imager or a similar program.

usage: python3 make-card.py <folder with mark.img, uboot.img, trust.img> <start.fit> <system.squashfs> <output .img>

The card has a GPT with these partitions. The names are important, the positions are not:
  uboot, trust        the boot loader (see start_parts.py)
  boot                the first system: kernel, initramfs and hardware description in one FIT file
  testlog             a FAT partition with the settings and the logs
  system-a, system-b  two places for the system. An upgrade goes to the one that is not in use.
The program writes only a file, never a disk.
"""
import os
import pathlib
import struct
import sys
import uuid
import zlib

import start_parts

SECTOR = 512
MARK_SECTOR = 64
LINUX_DATA = uuid.UUID("0FC63DAF-8483-4772-8E79-3D69D8477DE4")
BASIC_DATA = uuid.UUID("EBD0A0A2-B9E5-4433-87C0-68B6B72699C7")
MIB = 2048  # Sectors
# Name, first sector, number of sectors, type
LAYOUT = (
    ("uboot", 8 * MIB, 4 * MIB, LINUX_DATA),
    ("trust", 12 * MIB, 4 * MIB, LINUX_DATA),
    ("boot", 16 * MIB, 64 * MIB, LINUX_DATA),
    ("testlog", 80 * MIB, 64 * MIB, BASIC_DATA),
    ("system-a", 144 * MIB, 512 * MIB, LINUX_DATA),
    ("system-b", 656 * MIB, 512 * MIB, LINUX_DATA),
)
TOTAL = 1169 * MIB
# If a copy of U-Boot or the secure firmware is damaged, the loader of the frame tries the next one.
COPY = 512 * 1024


def partition_tables():
    """Return the first 34 sectors and the last 33 sectors of the card."""
    entries = b""
    for name, first, count, kind in LAYOUT:
        unique = uuid.uuid5(uuid.NAMESPACE_DNS, "p156w-panel-" + name)
        entries += struct.pack("<16s16sQQQ72s", kind.bytes_le, unique.bytes_le, first, first + count - 1, 0,
                               name.encode("utf-16le"))
    entries = entries.ljust(128 * 128, b"\0")
    disk = uuid.uuid5(uuid.NAMESPACE_DNS, "p156w-panel-disk").bytes_le

    def header(here, other, entries_at):
        def pack(crc):
            return struct.pack("<8sIIIIQQQQ16sQIII", b"EFI PART", 0x10000, 92, crc, 0, here, other, 34, TOTAL - 34,
                               disk, entries_at, 128, 128, zlib.crc32(entries))
        return pack(zlib.crc32(pack(0))).ljust(SECTOR, b"\0")

    mbr = bytearray(SECTOR)
    mbr[446:462] = struct.pack("<B3sB3sII", 0, b"\0\2\0", 0xEE, b"\xff\xff\xff", 1, TOTAL - 1)
    mbr[510:512] = b"\x55\xaa"
    return bytes(mbr) + header(1, TOTAL - 1, 2) + entries, entries + header(TOTAL - 1, 1, TOTAL - 33)


def empty_fat16(first, count):
    """Return the start of an empty FAT16 file system: boot sector, two tables and the root directory."""
    per_cluster, reserved, root_entries, table = 4, 4, 512, 128
    clusters = (count - reserved - 2 * table - root_entries // 16) // per_cluster
    if not 4085 <= clusters <= min(65524, table * 256 - 2):
        raise ValueError("The log partition has a wrong size (%d clusters)." % clusters)
    boot = bytearray(SECTOR)
    struct.pack_into("<3s8sHBHBHHBHHHII", boot, 0, b"\xeb\x3c\x90", b"MSDOS5.0", SECTOR, per_cluster, reserved, 2,
                     root_entries, 0, 0xF8, table, 63, 255, first, count)
    struct.pack_into("<BBBI11s8s", boot, 36, 0x80, 0, 0x29, 0x20261227, b"PANEL      ", b"FAT16   ")
    boot[510:512] = b"\x55\xaa"
    one_table = b"\xf8\xff\xff\xff".ljust(table * SECTOR, b"\0")
    label = (b"PANEL      " + b"\x08").ljust(32, b"\0")
    return bytes(boot).ljust(reserved * SECTOR, b"\0") + 2 * one_table + label.ljust(root_entries * 32, b"\0")


def copies(data, room):
    if len(data) > COPY:
        raise ValueError("A part of the boot loader is larger than %d bytes." % COPY)
    return data.ljust(COPY, b"\0") * (room // COPY)


def main(loader, start, system, output):
    if output.startswith(("/dev/", "\\\\.\\", "//./")):
        raise ValueError("The output must be a file, not a disk.")
    loader = pathlib.Path(loader)
    places = {name: (first * SECTOR, count * SECTOR) for name, first, count, _ in LAYOUT}
    first_table, last_table = partition_tables()
    mark = (loader / "mark.img").read_bytes()
    if mark != start_parts.mark():
        raise ValueError("The mark for the first loader is wrong.")
    parts = {
        "uboot": copies((loader / "uboot.img").read_bytes(), places["uboot"][1]),
        "trust": copies((loader / "trust.img").read_bytes(), places["trust"][1]),
        "boot": pathlib.Path(start).read_bytes(),
        "testlog": empty_fat16(places["testlog"][0] // SECTOR, places["testlog"][1] // SECTOR),
        "system-a": pathlib.Path(system).read_bytes(),
    }
    with open(output, "wb") as file:
        # The empty parts are holes in the file.
        os.truncate(file.fileno(), TOTAL * SECTOR)
        file.write(first_table)
        file.seek(MARK_SECTOR * SECTOR)
        file.write(mark)
        for name, data in parts.items():
            at, room = places[name]
            if len(data) > room:
                raise ValueError("The part %s is too large (%d bytes)." % (name, len(data)))
            file.seek(at)
            file.write(data)
        file.seek(TOTAL * SECTOR - len(last_table))
        file.write(last_table)


if __name__ == "__main__":
    if len(sys.argv) != 5:
        sys.exit(__doc__)
    main(*sys.argv[1:])
