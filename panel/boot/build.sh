#!/bin/bash
# Build the boot loader of the panel: U-Boot and the secure firmware (TF-A).
#
# usage: build.sh <work folder> <output folder> [<extra U-Boot option> ...]
#
# The output folder gets u-boot.bin, mkimage and the parts for the card: mark.img, uboot.img, trust.img.
# Extra options are lines for the configuration, such as CONFIG_ARZOPA_START_FILE=y.
set -euo pipefail
here=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
work=$(realpath -m "$1")
output=$(realpath -m "$2")
shift 2
export CROSS_COMPILE=${CROSS_COMPILE:-aarch64-linux-gnu-}
export SOURCE_DATE_EPOCH=${SOURCE_DATE_EPOCH:-0}
# The unchanged source files of Debian 13.
debian=https://deb.debian.org/debian/pool/main
uboot=u-boot_2025.01.orig.tar.bz2
uboot_sha=cdef7d507c93f1bbd9f015ea9bc21fa074268481405501945abc6f854d5b686f
firmware=arm-trusted-firmware_2.12.1+dfsg.orig.tar.xz
firmware_sha=332c08d71867b7f0dce0bce4cb2abd80f19cb3e0a2de6fe07245c111189d6fb7

# Download $1/$2, check it against $3 and unpack it into the new folder $4.
fetch() {
  [ -d "$4" ] && return
  curl -fsSL --retry 3 -o "$work/$2" "$debian/$1/$2"
  echo "$3  $work/$2" | sha256sum -c --quiet
  mkdir "$4.new"
  tar xf "$work/$2" -C "$4.new" --strip-components 1
  mv "$4.new" "$4"
}

mkdir -p "$work" "$output"
# After a failed build, there must be no old files that look like the result.
rm -f "$output"/{u-boot.bin,mkimage,mark.img,uboot.img,trust.img}
fetch u/u-boot "$uboot" "$uboot_sha" "$work/u-boot"
fetch a/arm-trusted-firmware "$firmware" "$firmware_sha" "$work/firmware"

make -s -C "$work/firmware" -j"$(nproc)" PLAT=px30 BUILD_MESSAGE_TIMESTAMP='""' bl31

board=$work/u-boot/board/rockchip/evb_px30
cp "$here/Kconfig" "$here/panel.c" "$board/"
echo "obj-y += panel.o" > "$board/Makefile"
cp "$here/rk3326-arzopa-p156w-boot.dts" "$work/u-boot/dts/upstream/src/arm64/rockchip/"
{ cat "$here/arzopa-p156w_defconfig"; printf '%s\n' "$@"; } > "$work/u-boot/configs/arzopa-p156w_defconfig"
make -s -C "$work/u-boot" O="$work/u-boot-out" arzopa-p156w_defconfig
make -s -C "$work/u-boot" O="$work/u-boot-out" -j"$(nproc)" u-boot.bin tools

# U-Boot must not have code that writes to a disk, because it opens the internal storage of the frame.
if "${CROSS_COMPILE}nm" "$work/u-boot-out/u-boot" | grep -E ' (mmc_bwrite|mmc_berase|blk_dwrite|blk_derase)$'; then
  echo "This U-Boot can write to a disk." >&2
  exit 1
fi

cp "$work/u-boot-out/u-boot.bin" "$output/"
cp "$work/u-boot-out/tools/mkimage" "$output/"
python3 -B "$here/../image/start_parts.py" "$output/u-boot.bin" "$work/firmware/build/px30/release/bl31/bl31.elf" "$output"
