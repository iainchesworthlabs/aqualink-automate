#!/usr/bin/python3
"""Show one web page on the full screen."""
import glob
import json
import os
import subprocess
import threading
import time
import urllib.error
import urllib.request

import gi

gi.require_version("Gdk", "4.0")
gi.require_version("Gtk", "4.0")
gi.require_version("WebKit", "6.0")
from gi.repository import Gdk, GLib, Gtk  # noqa: E402

import language  # noqa: E402
import pairing  # noqa: E402
import theme  # noqa: E402
import tracing  # noqa: E402

# Blur, shadows and transitions need much time on this small graphics chip.
STYLE = """* { backdrop-filter: none !important; -webkit-backdrop-filter: none !important; box-shadow: none !important;
transition: none !important; }
.panel-waking :is(input, select, textarea) { pointer-events: none !important; }"""
SETUP = "http://127.0.0.1:9005/"
# The first screen comes from the guided first start, until somebody changes it in the settings of the page.
FIRST = """try { if (localStorage.getItem('startWithSimpleScreen') === null) localStorage.setItem('startWithSimpleScreen', '%s'); } catch (_) {}"""
# The touch that makes a dark screen bright can scroll, but it must not press anything.
SCRIPT = """
(() => {
  // 'armed': the touch comes next. 'touch': it came. A later touch ends this. The page can be busy, so do not use a time.
  // A tap also gives a mouse event and then the click, which can come after the next touch. So the mouse event decides.
  let waking = '', drop = false;
  const set = (value) => {
    waking = value;
    document.documentElement.classList.toggle('panel-waking', value !== '');
  };
  window.addEventListener('pointerdown', (event) => {
    if (event.pointerType !== 'touch') drop = waking !== '';
    else if (waking) set(waking === 'armed' ? 'touch' : '');
  }, true);
  const stop = (event) => { if (waking || drop) { event.preventDefault(); event.stopImmediatePropagation(); } };
  ['click', 'dblclick', 'input', 'change'].forEach((name) => window.addEventListener(name, stop, true));
  window.panelWake = () => set('armed');
})();
"""
START = time.monotonic()


def note(text):
    print("kiosk %.1f s: %s" % (time.monotonic() - START, text), flush=True)
    tracing.say(text)


def ask(what, data=None, wait=6):
    """Ask the service for the settings. With data, change something."""
    body = None if data is None else json.dumps(data).encode()
    with urllib.request.urlopen(urllib.request.Request(SETUP + what, body, {"X-Panel": "1"}), timeout=wait) as answer:
        return json.load(answer)


def start_page():
    """Return the page to open, if it starts with Quick Controls, the language, the theme, and the key of the panel. The page is the one in the settings, or the setup page
    if that one does not answer. The service for the settings starts at the same time."""
    for _ in range(20):
        try:
            now, saved = ask("state"), ask("pairing")
            if now["new"]:
                return SETUP + "#menu", True, now["language"], now["theme"], saved  # The guided first start is not finished.
            return now["page"] if now["answers"] else SETUP, now["start"] == "simple", now["language"], now["theme"], saved
        except (OSError, ValueError, KeyError):
            time.sleep(0.5)
    return SETUP, True, "", "", {}


class Choice:
    """Give each page the language or the theme of the panel, and keep the one that a person selects in a page."""

    def __init__(self, name, script, add, remove):
        self.name, self.make, self.add, self.remove, self.script, self.order = name, script, add, remove, None, threading.Lock()
        self.value = ""

    def use(self, value):
        self.value = value
        if self.script:
            self.remove(self.script)
        self.script = self.add(self.make(value))

    def select(self, value, page):
        # The next page needs it at once.
        self.use(value)
        if page.startswith(SETUP):
            return  # The setup page has saved it already. A second time here could come after a newer selection.

        def work():
            with self.order:
                try:
                    ask(self.name, {self.name: value}, 30)
                except (OSError, ValueError) as error:
                    note("the %s was not saved: %s" % (self.name, error))

        threading.Thread(target=work, daemon=True).start()


class Pairing:
    """Give the page the key of the panel, and tell panel.py when the page changes it."""

    def __init__(self, view, add, remove, open_setup, choices):
        self.view, self.add, self.remove, self.open_setup, self.choices = view, add, remove, open_setup, choices
        self.saved, self.script, self.order = {}, None, threading.Lock()
        self.waiting, self.page = None, tracing.Page()

    def use(self, saved):
        if self.script:
            self.remove(self.script)
        self.saved, self.script = saved, self.add(pairing.script(saved))

    def message(self, _, value):
        try:
            text = value.to_json(0)
            if tracing.tracy and self.page.message(json.loads(text)):
                return
            if pairing.opens_setup(text):
                self.open_setup()
                return
            for read, choice in self.choices:
                selected = read(text)
                if selected:
                    choice.select(selected, self.view.get_uri() or "")
                    return
            key = pairing.read_message(text)
        except (ValueError, TypeError):
            note("a message of the page is not correct")
            return
        page = self.view.get_uri() or ""
        before = self.saved
        # Use the key at once, because the page can load again before the card has it.
        self.use({"origin": pairing.origin(page), "key": key} if key else {})
        self.keep(page, key, before)

    def loaded(self):
        """Keep the key again. The card can be without it when a person changed the address and then changed it back."""
        page = self.view.get_uri() or ""
        if self.saved and self.saved["origin"] == pairing.origin(page):
            self.keep(page, self.saved["key"], self.saved)

    def keep(self, page, key, before):
        self.waiting = request = object()

        def work():
            with self.order:
                # A newer message replaces this one.
                if self.waiting is not request:
                    return
                try:
                    ask("pairing", {"page": page, "key": key}, 30)
                except urllib.error.HTTPError as error:
                    note("the key was not saved: %d" % error.code)
                    if error.code == 403:
                        GLib.idle_add(self.refused, request, before)
                except (OSError, ValueError) as error:
                    note("the key was not saved: %s" % error)

        threading.Thread(target=work, daemon=True).start()

    def refused(self, request, before):
        if self.waiting is request:
            self.use(before)
        return False


class Backlight:
    """Make the screen dark when nobody touches it. The first touch makes it bright again and can scroll, but does not press."""
    DARK = 4  # Percent.

    def __init__(self, hold, wake):
        self.hold, self.wake = hold, wake
        found = glob.glob("/sys/class/backlight/*/brightness")
        self.path = found[0] if found else None
        self.dark, self.touched = False, time.monotonic()
        self.wanted, self.shown, self.rotation = {"brightness": 80, "minutes": 10}, None, 0
        threading.Thread(target=self.follow, daemon=True).start()
        GLib.timeout_add_seconds(1, self.check)

    def follow(self):
        while True:
            try:
                self.wanted = ask("screen")
            except (OSError, ValueError, KeyError):
                pass
            try:
                self.turn(self.wanted.get("rotation", 0))
            except (OSError, subprocess.SubprocessError) as error:
                note("rotation: %s" % error)
            time.sleep(3)

    def turn(self, degrees):
        """Turn the picture. The start of cage is always horizontal."""
        if degrees == self.rotation:
            return
        names = subprocess.run(["wlr-randr"], capture_output=True, text=True, timeout=10, check=True).stdout
        output = next((line.split()[0] for line in names.splitlines() if line and not line.startswith(" ")), None)
        if not output:
            return
        subprocess.run(["wlr-randr", "--output", output, "--transform", str(degrees) if degrees else "normal"], timeout=10, check=True)
        self.rotation = degrees
        note("picture turned to %d degrees" % degrees)

    def check(self):
        minutes = self.wanted["minutes"]
        self.dark = bool(minutes) and time.monotonic() - self.touched > minutes * 60
        level = self.DARK if self.dark else self.wanted["brightness"]
        if self.path and level != self.shown:
            try:
                with open(os.path.dirname(self.path) + "/max_brightness") as file:
                    highest = int(file.read())
                with open(self.path, "w") as file:
                    file.write(str(max(1, highest * level // 100)))
                note("screen at %d%%" % level)
            except (OSError, ValueError) as error:
                note("screen: %s" % error)
            self.shown = level
        return True

    def event(self, controller, _):
        # The event argument is empty in Python, so ask the controller.
        event = controller.get_current_event()
        if not event:
            return False
        kind = event.get_event_type()
        begins = kind in (Gdk.EventType.TOUCH_BEGIN, Gdk.EventType.BUTTON_PRESS, Gdk.EventType.KEY_PRESS)
        ends = kind in (Gdk.EventType.TOUCH_END, Gdk.EventType.TOUCH_CANCEL, Gdk.EventType.BUTTON_RELEASE, Gdk.EventType.KEY_RELEASE)
        if not begins and not ends and kind != Gdk.EventType.TOUCH_UPDATE:
            return False
        self.touched = time.monotonic()
        with tracing.zone("touch %s" % kind.value_nick):
            self.use(kind, begins, event)
        return False

    def use(self, kind, begins, event):
        if begins and self.dark:
            self.wake()
            self.check()
        self.hold.event(kind, begins, event)


class Hold:
    """Hold the top left corner to open the setup page. A bar shows the time that is left.
    This is not in the page, so it operates also when the page is stuck. The longest time of Gtk.GestureLongPress is 1 second."""
    TIME = 2.0
    SHOWN = 0.4  # A usual tap is shorter, so it does not show the bar.

    def __init__(self, open_setup, text):
        self.open_setup, self.text, self.start, self.timer = open_setup, text, 0, 0
        self.label, self.bar = Gtk.Label(), Gtk.ProgressBar()
        self.box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=24, halign=Gtk.Align.CENTER, valign=Gtk.Align.START,
                           margin_top=40, visible=False, can_target=False)
        self.box.add_css_class("hold")
        self.box.append(self.label)
        self.box.append(self.bar)

    def event(self, kind, begins, event):
        found, x, y = event.get_position()
        inside = found and x < 300 and y < 200
        if begins and inside:
            # GTK can give two events for the start of one touch.
            if not self.timer:
                self.start = time.monotonic()
                self.timer = GLib.timeout_add(50, self.step)
        elif self.timer and not (kind == Gdk.EventType.TOUCH_UPDATE and inside):
            GLib.source_remove(self.timer)
            self.end()

    def step(self):
        part = (time.monotonic() - self.start) / self.TIME
        if part >= 1:
            self.end()
            self.open_setup()
            return False
        if part * self.TIME >= self.SHOWN:
            if not self.box.get_visible():
                self.label.set_text(self.text())
                self.box.set_visible(True)
            self.bar.set_fraction(part)
        return True

    def end(self):
        self.timer = 0
        self.box.set_visible(False)


def draw_zones(window):
    """Show in Tracy how long GTK draws a picture. The page itself is drawn before, in the programs of WebKit."""
    clock, place = window.get_frame_clock(), []
    clock.connect("before-paint", lambda _: place.append(tracing.begin("draw")))

    def done(_):
        while place:
            tracing.end(place.pop())
        tracing.frame()

    clock.connect("after-paint", done)


def activate(app):
    """Show the logo at once, because WebKit needs some seconds to start."""
    logo = Gtk.Picture.new_for_filename("/opt/panel/start.png")
    logo.set_content_fit(Gtk.ContentFit.SCALE_DOWN)
    logo.add_css_class("start")
    colours = Gtk.CssProvider()
    colours.load_from_string(""".start { background: #0f172a; }
.hold { background: #0f172a; color: #ffffff; border: 3px solid #49c0c6; border-radius: 28px; padding: 34px 48px; font-size: 36px; font-weight: 600; }
.hold trough, .hold progress { min-height: 18px; border-radius: 9px; border: 0; background: #334155; }
.hold trough { min-width: 760px; }
.hold progress { background: #49c0c6; }""")
    Gtk.StyleContext.add_provider_for_display(Gdk.Display.get_default(), colours, Gtk.STYLE_PROVIDER_PRIORITY_APPLICATION)

    layers = Gtk.Overlay()
    layers.add_overlay(logo)
    window = Gtk.ApplicationWindow(application=app, title="Aqualink")
    window.set_child(layers)
    # cage gives the whole screen to the window. A request for the full screen makes cage 0.2.1 stop.
    window.set_decorated(False)
    window.set_cursor(Gdk.Cursor.new_from_name("none"))
    window.present()
    note("logo")
    GLib.timeout_add(300, open_browser, window, layers, logo)


def open_browser(window, layers, logo):
    with tracing.zone("load WebKit"):
        from gi.repository import WebKit

    # A finger is less steady than a mouse. With the normal values, a tap that moves 8 pixels is a scroll, and a tap
    # of half a second is a long press, so WebKit does not make a click.
    values = Gtk.Settings.get_default()
    values.set_property("gtk-dnd-drag-threshold", 32)
    values.set_property("gtk-long-press-time", 5000)
    settings = WebKit.Settings(enable_write_console_messages_to_stdout=True, enable_developer_extras=False,
                               hardware_acceleration_policy=WebKit.HardwareAccelerationPolicy.ALWAYS)
    # PANEL_FEATURES names WebKit features to turn on, for example "PropagateDamagingInformation".
    wanted = os.environ.get("PANEL_FEATURES", "").split(",")
    features = WebKit.Settings.get_all_features()
    for number in range(features.get_length()):
        feature = features.get(number)
        if feature.get_identifier() in wanted:
            settings.set_feature_enabled(feature, True)
            note("feature %s is on (%s before)" % (feature.get_identifier(), feature.get_default_value()))
    content = WebKit.UserContentManager()
    content.add_style_sheet(WebKit.UserStyleSheet.new(STYLE, WebKit.UserContentInjectedFrames.ALL_FRAMES,
                                                      WebKit.UserStyleLevel.USER, None, None))

    def add(text):
        script = WebKit.UserScript.new(text, WebKit.UserContentInjectedFrames.TOP_FRAME, WebKit.UserScriptInjectionTime.START, None, None)
        content.add_script(script)
        return script

    add(SCRIPT)
    if tracing.tracy:
        add(tracing.PAGE)
        draw_zones(window)
    # The page is for a desk. On a wall, with a finger, it must be larger.
    # The page needs about 350 MB. WebKit starts to give memory back at a third of its limit, and the limit is the memory
    # of the panel (945 MB), so without this it drops prepared pages and program code all the time.
    limit = WebKit.MemoryPressureSettings.new()
    limit.set_memory_limit(int(os.environ.get("PANEL_MEMORY", "2000")))
    context = WebKit.WebContext(memory_pressure_settings=limit)
    view = WebKit.WebView(web_context=context, settings=settings, user_content_manager=content, zoom_level=float(os.environ.get("PANEL_ZOOM", "1.5")))
    view.connect("context-menu", lambda *_: True)

    def open_setup():
        view.load_uri(SETUP + "#menu")

    languages = Choice("language", language.script, add, content.remove_script)
    themes = Choice("theme", theme.script, add, content.remove_script)
    keys = Pairing(view, add, content.remove_script, open_setup, [(language.read_message, languages), (theme.read_message, themes)])
    content.connect("script-message-received::panel", keys.message)
    content.register_script_message_handler("panel", None)

    def loaded(_, event):
        note("load %s" % event.value_nick)
        if event == WebKit.LoadEvent.FINISHED:
            logo.set_visible(False)
            keys.loaded()

    view.connect("load-changed", loaded)

    def failed(_, event, uri, error):
        note("failed %s: %s" % (uri, error.message))
        if error.matches(WebKit.NetworkError.quark(), WebKit.NetworkError.CANCELLED) or uri.startswith(SETUP):
            return False
        # The setup page says what is wrong, and opens the dashboard when it answers.
        GLib.idle_add(view.load_uri, SETUP)
        return True

    view.connect("load-failed", failed)

    def ended(_, reason):
        note("the page process ended: %s" % reason.value_nick)
        view.reload()

    view.connect("web-process-terminated", ended)

    # A page that does not answer for 20 seconds starts again by itself.
    waiting = [0]

    def stop_page():
        waiting[0] = 0
        note("the page does not answer, so it starts again")
        view.terminate_web_process()
        return False

    def answers(*_):
        if view.get_is_web_process_responsive():
            if waiting[0]:
                GLib.source_remove(waiting[0])
                waiting[0] = 0
        elif not waiting[0]:
            waiting[0] = GLib.timeout_add_seconds(20, stop_page)

    view.connect("notify::is-web-process-responsive", answers)
    layers.set_child(view)

    def wake():
        view.evaluate_javascript("window.panelWake && panelWake()", -1, None, None, None, None)

    hold = Hold(open_setup, lambda: language.text(languages.value, "hold.text"))
    layers.add_overlay(hold.box)
    backlight = Backlight(hold, wake)
    touches = Gtk.EventControllerLegacy(propagation_phase=Gtk.PropagationPhase.CAPTURE)
    touches.connect("event", backlight.event)
    window.add_controller(touches)
    note("WebKit %d.%d.%d, renderer %s" % (WebKit.get_major_version(), WebKit.get_minor_version(),
                                           WebKit.get_micro_version(), type(window.get_renderer()).__name__))

    # /opt/panel/start stops the browser if this file gets old. The answer of the display server is part of the check.
    def alive():
        window.get_display().sync()
        with open(os.environ.get("XDG_RUNTIME_DIR", "/tmp") + "/alive", "w") as file:
            file.write("ok")
        return True

    alive()
    GLib.timeout_add_seconds(5, alive)

    def load(address, simple, code, colours, saved):
        languages.use(code)
        themes.use(colours)
        keys.use(saved)
        add(FIRST % ("true" if simple else "false"))
        view.load_uri(os.environ.get("PANEL_PAGE") or address)

    # start_page() can wait for the settings service, so it must not stop the window.
    threading.Thread(target=lambda: GLib.idle_add(load, *start_page()), daemon=True).start()
    return False


tracing.start("browser")
application = Gtk.Application(application_id="com.iainchesworthlabs.aqualink.panel")
application.connect("activate", activate)
application.run([])
