#!/usr/bin/env bash
# Prints how many compile jobs the memory of this Linux machine allows.
#
# Ninja uses nproc+2 jobs and does not look at the memory. A compiler process needs
# approximately 1.1 GiB, and the largest files need more, so a CI runner with little memory
# for its CPUs stops during the build. This allows 1.7 GiB for each job, up to 6 jobs:
# 4 jobs on a machine with 8 GB, and 6 with 12 GB or more.
# See "Build parallelism on the shared Linux fleet" in docs/ci-cd.md.
set -euo pipefail

meminfo="${1:-/proc/meminfo}"
mem_kib="$(awk '/^MemTotal:/ { print $2 }' "$meminfo")"
jobs=$(( mem_kib / 1782579 ))
(( jobs < 1 )) && jobs=1
(( jobs > 6 )) && jobs=6
echo "$jobs"
