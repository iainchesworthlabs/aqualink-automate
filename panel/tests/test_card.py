"""The card image must have the form that the first loader of the frame reads, and never be an "update card"."""
import hashlib
import importlib.util
import pathlib
import struct
import sys

import pytest

IMAGE = pathlib.Path(__file__).parent.parent / "image"
sys.dont_write_bytecode = True
sys.path.insert(0, str(IMAGE))
import start_parts  # noqa: E402

spec = importlib.util.spec_from_file_location("make_card", IMAGE / "make-card.py")
make_card = importlib.util.module_from_spec(spec)
spec.loader.exec_module(make_card)


def elf(parts, entry):
    """A small AArch64 program with the given (address, data) parts."""
    header = struct.pack("<16sHHIQQQIHHHHHH", b"\x7fELF\2\1\1", 2, 183, 1, entry, 64, 0, 0, 64, 56, len(parts), 0, 0, 0)
    table, body, at = b"", b"", 64 + 56 * len(parts)
    for address, data in parts:
        table += struct.pack("<IIQQQQQQ", 1, 5, at + len(body), address, address, len(data), len(data), 4096)
        body += data
    return header + table + body


def test_crc32_of_rockchip():
    assert start_parts.crc32(b"") == 0
    assert start_parts.crc32(b"\1") == 0x04C10DB7


def test_uboot_part():
    part = start_parts.uboot_part(b"program!x")
    assert part[:8] == b"LOADER  "
    address, size = struct.unpack_from("<II", part, 16)
    assert (address, size) == (0x200000, 12)
    program = part[2048:]
    assert part[32:64] == hashlib.sha256(program + part[16:24] + part[28:32]).digest()


def test_trust_part():
    part = start_parts.trust_part(elf([(0x40000, b"a" * 700), (0xFF020000, b"b" * 10)], 0x40000))
    assert part[:4] == b"BL3X"
    size, = struct.unpack_from("<I", part, 12)
    assert size >> 16 == 2
    for index, address in enumerate((0x40000, 0xFF020000)):
        digest, load = struct.unpack_from("<32sI", part, 800 + 48 * index)
        name, sector, count = struct.unpack_from("<4sII", part, (size & 0xFFFF) * 4 + 256 + 16 * index)
        assert (name, load) == (b"BL31", address)
        assert digest == hashlib.sha256(part[sector * 512:(sector + count) * 512]).digest()


def test_firmware_must_start_at_its_first_part():
    with pytest.raises(ValueError):
        start_parts.trust_part(elf([(0x40000, b"a")], 0x50000))


@pytest.fixture
def parts(tmp_path):
    (tmp_path / "mark.img").write_bytes(start_parts.mark())
    for name in ("uboot.img", "trust.img", "start.fit", "system"):
        (tmp_path / name).write_bytes(name.encode())
    return tmp_path


def make(folder):
    make_card.main(folder, folder / "start.fit", folder / "system", str(folder / "card.img"))
    return folder / "card.img"


def test_card(parts):
    with open(make(parts), "rb") as card:
        head = card.read(34 * 512)
        assert head[510:520] == b"\x55\xaaEFI PART"
        card.seek(64 * 512)
        mark = card.read(1024)
        # 1 is a start card. With 0, the loader of the frame could write to the internal storage.
        assert struct.unpack_from("<I", mark, 0x268)[0] == 1
        for index, (name, first, count, _) in enumerate(make_card.LAYOUT):
            entry = head[1024 + 128 * index:][:128]
            assert struct.unpack_from("<QQ", entry, 32) == (first, first + count - 1)
            assert entry[56:].decode("utf-16le").rstrip("\0") == name
        card.seek(make_card.LAYOUT[0][1] * 512 + 3 * make_card.COPY)
        assert card.read(9) == b"uboot.img"


def test_update_card_is_refused(parts):
    mark = bytearray(start_parts.mark())
    struct.pack_into("<I", mark, 0x268, 0)
    (parts / "mark.img").write_bytes(mark)
    with pytest.raises(ValueError):
        make(parts)


def test_disk_is_refused(parts):
    with pytest.raises(ValueError):
        make_card.main(parts, parts / "start.fit", parts / "system", "/dev/sdz")
