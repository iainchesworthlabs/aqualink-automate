#!/usr/bin/env bash
# Collect what compare_builds.py needs from a Linux build tree into one directory.
#
# Usage: stage_build.sh <build directory> <vcpkg triplet> <output directory> <commit>
set -euo pipefail

build_dir="$1"
triplet="$2"
output_dir="$3"
commit="$4"

mkdir -p "$output_dir/lib"
cp "$build_dir/test/perfaqualink-automate" "$build_dir/src/aqualink-automate" "$output_dir/"
strip "$output_dir/perfaqualink-automate" "$output_dir/aqualink-automate"
# -a keeps the versioned symlinks, which the binaries load by SONAME.
cp -a "$build_dir/vcpkg_installed/$triplet/lib/"*.so* "$output_dir/lib/"
printf '%s\n' "$commit" > "$output_dir/commit.txt"
