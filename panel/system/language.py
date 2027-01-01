"""The language of the panel. A person selects it in the first step of the setup, or later in the settings of the page.

languages/<code>.json has the texts of the setup page. panel.py keeps the code on the card, and kiosk.py gives it to the
web interface at each start, because the browser keeps nothing when the panel stops."""
import glob
import json
import os

FOLDER = os.path.join(os.path.dirname(os.path.abspath(__file__)), "languages")
# For each page of the browser. window.panelLanguage tells the web interface (assets/web/scripts/i18n.js) that the panel
# has its own language. An empty text means that nobody selected one, so the web interface finds it in the usual way.
SCRIPT = """(() => {
  window.panelLanguage = %s;
  try { if (window.panelLanguage) localStorage.setItem('locale', window.panelLanguage); } catch (_) {}
})();"""


def known():
    return sorted(os.path.basename(path)[:-5] for path in glob.glob(FOLDER + "/*.json"))


def current(settings):
    """Return the language in the settings, or an empty text."""
    return settings.get("language") if settings.get("language") in known() else ""


def text(code, key):
    """Return one text of the panel, in English if nobody selected a language."""
    with open(os.path.join(FOLDER, (code or "en") + ".json"), encoding="utf-8") as file:
        return json.load(file)[key]


def script(code):
    return SCRIPT % json.dumps(code)


def read_message(text):
    """Return the language in a message of the page, or None if the message is about something else."""
    data = json.loads(text)
    code = data.get("language") if isinstance(data, dict) and len(data) == 1 else None
    return code if code in known() else None
