"""How the controller shares its status pages between a real iAqualink and a second panel.
ONLY for the training emulator Pwrcntr.exe. Never run this on a port that leads to a real pool controller.

The "real" unit is 0x33 with 0xA3. It asks for 0x70 (1F 08) and 0x72 (1F 18) in turn, one request
every 3 seconds. The second panel is 0x30+n with 0xA0+n. A Serial Adapter (0x48) switches the filter
pump on and off in each run, so that there is a change to report.

Usage: python share_pages.py <virtual COM port> <output folder> <n: 0, 1 or 2> <run> [run ...]
Runs: base panel panel+dev dev panel+dev+ask panel+dev+notice dev+notice panel+keys
After each run except base, the second panel stops, and the script waits up to 120 s for the pages
of the real unit.
"""
import collections, json, os, sys, time

T0 = time.time()
RUN_SECONDS = 90
PUMP = 0x0C


def frame(payload):
    body = bytes([0]) + bytes(payload)
    chk = (0x12 + sum(body)) & 0xFF
    return b'\x10\x02' + (body + bytes([chk])).replace(b'\x10', b'\x10\x00') + b'\x10\x03'


class Bus:
    def __init__(self, port, folder, n):
        self.port, self.buf, self.n = port, bytearray(), n
        self.cap = open(os.path.join(folder, 'pages_%x.cap' % (0x30 + n)), 'w')
        self.out = open(os.path.join(folder, 'pages_%x.log' % (0x30 + n)), 'w')
        self.cap.write('# Training emulator T.0.1\n')
        self.panel = self.dev = self.ask = self.notice = False
        self.signed = False
        self.next_ask, self.ask_08 = 0.0, True
        self.dev_ask, self.dev_08 = 0.0, True
        self.serial = []
        self.key = 0               # key of the second panel to send at its next poll
        self.count = collections.Counter()
        self.pending = None        # (time, page) of the last request of the real unit
        self.waits, self.page33 = [], 0.0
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

    def ack(self, cmd):
        self.send([0x01, 0x00 if cmd in (0x00, 0x30) else cmd, 0x00])

    def handle(self, dest, cmd, p):
        now = time.time()
        if dest not in self.contacted:
            self.contacted.add(dest)
            self.log('controller contacts 0x%02X' % dest)
        self.count[(dest, cmd)] += 1
        if cmd in (0x57, 0x58, 0x60):
            self.log('  to %02x: %02x %s' % (dest, cmd, p.hex(' ')))
        if cmd in (0x70, 0x72):
            if dest == 0x33:
                self.page33 = now
            if self.pending and self.pending[1] == cmd:
                self.waits.append((dest, now - self.pending[0])); self.pending = None

        if dest == 0x33:
            self.ack(cmd)
        elif dest == 0xA3:
            if cmd == 0x53:
                b = 0
                if now >= self.next_ask:
                    b, self.pending = (0x08, (now, 0x70)) if self.ask_08 else (0x18, (now, 0x72))
                    self.ask_08, self.next_ask = not self.ask_08, now + 3
                    self.count['asked'] += 1
                self.send([0x01, 0x1F, b])
            elif cmd == 0x58:
                self.send([0x24, 0x58] + [0] * 15)
            else:
                self.ack(cmd)
        elif dest == 0x30 + self.n and self.panel:
            if cmd in (0x23, 0x24, 0x25, 0x2D):
                self.log('  to %02x: %02x %s' % (dest, cmd, p.hex(' ')), p.decode('latin-1').encode('ascii', 'replace').decode())
            if cmd == 0x30 and self.key:
                self.log('  key %02x from %02x' % (self.key, dest))
                self.send([0x01, 0x00, self.key]); self.key = 0
            else:
                self.ack(cmd)
        elif dest == 0xA0 + self.n and self.dev:
            if cmd == 0x53:
                b = 0
                if self.notice and not self.signed:
                    b = 0x02
                elif self.ask and now >= self.dev_ask:
                    b, self.dev_08, self.dev_ask = (0x08 if self.dev_08 else 0x18), not self.dev_08, now + 3
                self.send([0x01, 0x1F, b])
            elif cmd == 0x58 and self.notice:
                self.send([0x24, 0x58, 0xFF, 0xFF, 0xFF, 0xFF, 0x07] + [0] * 10)
                self.signed = True
                self.log('  the second panel signed up for change notices')
            else:
                self.ack(cmd)
        elif dest == 0x48:
            t, d = self.serial.pop(0) if (cmd == 0x02 and self.serial) else (0x00, 0x00)
            self.send([0x01, t, d])

    def pump(self, seconds, until=None):
        end = time.time() + seconds
        while time.time() < end:
            self.feed()
            if until and until():
                return True
        return False


def run(b, name, results):
    parts = name.split('+')
    b.count.clear(); b.waits.clear()
    b.panel, b.dev, b.ask, b.notice = 'panel' in parts, 'dev' in parts, 'ask' in parts, 'notice' in parts
    b.signed = False
    b.log('=== RUN', name)
    b.pump(RUN_SECONDS / 3); b.serial.append((0x81, PUMP)); b.log('  filter pump on')
    b.pump(RUN_SECONDS / 6)
    if 'keys' in parts:
        b.key = 0x06       # Status
    b.pump(RUN_SECONDS / 6); b.serial.append((0x80, PUMP)); b.log('  filter pump off')
    b.pump(RUN_SECONDS / 6)
    if 'keys' in parts:
        b.key = 0x01       # Home
    b.pump(RUN_SECONDS / 6)
    r = {'run': name, 'panel': '0x%02X' % (0x30 + b.n), 'requests': b.count['asked']}
    for cmd in (0x70, 0x72, 0x60, 0x58):
        r['%02x' % cmd] = {'%02x' % k[0]: v for k, v in sorted((k, v) for k, v in b.count.items() if isinstance(k, tuple)) if k[1] == cmd}
    for d in sorted({w[0] for w in b.waits}):
        t = [w[1] for w in b.waits if w[0] == d]
        r['answer_at_%02x' % d] = '%d, mean %.2f s, max %.2f s' % (len(t), sum(t) / len(t), max(t))
    r['all'] = {'%02x:%02x' % k: v for k, v in sorted((k, v) for k, v in b.count.items() if isinstance(k, tuple))}
    if name != 'base':
        b.panel = b.dev = False
        t = time.time()
        b.log('  second panel stops')
        back = b.pump(120, lambda: b.page33 > t + 0.2)
        r['pages_back_at_33_after_s'] = round(b.page33 - t, 1) if back else 'not in 120 s'
        b.pump(25)     # the controller drops the second panel
    b.log('RESULT', json.dumps(r))
    results.append(r)


def main():
    import serial as pyserial
    folder = sys.argv[2]
    os.makedirs(folder, exist_ok=True)
    b = Bus(pyserial.Serial(sys.argv[1], 9600, timeout=0.02), folder, int(sys.argv[3]))
    b.log('waiting for the controller (up to 5 minutes)')
    if not b.pump(300, lambda: 0xA3 in b.contacted and b.page33 > 0):
        b.log('STOP: contacted', sorted(hex(x) for x in b.contacted))
        return 1
    b.pump(20)
    results = []
    for name in sys.argv[4:]:
        run(b, name, results)
    json.dump(results, open(os.path.join(folder, 'pages_%x.json' % (0x30 + b.n)), 'w'), indent=1)
    b.log('DONE')
    return 0


if __name__ == '__main__':
    sys.exit(main())
