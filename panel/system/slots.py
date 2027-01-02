"""The two systems on the card. Each one is a read-only image (squashfs) in its own partition, system-a or system-b.

The file slot.txt on the log partition names the system to start, and trial.txt a system that must prove itself first
(see `start` and initramfs/init)."""
import fcntl
import glob
import hashlib
import os
import struct
import subprocess
import tempfile

HEAD = 4096  # Without its first bytes, an image is not a system, so nothing can start it.
CHUNK = 1 << 20
SETRO = 0x125D  # BLKROSET


class Refused(Exception):
    pass


def other(running):
    return "b" if running == "a" else "a"


def partition(name):
    """Return the partition of the SD card with this name. Never the internal storage."""
    for path in glob.glob("/sys/class/block/mmcblk*p*"):
        with open(path + "/uevent") as file:
            found = "PARTNAME=%s\n" % name in file.read()
        kind = os.path.join(os.path.dirname(os.path.realpath(path)), "device/type")
        if found and os.path.exists(kind) and open(kind).read().strip() == "SD":
            return "/dev/" + os.path.basename(path)
    raise Refused("There is no partition %s on the card." % name)


def version(letter):
    """Return the version of a system on the card, or an empty text if there is no complete system."""
    try:
        device = partition("system-" + letter)
    except (Refused, OSError):
        return ""
    with tempfile.TemporaryDirectory() as folder:
        if subprocess.run(["mount", "-t", "squashfs", "-o", "ro", device, folder], capture_output=True).returncode:
            return ""
        try:
            with open(folder + "/opt/panel/version") as file:
                return file.read().strip()
        except OSError:
            return ""
        finally:
            subprocess.run(["umount", folder], capture_output=True)


def make_writable(device):
    handle = os.open(device, os.O_RDWR)
    try:
        fcntl.ioctl(handle, SETRO, struct.pack("i", 0))
    finally:
        os.close(handle)


def copy(source, size, digest, write):
    """Pass one part of the update to write() and check it."""
    seen, left = hashlib.sha256(), size
    while left:
        block = source.read(min(CHUNK, left))
        if not block:
            raise Refused("The update file is too short.")
        seen.update(block)
        write(block)
        left -= len(block)
    if seen.hexdigest() != digest:
        raise Refused("A part of the update has a wrong checksum.")


class Joined:
    """The first bytes that are in memory, and then the rest of a file."""

    def __init__(self, head, rest):
        self.head, self.rest = head, rest

    def read(self, count):
        block, self.head = self.head, b""
        return block or self.rest.read(count)


def write(disk, source, size, digest):
    """Write a system image and read it back. The first bytes come last, so an image that is not complete or not correct
    cannot start, also after a power failure."""
    head = source.read(min(HEAD, size))
    if len(head) != min(HEAD, size):
        raise Refused("The update file is too short.")
    disk.seek(0)
    disk.write(bytes(len(head)))
    os.fsync(disk.fileno())

    copy(Joined(head, source), size, digest, lambda block: block is head or disk.write(block))
    os.fsync(disk.fileno())
    os.posix_fadvise(disk.fileno(), 0, 0, os.POSIX_FADV_DONTNEED)
    disk.seek(len(head))
    copy(Joined(head, disk), size, digest, lambda block: None)
    disk.seek(0)
    disk.write(head)
    os.fsync(disk.fileno())
    os.posix_fadvise(disk.fileno(), 0, 0, os.POSIX_FADV_DONTNEED)
    disk.seek(0)
    if disk.read(len(head)) != head:
        raise Refused("The card did not keep the new system.")
