"""The key that a panel gets when a person approves it in Aqualink Automate.

The browser keeps nothing when the panel stops, so panel.py keeps the key on the card, and kiosk.py gives it to the page
at each start. The page tells kiosk.py when the key changes."""
import json
import re
import urllib.parse

KEY = re.compile(r"aak_[0-9a-fA-F]{1,128}")
# For each page of the browser. The key goes only to the address that it belongs to. Without a key, a copy that the
# browser still has goes away, so that the card decides.
SCRIPT = """(() => {
  const saved = %s;
  try {
    if (saved.key && location.origin === saved.origin) localStorage.setItem('aqualink_panel_key', saved.key);
    else localStorage.removeItem('aqualink_panel_key');
  } catch (_) {}
})();"""


def origin(address):
    """Return the scheme, the host and the port in the form that a browser uses, or an empty text."""
    try:
        parts = urllib.parse.urlsplit(address)
        host, port = parts.hostname, parts.port
    except (TypeError, ValueError, AttributeError):
        return ""
    if parts.scheme not in ("http", "https") or not host:
        return ""
    host = "[%s]" % host if ":" in host else host
    usual = {"http": 80, "https": 443}[parts.scheme]
    return "%s://%s%s" % (parts.scheme, host, "" if port in (None, usual) else ":%d" % port)


def valid(key):
    return isinstance(key, str) and bool(KEY.fullmatch(key))


def opens_setup(text):
    """Say if the page asks for the setup page of the panel."""
    return json.loads(text) == {"setup": True}


def read_message(text):
    """Return the key in a message of the page, or None if the page has no key any more. Other messages are an error."""
    data = json.loads(text)
    if not isinstance(data, dict) or "pairing" not in data or not (data["pairing"] is None or valid(data["pairing"])):
        raise ValueError("this is not a pairing message")
    return data["pairing"]


def script(saved):
    return SCRIPT % json.dumps({"origin": saved.get("origin", ""), "key": saved.get("key")})


def change(settings, page, key):
    """Put the key into the settings, or remove it. Return False if the page is not the one in the settings.
    The second value says if the settings changed."""
    place = origin(page)
    if not place or place != origin(settings.get("address")):
        return False, False
    new = {"origin": place, "key": key} if key else None
    if settings.get("pairing") == new:
        return True, False
    settings.pop("pairing", None)
    if new:
        settings["pairing"] = new
    return True, True


def current(settings):
    """Return the key for the address in the settings."""
    saved = settings.get("pairing")
    good = isinstance(saved, dict) and valid(saved.get("key")) and saved.get("origin") == origin(settings.get("address"))
    return saved if good and saved["origin"] else {}


def set_address(settings, address):
    """Change the address. A key for another address goes away."""
    settings["address"] = address
    if not current(settings):
        settings.pop("pairing", None)
