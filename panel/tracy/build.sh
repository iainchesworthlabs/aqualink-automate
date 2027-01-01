#!/bin/bash
# Build the Tracy client for the processor of the panel. The panel loads it only when its setting "Tracy profiler" is on.
#
# Necessary Debian or Ubuntu packages: g++-aarch64-linux-gnu curl
# usage: build.sh <work folder> <library>
#
# The crate has the complete source code of the Tracy client, from https://github.com/wolfpld/tracy.
# This crate has Tracy 0.15.0. Its protocol (83) is the same as in the 0.15.1 of the app, so one profiler reads both.
# Before you change a version, compare ProtocolVersion in common/TracyProtocol.hpp.
set -euo pipefail

CRATE=tracy-client-sys-0.31.0
SHA256=971f90be8b682a04fb4df866413f0d39bf9ea64876df726e076e8e1450821872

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
# ON_DEMAND: without it, the client keeps all data in memory until a profiler connects, and the panel has only 1 GB.
# NO_CODE_TRANSFER: without it, a profiler can ask for any file of the panel, for example the file with the Wi-Fi password.
"${CXX:-aarch64-linux-gnu-g++}" -std=c++17 -O2 -fPIC -shared -s -w -static-libstdc++ -static-libgcc \
  -DTRACY_ENABLE -DTRACY_ON_DEMAND -DTRACY_NO_CODE_TRANSFER -DTRACY_NO_BROADCAST -DTRACY_NO_CALLSTACK -DTRACY_NO_SAMPLING -DTRACY_NO_SYSTEM_TRACING -DTRACY_NO_CRASH_HANDLER \
  "$work/$CRATE/tracy/TracyClient.cpp" -o "$library" -lpthread -ldl
