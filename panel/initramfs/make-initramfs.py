#!/usr/bin/env python3
"""Make the small first system (initramfs) of the panel. It finds the system on the card and starts it.

usage: python -I make-initramfs.py <static arm64 busybox> <init> <udhcpc.sh> <kexec-load> <touch-firmware>
       <show-picture> <folder with start.ppm and version.ppm> <output .cpio.gz>
"""
import gzip
import hashlib
import os
import sys


def entry(number, name, mode, data=b""):
    path = name.encode() + b"\0"
    fields = (number, mode, 0, 0, 1, 0, len(data), 0, 0, 0, 0, len(path), 0)
    header = b"070701" + b"".join(b"%08X" % field for field in fields) + path
    return header + b"\0" * (-len(header) % 4) + data + b"\0" * (-len(data) % 4)


def script(path):
    with open(path, "rb") as file:
        return file.read().replace(b"\r\n", b"\n")


def main(busybox_path, init_path, network_path, kexec_path, reader_path, drawer_path, pictures, output_path):
    folders = ["bin", "dev", "etc", "proc", "sbin", "sys", "tmp", "usr", "usr/bin", "usr/sbin"]
    files = {"etc/udhcpc.sh": script(network_path), "init": script(init_path)}
    for name, path in (("busybox", busybox_path), ("kexec-load", kexec_path), ("touch-firmware", reader_path),
                       ("show-picture", drawer_path)):
        with open(path, "rb") as file:
            files["bin/" + name] = file.read()
    for name in ("start.ppm", "version.ppm"):
        with open(os.path.join(pictures, name), "rb") as file:
            files[name] = file.read()
    # The touch firmware is not here. init reads it from the frame, and that needs the folders.
    folders += ["lib", "lib/firmware", "lib/firmware/silead"]
    entries = [(name, 0o040755, b"") for name in folders] + [(name, 0o100755, data) for name, data in files.items()]
    archive = b"".join(entry(number, *item) for number, item in enumerate(entries, 1))
    archive += entry(0, "TRAILER!!!", 0)
    archive += b"\0" * (-len(archive) % 512)
    with open(output_path, "wb") as file:
        file.write(gzip.compress(archive, 9, mtime=0))
    print("content sha256 %s" % hashlib.sha256(archive).hexdigest())


if __name__ == "__main__":
    if len(sys.argv) != 9:
        sys.exit(__doc__)
    main(*sys.argv[1:])
