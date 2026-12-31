#!/bin/bash
# Build the Tracy client for the processor of the panel. Only a test system gets it, because it opens a network port.
#
# Necessary Debian or Ubuntu packages: g++-aarch64-linux-gnu curl
# usage: build.sh <work folder> <library>
#
# The crate has the complete source code of the Tracy client, from https://github.com/wolfpld/tracy.
# Use the version of Tracy that the app uses (docs/profiling.md), so that one Tracy profiler opens both.
set -euo pipefail

CRATE=tracy-client-sys-0.30.1
SHA256=08f4b6d2481c5e266e9def4c10e1680dbdfdd69523ed555a83d6675953a2785e

[ $# -eq 2 ] || { sed -n '2,7s/^# \{0,1\}//p' "$0"; exit 2; }
work=$1 library=$2
mkdir -p "$work"
if [ ! -e "$work/$CRATE.crate" ]; then
  curl --fail --silent --show-error --retry 3 --output "$work/$CRATE.new" "https://static.crates.io/crates/tracy-client-sys/$CRATE.crate"
  mv "$work/$CRATE.new" "$work/$CRATE.crate"
fi
echo "$SHA256  $work/$CRATE.crate" | sha256sum --check --quiet
tar -xzf "$work/$CRATE.crate" -C "$work"
# No sampling and no system trace: the programs are in Python, and the kernel of the panel has no trace points.
"${CXX:-aarch64-linux-gnu-g++}" -std=c++17 -O2 -fPIC -shared -s -w -static-libstdc++ -static-libgcc \
  -DTRACY_ENABLE -DTRACY_NO_BROADCAST -DTRACY_NO_CALLSTACK -DTRACY_NO_SAMPLING -DTRACY_NO_SYSTEM_TRACING -DTRACY_NO_CRASH_HANDLER \
  "$work/$CRATE/tracy/TracyClient.cpp" -o "$library" -lpthread -ldl
