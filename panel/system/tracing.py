"""The programs of the panel in the Tracy profiler. Without the Tracy client, all functions do nothing.

Each system has the client (panel/tracy/build.sh), but the programs load it only when the setting "Tracy profiler" is on
(see `start`), because it opens a network port without a password. It records only while a profiler is connected."""
import concurrent.futures
import contextlib
import ctypes
import glob
import http.server
import os
import queue
import threading
import time

LIBRARY = os.environ.get("PANEL_TRACY", "")
SAMPLE = 2  # Seconds between two values of a plot. To read them has a cost too, which Tracy shows.
SEARCH = 10  # After this number of values, look again for files that tell the use of the graphics chip.
DRAWS = ("cage", "kiosk.py", "WebKit")  # The programs that can use the graphics chip.
# For each page. The browser is a different program, so its page tells when something begins and ends. Each kind has its
# own line in Tracy. The end is the second frame after the event, because then the picture has the change.
PAGE = """(() => {
  if (location.origin === 'null' || !window.webkit?.messageHandlers?.panel) return;
  const tell = (kind, name) => window.webkit.messageHandlers.panel.postMessage({ trace: { kind, name } });
  const open = new Set();
  const draw = (kind, name) => {
    if (open.has(kind)) return;
    open.add(kind); tell(kind, name);
    requestAnimationFrame(() => requestAnimationFrame(() => { open.delete(kind); tell(kind, ''); }));
  };
  addEventListener('pointerdown', () => draw('page: touch', 'touch to picture'), true);
  addEventListener('hashchange', () => draw('page: change', `open ${location.hash.slice(1) || 'dashboard'}`), true);
  document.addEventListener('readystatechange', () => tell('page: load', document.readyState === 'complete' ? '' : document.readyState));
  const Socket = window.WebSocket;
  if (Socket) window.WebSocket = class extends Socket {
    constructor(...all) { super(...all); this.addEventListener('message', () => draw('page: message', 'message to picture')); }
  };
  // A timer that comes late shows that a script or a layout kept the page busy.
  let last = performance.now();
  setInterval(() => {
    const now = performance.now(), late = Math.round(now - last - 50);
    if (late > 30) tell('page: busy', `busy ${late} ms`);
    last = now;
  }, 50);
})();"""


class Zone(ctypes.Structure):
    # The last one is only there with TRACY_ON_DEMAND (panel/tracy/build.sh).
    _fields_ = [("id", ctypes.c_uint32), ("active", ctypes.c_int32), ("connection", ctypes.c_uint64)]


def load(path):
    if not path or not os.path.exists(path):
        return None
    library = ctypes.CDLL(path)
    text, size = ctypes.c_char_p, ctypes.c_size_t
    library.___tracy_alloc_srcloc_name.argtypes = [ctypes.c_uint32, text, size, text, size, text, size, ctypes.c_uint32]
    library.___tracy_alloc_srcloc_name.restype = ctypes.c_uint64
    library.___tracy_emit_zone_begin_alloc.argtypes = [ctypes.c_uint64, ctypes.c_int32]
    library.___tracy_emit_zone_begin_alloc.restype = Zone
    library.___tracy_emit_zone_end.argtypes = [Zone]
    library.___tracy_emit_plot.argtypes = [text, ctypes.c_double]
    library.___tracy_emit_logString.argtypes = [ctypes.c_int8, ctypes.c_int32, ctypes.c_int32, size, text]
    library.___tracy_set_thread_name.argtypes = [text]
    library.___tracy_emit_frame_mark.argtypes = [text]
    return library


tracy = load(LIBRARY)
names = {}


def fixed(name):
    """Tracy keeps the address of the name of a plot or a thread, so the text must stay in memory."""
    return names.setdefault(name, ctypes.c_char_p(name.encode()))


def begin(name):
    text = name.encode()
    return tracy.___tracy_emit_zone_begin_alloc(tracy.___tracy_alloc_srcloc_name(0, b"panel", 5, text, len(text), text, len(text), 0), 1)


def end(place):
    # A method of a class cannot use this name, because Python changes a name with two underscores there.
    tracy.___tracy_emit_zone_end(place)


@contextlib.contextmanager
def measured(name):
    place = begin(name)
    try:
        yield
    finally:
        end(place)


def zone(name):
    """Show the time in a `with` block. The name must not have a password, a key or the name of a network."""
    return measured(name) if tracy else contextlib.nullcontext()


def plot(name, value):
    if tracy:
        tracy.___tracy_emit_plot(fixed(name), value)


def say(words):
    if tracy:
        data = words.encode()
        tracy.___tracy_emit_logString(2, 0, 0, len(data), data)


def thread(name):
    if tracy:
        tracy.___tracy_set_thread_name(fixed(name))


def frame():
    if tracy:
        tracy.___tracy_emit_frame_mark(None)


class Server(http.server.ThreadingHTTPServer):
    """Answer requests with the same few threads. Tracy never releases the memory of a thread that ended (about 65 kB), and
    the browser sends a request each 3 seconds, so one new thread for each request fills the memory in less than a day."""

    def __init__(self, *all, threads=8):
        super().__init__(*all)
        self.workers = concurrent.futures.ThreadPoolExecutor(threads)

    def process_request(self, request, client_address):
        self.workers.submit(self.process_request_thread, request, client_address)


class Page:
    """The events of the page, with one thread for each kind, because Tracy shows one line for each thread."""

    def __init__(self):
        self.kinds = {}

    def message(self, data):
        """Use a message of the page. Return False if it is about something else."""
        event = data.get("trace") if isinstance(data, dict) else None
        if not isinstance(event, dict):
            return False
        kind, name = event.get("kind"), event.get("name")
        if tracy and isinstance(kind, str) and isinstance(name, str) and (kind in self.kinds or len(self.kinds) < 8):
            if kind not in self.kinds:
                self.kinds[kind] = queue.SimpleQueue()
                threading.Thread(target=self.show, args=(kind, self.kinds[kind]), daemon=True).start()
            self.kinds[kind].put(name[:80])
        return True

    @staticmethod
    def show(kind, events):
        thread(kind)
        place = None
        while True:
            name = events.get()
            if kind == "page: busy":
                # The page tells this after the time, so it is only a mark. Its length is in the words.
                say(name)
                continue
            if place:
                end(place)
            place = begin(name) if name else None


def read(path):
    try:
        with open(path) as file:
            return file.read()
    except OSError:
        return ""


class Processes:
    """Read the load of the programs. To open a file in /proc needs time on this processor, so do not read the threads of
    the kernel again, and read only the few open files that belong to the graphics chip."""

    def __init__(self):
        self.kernel, self.files, self.count = set(), {}, 0

    def graphics(self, path):
        """Return the open files of a program that tell its use of the graphics chip."""
        if path not in self.files:
            self.files[path] = [info for info in glob.glob(path + "fdinfo/*") if "drm-client-id" in read(info)]
        return self.files[path]

    def read(self):
        """Return for each program the seconds of the processor, the memory in MB, and the seconds of the graphics chip."""
        found, tick, page = {}, os.sysconf("SC_CLK_TCK"), os.sysconf("SC_PAGE_SIZE")
        if self.count % SEARCH == 0:
            self.kernel, self.files = set(), {}
        self.count += 1
        for number in os.listdir("/proc"):
            if not number.isdigit() or number in self.kernel:
                continue
            path = "/proc/%s/" % number
            text = read(path + "stat")
            name, _, rest = text.partition("(")[2].rpartition(")")
            values = rest.split()
            if len(values) < 22:
                continue
            if values[21] == "0":  # A thread of the kernel has no memory.
                self.kernel.add(number)
                continue
            clients = {}
            for info in self.graphics(path) if name.startswith(DRAWS) else ():
                lines = dict(line.split(":", 1) for line in read(info).splitlines() if ":" in line)
                if "drm-client-id" in lines:
                    clients[lines["drm-client-id"]] = sum(int(value.split()[0]) for key, value in lines.items() if key.startswith("drm-engine-"))
            now = found.setdefault(name, [0, 0, 0])
            now[0] += (int(values[11]) + int(values[12])) / tick
            now[1] += int(values[21]) * page / 1e6
            now[2] += sum(clients.values()) / 1e9
        return found


def sample():
    """Show the load of each program and of the graphics chip. The page and the web interface are in WebKit programs."""
    thread("plots")
    clocks = [path for path in glob.glob("/sys/class/devfreq/*") if path.endswith("gpu")]
    heat = glob.glob("/sys/class/thermal/thermal_zone*/temp")
    processes = Processes().read
    before, then = processes(), time.monotonic()
    while True:
        time.sleep(SAMPLE)
        if not tracy.___tracy_connected():
            before = None
            continue
        if before is None:
            before, then = processes(), time.monotonic()
            continue
        with zone("read the load"):
            now, moment = processes(), time.monotonic()
        for name, (cpu, memory, gpu) in now.items():
            old = before.get(name, (cpu, 0, gpu))
            load, graphics = (100 * max(0, new - last) / (moment - then) for new, last in ((cpu, old[0]), (gpu, old[2])))
            if load or name in shown:
                shown.add(name)
                plot("processor %% %s" % name, load)
                plot("memory MB %s" % name, memory)
            if gpu:
                plot("graphics %% %s" % name, graphics)
        for path in clocks:
            plot("graphics clock MHz", int(read(path + "/cur_freq") or 0) / 1e6)
        for number, path in enumerate(heat):
            plot("temperature %d" % number, int(read(path) or 0) / 1000)
        before, then = now, moment


shown = set()


def start(name):
    """Call this once, in the main thread. The first program that does it with `name` "browser" also shows the load."""
    if tracy:
        thread(name)
        say("version " + read(os.path.join(os.path.dirname(os.path.abspath(__file__)), "version")).strip())
        if name == "browser":
            threading.Thread(target=sample, daemon=True).start()
