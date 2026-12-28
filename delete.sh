#!/bin/bash
# Deletes each branch in tips.txt from origin, only if it still points to the recorded commit.
set -u
git cat-file blob FETCH_HEAD:tips.txt | tr -d '\r' > /tmp/tips.txt
while mapfile -t -n 25 lines && ((${#lines[@]})); do
  leases=(); refs=()
  for l in "${lines[@]}"; do sha=${l%% *}; b=${l#* }; leases+=("--force-with-lease=refs/heads/$b:$sha"); refs+=(":refs/heads/$b"); done
  git push origin "${leases[@]}" "${refs[@]}" 2>&1 | grep -E 'deleted|reject|error|fatal'
done < /tmp/tips.txt
