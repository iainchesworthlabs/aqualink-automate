#!/bin/bash
# Make the root file system of the panel from Debian 13 packages.
#
# usage: make-root.sh <new folder> <Debian keyring>
#
# Run it as root. On a computer that is not arm64, qemu-user-static must run arm64 programs (binfmt_misc).
# Necessary packages: arch-test mmdebstrap qemu-user-static
set -euo pipefail

[ $# = 2 ] || { sed -n '2,7s/^# \{0,1\}//p' "$0"; exit 2; }
here=$(cd "$(dirname "$0")" && pwd)
root=$(realpath -m "$1")
keyring=$(realpath "$2")
[ ! -e "$root" ] || { echo "$root exists already." >&2; exit 1; }
packages=$(grep -v '^#' "$here/packages.txt" | xargs | tr ' ' ,)

mmdebstrap --architectures=arm64 --variant=essential --include="$packages" \
  --aptopt='APT::Install-Recommends "false"' trixie "$root" - <<SOURCES
deb [signed-by=$keyring] https://deb.debian.org/debian trixie main non-free-firmware
deb [signed-by=$keyring] https://deb.debian.org/debian trixie-updates main non-free-firmware
deb [signed-by=$keyring] https://deb.debian.org/debian-security trixie-security main non-free-firmware
SOURCES
