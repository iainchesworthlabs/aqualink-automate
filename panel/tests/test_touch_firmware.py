"""Tests for touch-firmware.c with boot images that hold example data. The real firmware is not in this repository."""
import os
import pathlib
import struct
import subprocess

import pytest

SOURCE = pathlib.Path(__file__).parent.parent / "initramfs" / "touch-firmware.c"
BOARD = b"rockchip,rk3326-rf102g-lp3-v10"
PAGE = 2048


@pytest.fixture(scope="session")
def program(tmp_path_factory):
    path = tmp_path_factory.mktemp("build") / "touch-firmware"
    subprocess.run(["gcc", "-D_GNU_SOURCE", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover",
                    str(SOURCE), "-o", str(path)], check=True)
    return path


def table(pages=100):
    pairs = []
    for page in range(pages):
        pairs += [(0xF0, page)] + [(register, 0x31300000 + page + register) for register in range(0, 0x80, 4)]
    return b"".join(struct.pack("<II", *pair) for pair in pairs)


def kernel(*tables, shift=0):
    parts = [b"\x00\x80A\x14".ljust(56, b"\xff") + b"ARMd" + b"\xff" * (4 + 4096 + shift)]
    for item in tables:
        parts += [item, b"\xfe\xff\xff\xff" * 64]
    return b"".join(parts)


def boot_image(code, second=b"device tree " + BOARD + b"\0", ramdisk=b"r" * 5000):
    header = b"ANDROID!" + struct.pack("<8I", len(code), 0, len(ramdisk), 0, len(second), 0, 0, PAGE)
    return b"".join(part + b"\0" * (-len(part) % PAGE) for part in (header, code, ramdisk, second))


def run(program, tmp_path, image):
    source, output = tmp_path / "storage", tmp_path / "firmware"
    source.write_bytes(image)
    # The program ends at once, so it does not free its memory.
    result = subprocess.run([str(program), str(source), str(output)], capture_output=True, text=True,
                            env=dict(os.environ, ASAN_OPTIONS="detect_leaks=0"))
    assert source.read_bytes() == image
    return result, output.read_bytes() if output.exists() else None


@pytest.mark.parametrize("shift", [0, 4])
def test_reads_the_table_from_a_boot_partition(program, tmp_path, shift):
    result, firmware = run(program, tmp_path, boot_image(kernel(table(), shift=shift)))
    assert result.returncode == 0, result.stderr
    assert firmware == table()


def test_finds_the_boot_image_on_a_complete_disk(program, tmp_path):
    result, firmware = run(program, tmp_path, b"\0" * (3 << 20) + boot_image(kernel(table())))
    assert result.returncode == 0, result.stderr
    assert firmware == table()


@pytest.mark.parametrize("image, reason", [
    (b"\0" * (2 << 20), "no Android boot image"),
    (boot_image(kernel(table()), second=b"rockchip,some-other-board"), "different board"),
    (boot_image(b"\x1f\x8b" + b"\xff" * 5000), "compressed"),
    (boot_image(kernel()), "found 0 firmware tables"),
    (boot_image(kernel(table(), table())), "found 2 firmware tables"),
    (boot_image(kernel(table()))[:20000], "cannot read the boot image"),
], ids=["empty", "other-board", "compressed", "no-table", "two-tables", "too-short"])
def test_writes_nothing_if_the_image_is_not_correct(program, tmp_path, image, reason):
    result, firmware = run(program, tmp_path, image)
    assert result.returncode == 1
    assert reason in result.stderr
    assert firmware is None
