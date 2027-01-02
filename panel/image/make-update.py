#!/usr/bin/env python3
"""Make a signed update file for the panel.

usage: python -I make-update.py <private key .pem> <output> [version=<version>] [board=<name>] system=<image> | run=<script> [...]
"""
import hashlib
import json
import struct
import subprocess
import sys
import tempfile


def main(key, output, parts):
    listed, data, about = [], [], {}
    for part in parts:
        name, path = part.split("=", 1)
        if name in ("version", "board"):  # The signature covers these too.
            about[name] = path
            continue
        with open(path, "rb") as file:
            data.append(file.read())
        listed.append({"name": name, "size": len(data[-1]), "sha256": hashlib.sha256(data[-1]).hexdigest(),
                       "timeout": 1200})
    text = json.dumps(dict(about, parts=listed)).encode()
    with tempfile.NamedTemporaryFile() as file:
        file.write(text)
        file.flush()
        signature = subprocess.run(["openssl", "pkeyutl", "-sign", "-inkey", key, "-rawin", "-in", file.name],
                                   capture_output=True, check=True).stdout
    with open(output, "wb") as file:
        file.write(b"AQPANEL1" + struct.pack("<I", len(text)) + text + signature + b"".join(data))


if __name__ == "__main__":
    if len(sys.argv) < 4:
        sys.exit(__doc__)
    main(sys.argv[1], sys.argv[2], sys.argv[3:])
