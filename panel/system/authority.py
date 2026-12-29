"""Trust the certificate authority of a home network, after a person compares its fingerprint.

The panel never skips a check. It adds one authority to those of Debian, and all other checks stay: the signature, the
dates, and the name in the certificate. The authority goes away when the address changes to a different server."""
import hashlib
import os
import re
import socket
import ssl
import subprocess
import urllib.parse

import pairing

BUNDLE = "/etc/ssl/certs/ca-certificates.crt"  # The browser reads it when it starts. It is in memory, not on the card.
MARK = "\n# The authority that a person accepted on this panel\n"
UNKNOWN = (18, 19, 20, 21)  # OpenSSL: self-signed, or signed by an authority that is not known.
LIMIT = 16384


class Incomplete(Exception):
    """The server sends its own certificate, but not the one of its authority."""


def context(pem=None):
    """Return the checks for a connection. They are the same as those of the browser, which does not use the strict rules
    for the form of a certificate: many authorities for home networks do not obey them."""
    checks = ssl.create_default_context()
    checks.verify_flags &= ~ssl.VERIFY_X509_STRICT
    if pem:
        checks.load_verify_locations(cadata=pem)
    return checks


def describe(pem):
    """Return what a person must see before the decision."""
    text = subprocess.run(["openssl", "x509", "-noout", "-subject", "-subject_hash", "-issuer_hash", "-enddate", "-dateopt", "iso_8601", "-ext", "basicConstraints",
                           "-nameopt", "sep_multiline,utf8,lname"], input=pem, capture_output=True, text=True, timeout=10).stdout
    names = dict(re.findall(r"^\s+(\w+)=(.+)$", text, re.M))
    until = re.search(r"notAfter=(\d{4}-\d\d-\d\d)", text)
    hashes = re.findall(r"^[0-9a-f]{8}$", text, re.M)
    number = hashlib.sha256(ssl.PEM_cert_to_DER_cert(pem)).hexdigest().upper()
    return {"name": (names.get("commonName") or names.get("organizationName") or "No name")[:100], "until": until[1] if until else "",
            "fingerprint": ":".join(number[i:i + 2] for i in range(0, 64, 2)), "authority": "CA:TRUE" in text, "own": len(hashes) == 2 and hashes[0] == hashes[1]}


def connect(address, checks, wait):
    parts = urllib.parse.urlsplit(address)
    plain = socket.create_connection((parts.hostname, parts.port or 443), wait)
    try:
        return checks.wrap_socket(plain, server_hostname=parts.hostname)
    except BaseException:
        plain.close()
        raise


def offer(address, wait=4):
    """Return the certificate that a person could trust for this server, or None. This reads only the certificates that the
    server sends, and sends no data. The last one is the authority that is nearest to the root."""
    reader = ssl.create_default_context()
    reader.check_hostname, reader.verify_mode = False, ssl.CERT_NONE
    with connect(address, reader, wait) as link:
        chain = link.get_unverified_chain()
    pem = ssl.DER_cert_to_PEM_cert(chain[-1])
    # Offer it only if it really is the cause. After it, a different check can still fail, for example the name.
    try:
        connect(address, context(pem), wait).close()
    except ssl.SSLCertVerificationError as error:
        if error.verify_code in UNKNOWN:
            return None
    found = describe(pem)
    # The browser does not accept a certificate as the start of the trust if a different authority signed it.
    if not found["authority"] and not found["own"]:
        raise Incomplete
    return dict(found, pem=pem)


def current(settings):
    """Return the accepted certificate for the address in the settings, or None."""
    saved = settings.get("authority")
    place = pairing.origin(settings.get("address"))
    if isinstance(saved, dict) and place and saved.get("origin") == place and isinstance(saved.get("pem"), str) and len(saved["pem"]) <= LIMIT:
        try:
            ssl.PEM_cert_to_DER_cert(saved["pem"])
            return saved["pem"]
        except ValueError:
            pass
    return None


def tell_browser(pem, path=BUNDLE):
    """Write the list of authorities for the browser. Return True if it changed."""
    with open(path) as file:
        before = file.read()
    after = before.split(MARK)[0] + (MARK + pem if pem else "")
    if after == before:
        return False
    with open(path + ".new", "w") as file:
        file.write(after)
    os.chmod(path + ".new", 0o644)
    os.replace(path + ".new", path)
    return True
