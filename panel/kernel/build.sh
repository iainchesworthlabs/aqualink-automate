#!/bin/bash
# Build the Linux kernel of the wall panel.
#
# usage: build.sh <work folder> <output folder> <folder with regulatory.db and regulatory.db.p7s>
#
# The work folder keeps the source and the object files, so a second build is quick. The output is the file
# "Image", the device tree "panel.dtb" and the folder "modules" with the Wi-Fi drivers.
# Necessary Debian or Ubuntu packages: gcc-aarch64-linux-gnu bc bison flex libssl-dev libelf-dev cpp curl kmod
set -euo pipefail

VERSION=7.1.2
SHA256=658e485cfae76b4e2427ceeb582835929988037ae054c6a991dcb1f7cff968a9
SOURCE=https://codeload.github.com/gregkh/linux/tar.gz/refs/tags/v$VERSION
BOARD=rk3326-arzopa-p156w

[ $# = 3 ] || { sed -n '2,9s/^# \{0,1\}//p' "$0"; exit 2; }
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$1" "$2"
work=$(cd "$1" && pwd)
output=$(cd "$2" && pwd)
regulatory=$(cd "$3" && pwd)
tree=$work/linux-$VERSION
stamp=$(cat "$here"/patches/frame156/*.patch "$here"/patches/*.patch | sha256sum | cut -d' ' -f1)

if [ "$(cat "$tree/.patches" 2>/dev/null)" != "$stamp" ]; then
  archive=$work/linux-$VERSION.tar.gz
  if ! echo "$SHA256  $archive" | sha256sum --check --status 2>/dev/null; then
    curl --fail --location --silent --show-error --retry 3 --output "$archive" "$SOURCE"
    echo "$SHA256  $archive" | sha256sum --check --quiet
  fi
  rm -rf "$tree"
  tar -xzf "$archive" -C "$work"
  # The patches of the similar frame come first, then those of this frame.
  for change in "$here"/patches/frame156/*.patch "$here"/patches/*.patch; do
    patch --directory="$tree" --strip=1 --forward --silent --no-backup-if-mismatch < "$change"
  done
  echo "$stamp" > "$tree/.patches"
fi

cd "$tree"
export ARCH=arm64 CROSS_COMPILE=${CROSS_COMPILE:-aarch64-linux-gnu-}
export KBUILD_BUILD_TIMESTAMP="${KBUILD_BUILD_TIMESTAMP:-1970-01-01}" KBUILD_BUILD_USER=panel KBUILD_BUILD_HOST=panel
tree_blob=$tree/arch/arm64/boot/dts/$BOARD.dtb
cp "$here/linux.config" .config
cp "$here/$BOARD.dts" arch/arm64/boot/dts/
scripts/config --set-str ARM64_BUILTIN_DTB_PATH "$tree_blob" --set-str ARM64_BUILTIN_DTB_ALT_PATH "$tree_blob" \
  --set-str EXTRA_FIRMWARE_DIR "$regulatory"
make olddefconfig > /dev/null
make -j"$(nproc)" scripts_dtc > /dev/null

# The kernel holds the device tree. The boot loader of the frame has only the one for Android.
cpp -nostdinc -I include -I scripts/dtc/include-prefixes -I arch/arm64/boot/dts/rockchip -undef -D__DTS__ \
  -x assembler-with-cpp "arch/arm64/boot/dts/$BOARD.dts" |
  scripts/dtc/dtc -q -I dts -O dtb -i arch/arm64/boot/dts/rockchip -o "$tree_blob" -
rm -f arch/arm64/kernel/builtin_dtb.o
make -j"$(nproc)" Image modules

python3 -I - "$tree_blob" arch/arm64/boot/Image <<'CHECK'
import sys

tree, image = (open(path, "rb").read() for path in sys.argv[1:])
if image.count(tree) != 2:
    sys.exit("The kernel does not hold the new device tree.")
# Without this property, Linux could write to the Android of the frame.
if b"never-write\0" not in tree:
    sys.exit("The device tree does not protect the internal storage.")
CHECK

cp arch/arm64/boot/Image "$output/"
cp "$tree_blob" "$output/panel.dtb"
rm -rf "$output/modules"
mkdir "$output/modules"
# panel.py loads the driver of the Wi-Fi chip that it finds. Nothing else is a module.
find . \( -path './drivers/net/wireless/realtek/rtw88/*' -o -name r8723bs.ko -o -name mac80211.ko -o -name libarc4.ko \) \
  -name '*.ko' -exec cp {} "$output/modules/" \;
"${CROSS_COMPILE}strip" --strip-debug "$output"/modules/*.ko
sha256sum "$output/Image"
