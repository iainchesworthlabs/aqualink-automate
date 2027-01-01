#!/bin/bash
# Build the panel system. The output folder gets two files:
#   system.squashfs  the kernel, the browser and the web interface. An upgrade holds this file.
#   card.img         the complete SD card: the boot loader and system.squashfs
#
# usage: build.sh <work folder> <output folder> <version> <public key> [test]
#
# Run it as root on Debian or Ubuntu. Necessary packages: those of kernel/build.sh and
# system/make-root.sh, libc6-dev-arm64-cross, python3-dev, python3-setuptools,
# device-tree-compiler, python3-pil, squashfs-tools and swig. The work folder keeps the kernel and the Debian packages for the next build.
# The key file can hold more than one public key. The panel accepts an upgrade that has the signature of one of them.
# "test" makes a system that accepts signed test scripts. Never release it. See README.md.
set -euo pipefail

KEYRING=debian-archive-keyring_2025.1_all.deb
KEYRING_SHA256=9ea7778e443144ca490668737a8ab22dd3e748bb99e805e22ec055abeb3c7fac

[ $# -ge 4 ] || { sed -n '2,13s/^# \{0,1\}//p' "$0"; exit 2; }
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$1" "$2"
work=$(cd "$1" && pwd)
output=$(cd "$2" && pwd)
version=$3 key=$(realpath "$4") kind=${5:-}

if [ ! -d "$work/root" ]; then
  curl --fail --silent --show-error --retry 3 --output "$work/$KEYRING" \
    "https://deb.debian.org/debian/pool/main/d/debian-archive-keyring/$KEYRING"
  echo "$KEYRING_SHA256  $work/$KEYRING" | sha256sum --check --quiet
  dpkg-deb --extract "$work/$KEYRING" "$work/keyring"
  rm -rf "$work/root.new"
  "$here/system/make-root.sh" "$work/root.new" "$work/keyring/usr/share/keyrings/debian-archive-keyring.gpg"
  # The rules for the radio channels go into the kernel, because it needs them before the system starts.
  mkdir -p "$work/regulatory"
  cp "$work/root.new/usr/lib/firmware/regulatory.db-upstream" "$work/regulatory/regulatory.db"
  cp "$work/root.new/usr/lib/firmware/regulatory.db.p7s-upstream" "$work/regulatory/regulatory.db.p7s"
  mv "$work/root.new" "$work/root"
fi

"$here/kernel/build.sh" "$work/kernel" "$work/kernel/output" "$work/regulatory"

for program in kexec-load touch-firmware show-picture; do
  aarch64-linux-gnu-gcc -D_GNU_SOURCE -Os -Wall -Wextra -Werror -static -s "$here/initramfs/$program.c" -o "$work/$program"
done

"$here/system/finish-root.sh" "$work/root" "$here/../assets/web" "$work/kernel/output/modules" "$version" "$key" "$kind"
"$here/tracy/build.sh" "$work/tracy" "$work/root/opt/panel/libpaneltracy.so"
install -D -m 644 "$work"/tracy/tracy-client-sys-*/tracy/LICENSE "$work/root/usr/share/doc/tracy/copyright"
mkdir -p "$work/root/boot" "$work/pictures"
python3 -I "$here/image/make-start-picture.py" "$here/../assets/web" "$version" "$work/pictures"
cp "$work/pictures/version.png" "$work/root/opt/panel/start.png"
cp "$work/kernel/output/Image" "$work/root/boot/"
python3 -I "$here/initramfs/make-initramfs.py" "$work/root/usr/bin/busybox" "$here/initramfs/init" "$here/initramfs/udhcpc.sh" \
  "$work/kexec-load" "$work/touch-firmware" "$work/show-picture" "$work/pictures" "$work/root/boot/initramfs.gz"

# Each version of each package, for the release notes and for the source code of the packages.
chroot "$work/root" dpkg-query --show --showformat '${Package} ${Version} ${source:Package} ${source:Version}\n' > "$output/packages.txt"
rm -f "$output/system.squashfs"
mksquashfs "$work/root" "$output/system.squashfs" -comp zstd -Xcompression-level 15 -b 128K -noappend -quiet -no-progress \
  -mkfs-time 0 -all-time 0 -wildcards -e 'proc/*' 'sys/*' 'dev/*' 'run/*' 'tmp/*' 'usr/lib/python3*/**/__pycache__'

# The card starts with its own copy of the kernel, which then starts the kernel of the selected system.
"$here/boot/build.sh" "$work/boot" "$work/boot/output"
gzip -9 --no-name --stdout "$work/kernel/output/Image" > "$work/boot/output/Image.gz"
cp "$work/root/boot/initramfs.gz" "$work/kernel/output/panel.dtb" "$here/boot/start.its" "$work/boot/output/"
(cd "$work/boot/output" && SOURCE_DATE_EPOCH=0 ./mkimage -f start.its start.fit > /dev/null)
python3 -B "$here/image/make-card.py" "$work/boot/output" "$work/boot/output/start.fit" "$output/system.squashfs" "$output/card.img"
sha256sum "$output/system.squashfs" "$output/card.img"
