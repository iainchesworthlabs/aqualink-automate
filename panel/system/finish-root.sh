#!/bin/bash
# Add the panel to a root file system from make-root.sh, and remove what a panel does not need.
#
# usage: finish-root.sh <root folder> <web interface folder> <folder with kernel modules> <version> <public key> [test]
#
# With "test", the system accepts signed test scripts and shows its logs on the home network. Never release it.
# You can run this again after a change of the panel files.
set -euo pipefail

[ $# -ge 5 ] || { sed -n '2,7s/^# \{0,1\}//p' "$0"; exit 2; }
here=$(cd "$(dirname "$0")" && pwd)
root=$1 web=$2 modules=$3 version=$4 key=$5 kind=${6:-}
panel=$root/opt/panel

rm -rf "$panel"
mkdir -p "$panel/web" "$panel/languages" "$root/mnt/log"
for program in start restart demo-server.py kiosk.py calibrate.py touchmap.py fingers.py update.py panel.py pairing.py reporting.py connection.py authority.py language.py theme.py tracing.py slots.py upgrade.py dhcp.sh; do
  install -m 755 "$here/$program" "$panel/$program"
done
install -m 644 "$here/panel.html" "$panel/"
install -m 644 "$here"/languages/*.json "$panel/languages/"
install -m 644 "$key" "$panel/update.pub"
cp -r "$modules" "$panel/modules"
echo "$version" > "$panel/version"
if [ "$kind" = test ]; then
  touch "$panel/test"
  install -m 755 "$here/logpage.py" "$panel/"
fi

# The example data runs before all other scripts of the page, in place of the server.
cp -r "$web/." "$panel/web/"
# The version for the About page. A source folder without Git has no commit.
source_git() { git -c safe.directory='*' -C "$here" log -1 --format="$1" 2>/dev/null || true; }
sed "s|^(()=>{const BUILD={[^}]*}|(()=>{const BUILD={version:'$version',commit:'$(source_git %H)',date:'$(source_git %ci)'}|" \
  "$here/demo.js" > "$panel/web/demo.js"
grep -qF "version:'$version'" "$panel/web/demo.js" || { echo "demo.js has changed. Correct $0." >&2; exit 1; }
first='<script src="scripts/base-path.js"></script>'
[ "$(grep -cF "$first" "$panel/web/index.html")" = 1 ] || { echo "index.html has changed. Correct $0." >&2; exit 1; }
sed -i "s|$first|<script src=\"demo.js\"></script>$first|" "$panel/web/index.html"

# The user of the browser. It has no password, and there is no login on the panel.
if ! grep -q '^panel:' "$root/etc/passwd"; then
  echo 'panel:x:1000:1000::/home/panel:/bin/sh' >> "$root/etc/passwd"
  echo 'panel:!:20000::::::' >> "$root/etc/shadow"
  echo 'panel:x:1000:' >> "$root/etc/group"
  for group in video input render; do
    sed -i "s/^\($group:x:[0-9]*:\)$/\1panel/" "$root/etc/group"
    grep -q "^$group:.*panel" "$root/etc/group" || { echo "There is no group $group." >&2; exit 1; }
  done
fi
rm -f "$root/etc/resolv.conf"
: > "$root/etc/resolv.conf"
: > "$root/etc/machine-id"
ln -sf /usr/share/zoneinfo/Etc/UTC "$root/etc/localtime"

# Each mouse pointer is one transparent pixel, or an arrow stays in the middle of the screen before the first touch.
mkdir -p "$root/usr/share/icons/default/cursors"
python3 -I - "$root/usr/share/icons/default/cursors" "$root/usr/share/icons/Adwaita/cursors" <<'POINTER'
import os
import struct
import sys

IMAGE, SIZE, START = 0xFFFD0002, 24, 28
header = b"Xcur" + struct.pack("<3I", 16, 0x10000, 1) + struct.pack("<3I", IMAGE, SIZE, START)
picture = struct.pack("<9I", 36, IMAGE, SIZE, 1, 1, 1, 0, 0, 0) + struct.pack("<I", 0)
for folder in sys.argv[1:]:
    for name in {"left_ptr", "default", *os.listdir(folder)}:
        path = os.path.join(folder, name)
        if not os.path.islink(path):
            with open(path, "wb") as file:
                file.write(header + picture)
POINTER

# Keep the licence of each package, and only the firmware of the Wi-Fi chips that these frames can have.
find "$root/usr/share/doc" -mindepth 1 ! -type d ! -name copyright -delete
find "$root/usr/share/doc" -mindepth 1 -type d -empty -delete
rm -rf "$root"/usr/share/{man,locale,info,lintian} "$root"/var/cache/* "$root"/var/lib/apt/lists/* "$root"/var/log/* "$root"/boot
find "$root/usr/lib/firmware" -type f,l ! -path '*/rtw88/rtw8703b*' ! -path '*/rtw88/rtw8723d*' ! -path '*/rtw88/rtw8821c*' \
  ! -path '*/rtw88/rtw8822[bc]*' ! -path '*/rtlwifi/rtl8723bs*' -delete
find "$root/usr/lib/firmware" -mindepth 1 -type d -empty -delete
