"""The light or dark colours of the panel. A person selects them in the web interface.

panel.py keeps the choice on the card, because the browser keeps nothing when the panel stops. kiosk.py gives it to the
setup page, and to the web interface at each start. A preference that the server keeps for a person has priority there."""
import json

KNOWN = ("light", "dark")
# For each page of the browser. The web interface shows its choice in the attribute data-theme, also in older versions.
SCRIPT = """(() => {
  window.panelTheme = %s;
  if (location.origin === 'http://127.0.0.1:9005') return;
  const root = document.documentElement;
  try {
    if (window.panelTheme && !localStorage.getItem('theme')) localStorage.setItem('theme', window.panelTheme);
    // The web interface sets this only after its scripts, and is dark until then.
    root.dataset.theme = localStorage.getItem('theme') || (matchMedia('(prefers-color-scheme: dark)').matches ? 'dark' : 'light');
  } catch (_) {}
  new MutationObserver(() => {
    const now = root.dataset.theme;
    if (!['light', 'dark'].includes(now) || now === window.panelTheme) return;
    window.panelTheme = now;
    window.webkit.messageHandlers.panel.postMessage({ theme: now });
  }).observe(root, { attributes: true, attributeFilter: ['data-theme'] });
})();"""


def current(settings):
    """Return the theme in the settings, or an empty text."""
    return settings.get("theme") if settings.get("theme") in KNOWN else ""


def script(name):
    return SCRIPT % json.dumps(name)


def read_message(text):
    """Return the theme in a message of the page, or None if the message is about something else."""
    data = json.loads(text)
    name = data.get("theme") if isinstance(data, dict) and len(data) == 1 else None
    return name if name in KNOWN else None
