"""Record a "Dual Equipment" panel of the training emulator Pwrcntr.exe. ONLY for the emulator.
Never run this on a port that leads to a real pool controller.

It answers as an iAqualink (0x33 and 0xA3), a Serial Adapter (0x48) and a OneTouch (0x41), and
writes all bytes to a .cap file that aqualink-automate can replay.

Usage: python record_dual_panel.py <virtual COM port> <output folder> [group ...]
Groups: serial direct heaters cooldown (default: all, in this order)
"""
import os, sys, time

# IDs of the Serial Adapter protocol
PUMP, SPA, POOLHT, SPAHT, POOLTMP, SPATMP = 0x0C, 0x0E, 0x11, 0x13, 0x08, 0x0B
NAMES = {PUMP: 'PUMP', SPA: 'SPA', POOLHT: 'POOLHT', SPAHT: 'SPAHT', POOLTMP: 'POOLTMP', SPATMP: 'SPATMP'}
KEY_BACK, KEY_SELECT, KEY_DOWN, KEY_UP = 0x02, 0x04, 0x05, 0x06
T0 = time.time()


def frame(payload):
    body = bytes([0]) + bytes(payload)
    chk = (0x12 + sum(body)) & 0xFF
    return b'\x10\x02' + (body + bytes([chk])).replace(b'\x10', b'\x10\x00') + b'\x10\x03'


class Bus:
    def __init__(self, port, folder):
        self.port, self.buf = port, bytearray()
        self.cap = open(os.path.join(folder, 'dual.cap'), 'w')
        self.out = open(os.path.join(folder, 'dual.log'), 'w')
        self.cap.write('# Training emulator, RS-2/10 Dual\n')
        self.last70, self.t70 = None, 0.0
        self.request = 0          # second byte of the next 0x53 answer
        self.direct = None        # payload for the next 0x73 answer
        self.serial = []          # waiting (type, id) for the Serial Adapter
        self.serial_answer = {}   # id -> last 0x13 payload
        self.lights = None
        self.keys = []
        self.rows, self.page, self.highlight = {}, {}, None
        self.contacted = set()

    def log(self, *a):
        s = '%8.3f ' % (time.time() - T0) + ' '.join(str(x) for x in a)
        print(s, flush=True)
        self.out.write(s + '\n'); self.out.flush(); self.cap.flush()

    def record(self, direction, data):
        self.cap.write('[%010d] %s %s\n' % ((time.time() - T0) * 1000, direction, '|'.join('0x%02x' % b for b in data)))

    def send(self, payload):
        data = frame(payload)
        self.port.write(data)
        self.record('W', data)

    def feed(self):
        data = self.port.read(max(1, self.port.in_waiting))
        if data:
            self.record('R', data)
            self.buf += data
        while True:
            s = self.buf.find(b'\x10\x02')
            if s < 0:
                del self.buf[:-1]
                return
            i, out, done = s + 2, bytearray(), False
            while i + 1 < len(self.buf):
                if self.buf[i] == 0x10:
                    if self.buf[i + 1] == 3:
                        del self.buf[:i + 2]
                        done = True
                        break
                    if self.buf[i + 1] == 2:
                        del self.buf[:i]
                        out, i = bytearray(), 2
                        continue
                    out.append(0x10); i += 2
                    continue
                out.append(self.buf[i]); i += 1
            if not done:
                return
            if len(out) >= 3 and (sum(out[:-1]) + 0x12) & 0xFF == out[-1]:
                self.handle(out[0], out[1], bytes(out[2:-1]))

    def handle(self, dest, cmd, p):
        if dest not in self.contacted:
            self.contacted.add(dest)
            self.log('controller contacts 0x%02X' % dest)
        if dest in (0x33, 0xA3):
            if cmd == 0x70:
                self.last70, self.t70 = p, time.time()
            if dest == 0xA3 and cmd == 0x53:
                b, self.request = self.request, 0
                self.send([0x01, 0x1F, b])
            elif cmd == 0x73 and self.direct:
                self.send([0x24, 0x73] + self.direct); self.direct = None
            elif cmd in (0x00, 0x30):
                self.send([0x01, 0x00, 0x00])
            else:
                self.send([0x01, cmd, 0x00])
        elif dest == 0x48:
            if cmd == 0x13:
                self.serial_answer[p[2] if len(p) > 2 and p[0] == 3 else p[0]] = p
                self.log('  serial adapter answer', p.hex(' '))
                self.send([0x01, 0x00, 0x00])
            else:
                if cmd == 0x02 and p != self.lights:
                    self.lights = p
                    self.log('  serial adapter lights', p.hex(' '))
                t, d = self.serial.pop(0) if (cmd == 0x02 and self.serial) else (0x00, 0x00)
                self.send([0x01, t, d])
        elif dest == 0x41:
            if cmd == 0x04 and p:
                self.rows[p[0]] = p[1:].split(b'\0')[0].decode('latin-1')
            elif cmd == 0x09:
                self.rows, self.highlight = {}, None
            elif cmd == 0x08 and p:
                self.highlight = p[0]
            elif cmd in (0x00, 0x02) and self.rows and self.rows != self.page:
                self.page = dict(self.rows)
                self.log('  OneTouch', ' / '.join('%x:%s' % (k, v) for k, v in sorted(self.page.items()) if v.strip()))
            key = self.keys.pop(0) if (cmd == 0x00 and self.keys) else 0
            self.send([0x01, 0x80, key])

    def pump(self, seconds, until=None):
        end = time.time() + seconds
        while time.time() < end:
            self.feed()
            if until and until():
                return True
        return False

    # --- state
    def query(self, *ids):
        for i in ids:
            self.serial.append((0x05, i))
        self.pump(12, lambda: not self.serial)
        self.pump(1.5)

    def state(self, title):
        self.log('=== STATE', title)
        t, self.request = time.time(), 0x08
        self.pump(6, lambda: self.t70 >= t)
        if self.t70 >= t:
            p = self.last70
            n, ids, v, i, d = p[0], p[1:1 + p[0]], p[1 + p[0]:], 0, []
            for k in ids:
                w = 2 if 5 <= k <= 0x0B else 1
                d.append('%02x=%d' % (k, int.from_bytes(v[i:i + w], 'big'))); i += w
            self.log('MAIN 0x70', ' '.join(d), '| raw', p.hex(' '))
        else:
            self.log('MAIN 0x70 none')
        self.query(PUMP, SPA, POOLHT, SPAHT, POOLTMP, SPATMP)

    # --- OneTouch
    def press(self, *keys):
        for k in keys:
            self.keys.append(k); self.pump(4, lambda: not self.keys); self.pump(1.2)

    def screens(self, title):
        """Home page and status page (they change by themselves), then the Equipment ON/OFF page."""
        self.log('=== SCREENS', title)
        self.press(KEY_BACK, KEY_BACK)
        self.pump(14)
        for _ in range(12):
            row = next((k for k, v in self.rows.items() if 'Equipment ON/OFF' in v), None)
            if row is None or self.highlight is None or self.highlight == row:
                break
            self.press(KEY_DOWN if self.highlight < row else KEY_UP)
        if any('Equipment ON/OFF' in v for v in self.rows.values()):
            self.press(KEY_SELECT)
            self.pump(4)
            self.press(KEY_BACK)

    # --- commands
    def set(self, i, on):
        self.log('>>> serial adapter', NAMES[i], 'on' if on else 'off')
        self.serial.append((0x81 if on else 0x80, i))
        self.pump(8, lambda: not self.serial); self.pump(4)

    def toggle(self, i, name):
        self.log('>>> one message, ID %02x (%s)' % (i, name))
        self.direct, self.request = [1, i, 0] + [0] * 12, 0x20
        if not self.pump(8, lambda: self.direct is None):
            self.direct = None; self.log('NO 0x73 received')
        self.pump(4)


def serial(b):
    for title, i, on in (('only pool pump', PUMP, 1), ('both pumps', SPA, 1), ('only spa pump', PUMP, 0), ('both off', SPA, 0)):
        b.set(i, on); b.state(title); b.screens(title)


def direct(b):
    for title, i in (('pump on', 0), ('spa on', 2), ('pump off', 0), ('spa off', 2)):
        b.toggle(i, title); b.state('direct: ' + title)


def heaters(b):
    b.set(PUMP, 1); b.set(SPA, 1)
    for title, i, on in (('pool heat on', POOLHT, 1), ('both heaters on', SPAHT, 1), ('only spa heat', POOLHT, 0)):
        b.set(i, on); b.state(title); b.screens(title)
    b.set(SPAHT, 0); b.set(SPA, 0); b.set(PUMP, 0)
    b.state('all off')


def cooldown(b):
    b.set(PUMP, 1); b.set(SPA, 1); b.set(SPAHT, 1)
    b.pump(30)
    b.state('spa heating, both pumps')
    b.set(SPAHT, 0); b.set(SPA, 0)
    for n in range(14):   # 7 minutes: which pump stays on, and what the panel shows
        b.state('after spa heat and spa off, %d s' % (n * 30))
        b.pump(18)
    b.screens('end of cooldown')
    b.set(PUMP, 0); b.state('end')


def main():
    import serial as pyserial
    os.makedirs(sys.argv[2], exist_ok=True)
    b = Bus(pyserial.Serial(sys.argv[1], 9600, timeout=0.02), sys.argv[2])
    # com0com blocks the writes of the other program until this end reads.
    b.log('waiting for the controller (up to 3 minutes)')
    if not b.pump(180, lambda: 0x41 in b.contacted and 0x48 in b.contacted and 0xA3 in b.contacted):
        b.log('not all addresses were contacted:', sorted(hex(x) for x in b.contacted))
        if not b.contacted:
            return 1
    b.pump(25)
    b.state('start'); b.screens('start')
    for g in sys.argv[3:] or ['serial', 'direct', 'heaters', 'cooldown']:
        {'serial': serial, 'direct': direct, 'heaters': heaters, 'cooldown': cooldown}[g](b)
    b.log('DONE'); b.cap.flush()
    return 0


if __name__ == '__main__':
    sys.exit(main())
