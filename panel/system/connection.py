"""Find out if Aqualink Automate answers at an address, and if not, say why in words for a person."""
import http.client
import re
import socket
import ssl
import subprocess
import threading
import time
import urllib.error
import urllib.parse
import urllib.request

import authority
import pairing

WAIT = 4  # Seconds for one connection.
AGAIN = 2  # Seconds before the next question.
CHECKING = {"ok": False, "text": "The panel is trying to connect."}
TRUST = {10: "is out of date, or the clock of the panel is wrong", 9: "is not valid yet, or the clock of the panel is wrong",
         62: "is for a different name", 64: "is for a different address",
         18: "is self-signed, so the panel does not trust it", 19: "is from an authority that the panel does not know",
         20: "is from an authority that the panel does not know", 21: "is from an authority that the panel does not know"}


def name_servers():
    try:
        with open("/etc/resolv.conf") as file:
            return re.findall(r"^nameserver\s+(\S+)", file.read(), re.M)
    except OSError:
        return []


def place(host, port):
    """Return the numeric addresses of a name. An address with a mistake in the name server shows here."""
    try:
        found = sorted({item[4][0] for item in socket.getaddrinfo(host, port, type=socket.SOCK_STREAM)})
    except (OSError, UnicodeError):
        return host
    return host if host in found else "%s (%s)" % (host, ", ".join(found[:3]))


def reason(error, address):
    """Put an error of a connection into words."""
    parts = urllib.parse.urlsplit(address)
    secure, host = parts.scheme == "https", parts.hostname
    port = parts.port or (443 if secure else 80)
    cause = error.reason if isinstance(error, urllib.error.URLError) and isinstance(error.reason, Exception) else error
    if isinstance(cause, socket.gaierror):
        servers = name_servers()
        return "The name %s was not found. %s Use the IP address, or add the name to that name server." % (
            host, "The panel asked %s." % " and ".join(servers) if servers else "The network gave the panel no name server.")
    if isinstance(cause, ssl.SSLCertVerificationError):
        why = TRUST.get(cause.verify_code, "is not trusted: %s" % cause.verify_message)
        return "The server answers, but its certificate %s." % why
    if isinstance(cause, ssl.SSLError):
        return "The server answers on port %d, but not with https. Select http." % port
    where = place(host, port)
    if isinstance(cause, (http.client.BadStatusLine, ConnectionResetError)) and not secure:
        return "%s closed the connection on port %d. If the address starts with https on a computer, select https." % (where, port)
    if isinstance(cause, ConnectionRefusedError):
        return "%s is on the network, but nothing answers on port %d. Check the address and the port." % (where, port)
    if isinstance(cause, TimeoutError) or getattr(cause, "errno", None) in (110, 113):
        return "%s does not answer on port %d. Check that this is the correct address, and that the device is on." % (where, port)
    return "There is no connection to %s: %s" % (where, cause)


def unknown(error, address):
    """Return the certificate that a person can accept, if the panel does not know who signed it."""
    cause = getattr(error, "reason", None)
    if not isinstance(cause, ssl.SSLCertVerificationError) or cause.verify_code not in authority.UNKNOWN:
        return None
    try:
        return authority.offer(address)
    except (OSError, ValueError, subprocess.SubprocessError):
        return None


def look(address, pem=None):
    """Ask the health route, which needs no login. Return if it is correct, a text, and the address that answered. The last
    value is a certificate that a person can accept, if that is the only problem. pem is the one that they accepted."""
    target = urllib.parse.urljoin(address, "api/health")
    try:
        with urllib.request.urlopen(target, timeout=WAIT, context=authority.context(pem)) as answer:
            body, final = answer.read(4096), answer.geturl()
    except urllib.error.HTTPError as error:
        if error.code in (401, 403):  # A proxy with its own login.
            return True, "", address, None
        if error.code == 400 and address.startswith("http:"):
            return False, "The server does not accept http on this port. Select https.", address, None
        return False, "A server answers, but it is not Aqualink Automate, or it is still starting (status %d). Check the port." % error.code, address, None
    except (OSError, ValueError, http.client.HTTPException) as error:
        try:
            return False, reason(error, address), address, None if pem else unknown(error, address)
        except authority.Incomplete:
            return False, "The server answers, but it does not send the certificate of its authority. Give the server a file with the complete chain.", address, None
    if b"uptime_seconds" not in body:
        # A proxy can send the panel to its own login page.
        return True, "", address, None
    old, new = urllib.parse.urlsplit(address), urllib.parse.urlsplit(final)
    if new.hostname == old.hostname and pairing.origin(final) != pairing.origin(address):
        return True, "", urllib.parse.urlunsplit((new.scheme, new.netloc, old.path, old.query, "")), None
    return True, "", address, None


class Checker:
    """Look in the background, because a name server that does not answer can need a long time."""

    def __init__(self, found=look):
        self.look, self.address, self.result, self.time, self.busy = found, None, CHECKING, 0.0, False
        self.change = threading.Condition()

    def ask(self, address, pem=None, wait=3):
        """Return the last result for this address and accepted certificate. Wait a short time for the first one."""
        address = (address, pem)
        with self.change:
            if address != self.address:
                self.address, self.result, self.time, self.busy = address, CHECKING, 0.0, False
            if not self.busy and (not self.time or time.monotonic() - self.time > AGAIN):
                self.busy = True
                threading.Thread(target=self.work, args=(address,), daemon=True).start()
            self.change.wait_for(lambda: self.time or self.address != address, wait)
            return self.result if self.address == address else CHECKING

    def work(self, address):
        ok, text, final, offered = self.look(*address)
        with self.change:
            if address == self.address:
                self.result, self.time, self.busy = {"ok": ok, "text": text, "final": final, "offered": offered}, time.monotonic(), False
                self.change.notify_all()
