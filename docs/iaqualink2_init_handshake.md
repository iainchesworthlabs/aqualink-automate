# iAqualink2 / JandyLink (0xA0–0xA3) — boot init handshake

## Status & caveats

Reverse-engineered from a live controller power-cycle capture
(`test/fixtures/iaq_boot_sequence.cap`). It is **undocumented** in the Jandy RS-485 spec and
in AqualinkD — and AqualinkD is itself a reverse-engineering project that logs these same
commands as `Unknown`, so it is **not** an authority for their meaning.

> **Read this table as: byte STRUCTURE = observed fact; semantic LABEL = working hypothesis.**
> The meanings below are inferred only from what is visible on the wire of one
> controller. Confirm against a second iAqualink2 before trusting any label.

## Discovery: configured, not range-probed

At a cold boot the master runs a device-discovery probe (cmd `0x00`) across a fixed set of slot
addresses:

```
0x08–0x0b  0x10  0x18  0x20–0x2b  0x30–0x33  0x38–0x3b  0x40–0x43
0x48  0x50–0x53  0x58  0x60  0x68–0x6b  0x70–0x73  0x80–0x81  0x88–0x89  0xa3
```

It probes **`0xa3` but NOT `0xa0` / `0xa1` / `0xa2`**. The iAqualink2 is addressed only at the
slot the panel is configured for (here `0xa3`).

**Implication:** an emulated iAqualink2 is polled *only* if the **Aqualink panel** is configured
to expect one at that address. The master does not auto-discover one by scanning the
`0xA0–0xA3` range. (The earlier `iaq_onetouch_startup.cap` capture missed this because it began
after the master had already booted.)

## One iAqualink, two addresses

Recordings from December 2026 show that the controller treats `0x30+n` and `0xA0+n` as one unit. It
probed `0xA0`, `0xA1` or `0xA2` only a few seconds after it started an exchange with `0x30`, `0x31`
or `0x32`. The real unit in those recordings uses `0x33` and `0xA3`. The controller also sent polls
to `0x30`, `0x31` and `0x32`, where there is no device, but no ACK followed one of them. The app
uses this to find a real iAqualink: after three consecutive polls (`0x30`) or
heartbeats (`0x53`) to one address with an ACK, it stops its own emulated IAQ.

## Init sequence (master → 0xa3, once at boot, before heartbeats)

| cmd  | payload (observed)               | structure (FACT)                  | meaning (HYPOTHESIS)                 |
|------|----------------------------------|-----------------------------------|--------------------------------------|
| 0x00 | — (none)                         | probe                             | standard Jandy "are you there?" probe |
| 0x61 | `00 00 00 01 00 1d`              | 6 bytes, binary                   | session/config init — **UNKNOWN**    |
| 0x50 | `20 20 20 20 20 20 20 20 20 00`  | 10-byte NUL-terminated ASCII (blank) | a name/label field, empty here — *tentative* |
| 0x51 | `"1BA62825B7C69A4C" 00`          | NUL-terminated ASCII, 16 hex chars | the same text on all panels that we know of, so not an identity; its use is not known |
| 0x59 | `01`                             | 1 byte                            | flag — **UNKNOWN**                   |
| 0x52 | `03`                             | 1 byte                            | flag — **UNKNOWN**                   |
| 0x53 | …                                | heartbeat (repeats ~1/sec)        | poll / keepalive (master → device)   |

A live recording in December 2026, from the same controller, has this sequence three more times: after
each of two controller restarts, and once with no restart and no new probe of `0xa3`. The order and
the bytes were the same as in the first capture. So the values are constant for this unit, and the
sequence is not limited to a boot. Constant values do not show what `0x61`, `0x59` and `0x52` mean.

## Heartbeat (steady state)

`0x53` master → device, ~1/sec. The device replies (our emulation answers with an ACK,
type `0x1f` / cmd `0x00`). Per AqualinkD `iaqualink.c` (also RE'd): after a number of beats the
device requests MainStatus, which returns as `0x70` / `0x73`.

## The panel sends each status page to one iAqualink

A unit asks for the status pages in its heartbeat replies at `0xA0`–`0xA3`. The panel sends the page
to one `0x30`–`0x33` address, which is not always the one of the unit that asked. Recordings of a
REV T panel with a real unit at `0x33` and `0xA3` (2026-12-26 to 2026-12-29):

| Emulated by the app | Pages to the real unit | Pages to the app |
| --- | --- | --- |
| Nothing | All | – |
| `0x30` | 76 of 76, in 11 minutes | 0 |
| `0x30` and `0xA0`, with change notices | 8 of 1,437 requests, in 25 minutes | 1,429 |

On the training emulator (REV T.0.1), two complete units get each other's pages: the pages that `0xA3`
asks for go to `0x30`, and the pages that `0xA0` asks for go to `0x33`. Empty replies at `0xA0` are
sufficient for this, so the change notices are not the cause. With `0x30` alone, all pages stay at
`0x33`, but come later (0.47 s, not 0.27 s, on average). `0x33` gets its pages again 1 to 3 s after the
second unit stops. The list of change notices stays in the controller, which then sends the notices to
`0x33`.

With `0x30` alone, a REV T panel sent all the pages to the real unit: 76 of 76 on 26 December 2026, and 50 of 50 pairs
(`0x70` and `0x72`) on 30 December 2026, when the app also changed the chlorinator output through `0x30`.

Beside a real unit, the app thus adds only the `0x30` half by itself, and only on REV T or later (`DisturbsRealIAqualink()`).

## One-message commands

A module can send commands without pages. Our recordings do not contain this sequence. It comes from
AqualinkD and from the controller program of the training emulator (Rev T.0.1), and was **tested on
that emulator** on 2026-12-26. On 2026-12-27, a REV T panel did the set point commands (`05`, `06`, and both in one
message). The other commands are not tested on a real panel.

1. The module answers a heartbeat with command `0x20`.
2. The controller sends `0x73` (CommandReady).
3. The module answers with command `0x24` and 17 bytes: `73 <count> <IDs> <values>`, then zeros.
4. The controller does the commands, and sends the applicable status message.

`<count>` is the number of commands. All the IDs come first, then all the values in the same order.

| ID | Command | Value |
|----|---------|-------|
| `00` | Filter pump | 1 byte, ignored: the command changes the state |
| `01`, `03`, `04` | Pool heater, spa heater, solar heater | 1 byte, ignored: the command changes the state |
| `02` | Spa mode | 1 byte, ignored: the command changes the state |
| `05`, `06` | Pool and spa set point | 2 bytes, high byte first, in the units of the panel. A value out of range is ignored |
| `10` to `15` | OneTouch buttons 1 to 6 | 1 byte |
| `21` to `3f` | Auxiliaries 1 to 31 | 1 byte. Ignored for a relay, which changes its state. The level of a dimmer, 0 to 100. For a colour light, the position of the colour in the list of the panel, from 1, and 0 for off |
| `41` | Refresh: sends `0x70`, and switches nothing | 1 byte |

IDs `00` to `06` are also the field IDs of MainStatus. On a pool-only panel, `01`, `03`, `05`, and `06`
are for different heaters. The controller ignores the other IDs. These include `19` (chlorinator), `1f`
(chiller), and `5e` (pump speed), which AqualinkD uses on Rev Yg.

### Lights in AuxStatus

Each entry of `0x72` has five bytes before the label: the state, a type (always `01` until now), the kind,
a value, and the length of the label. The training emulator of the manufacturer (T.0.1) gives these kinds:

| Kind | Auxiliary | Value |
|------|-----------|-------|
| `00` | Relay, also the auxiliary of a laminar pulse controller | `00` |
| `01` | Dimmer | The level, 0 to 100 |
| `02` | Colour light | The make: `01` Jandy Colors, `02` SAm/SAL, `03` Color Logic, `04` Jandy LED, `05` IntelliBrite |

The colour numbers of the command `24` are the positions in the menu "Set Color" of the panel, from 1:

| Make | Colours |
|------|---------|
| Jandy Colors | Alpine White, Sky Blue, Cobalt Blue, Caribbean Blue, Spring Green, Emerald Green, Emerald Rose, Magenta, Garnet Red, Violet, Color Splash |
| Jandy LED | Alpine White, Sky Blue, Cobalt Blue, Caribbean Blue, Spring Green, Emerald Green, Emerald Rose, Magenta, Violet, Slow Splash, Fast Splash, USA!!!, Fat Tuesday, Disco Tech |
| SAm/SAL | White, Light Green, Green, Cyan, Blue, Lavender, Magenta, Light Magenta, Color Splash |
| Color Logic | Voodoo Lounge, Deep Blue Sea, Afternoon Skies, Emerald, Sangria, Cloud White, Twilight, Tranquility, Gemstone, USA!, Mardi Gras, Cool Cabaret |
| IntelliBrite | SAm, Party, Romance, Caribbean, American, Cal Sunset, Royal, Blue, Green, Red, White, Magenta |

After such a command, the light reports on and off several times. A command to switch it off during that
time can fail: a Jandy LED light came on again after such a command, 28 s after the colour command.

The colour that a light shows is in no message. No recording of a real panel has kind `01` or `02`.

### Heartbeat replies

The first byte is `0x1f` from a real module on a REV T panel, and `0x3f` from AqualinkD. With a
different value, the controller sends no status messages. The second byte asks for one thing:

| Second byte | The controller sends |
|-------------|----------------------|
| `01` | `0x57`, to ask which items to report at an interval |
| `02` | `0x58`, to ask which devices to report when they change |
| `08`, `10`, `18` | `0x70` (MainStatus), `0x71` (OneTouchStatus), `0x72` (AuxStatus) |
| `20` | `0x73` (CommandReady) |
| `80` | **Do not send this.** In the controller program, it can turn heaters on again |

### Change notices

The answer to `0x58` is `58` and 5 bytes, one bit for each device, lowest bit first. The controller
then sends `60 02 <count> <items> <values>` to the `0x30` address when a device changes. Item `0x30` is
always in the list: it is the date and time of the panel (year from 2000, month, day, hour, minute, and
one byte that is not known). The controller has one list for all modules, so an answer replaces the list
of a real module. The one recorded answer of a real module selects no devices.

In a test on a REV T panel on 2026-12-27, a real module was at `0x33`, and the emulated one at `0x30`. The
panel sent each notice to `0x33`, less than one second after the change. For the pool light on Aux 5, it was
`60 02 02 05 30 01 1a 0c 1b 14 2d 00`: item `05` is on, and item `30` is the date and time. The app thus uses
the notices and the status messages to all addresses from `0x30` to `0x33`.

The module must acknowledge `0x70`, `0x71`, `0x72`, and `0x60` with their own command byte, for example
`01 70 00`. A real module does this for `0x70`, `0x71`, and `0x72` in all recordings. In an earlier
test on the same day, the app acknowledged `0x70` and `0x72` with `01 00 00`, and the panel sent them again
approximately each 0.3 seconds. With the correct acknowledgement, the panel still repeats them to the emulated
module for some seconds at a time. The cause is **UNKNOWN**.

### Form of the `0x24` answers

A REV T panel took the answer to `0x58` on 2026-12-27, when it had 17 bytes with zeros at the end. It refused
the same answer without the zeros: it sent `0x58` again after 30 ms, up to ten times, and then stopped contact.
In all recordings, each `0x24` answer of a real module (to `0x31`, `0x55`, and `0x58`) has 17 bytes. The training
emulator also takes a shorter one.

The answer contains `0xff` bytes. RFC2217 uses this byte to start a command, so the app sends each one to the
serial adapter as two bytes.

### Implementation

`IAQDirectDevice` implements this. Each part has its own option, and all are off by default. See
[Faster commands](configuration.md#faster-commands). It answers the start-up messages as the
real module does. For `0x55`, it sends the command byte and zeros, because it has no firmware version
to show.

If the panel sends `0x58` a fifth time with no heartbeat between, the app sends a short acknowledgement, so
that the panel keeps contact. It then does not ask for change notices again until the panel makes contact
after a stop of 30 seconds or more.

## Firmware query (`0x55`)

Four captures in `test/fixtures` (for example `onetouch_chlorinator.cap`) contain one `0x55` frame
from the master to `0xa3`. The device answers with command `0x24` and the payload `55` followed by
the ASCII text `4.0.6-e`. The panel shows the same text on a OneTouch page as `FW Rev. 4.0.6-e`, so
this is the module's firmware version. The app does not decode it. The simulator's command-name
table calls `0x55` `ENCRYPT`, which does not fit this traffic.

## Command `0x58`

Seen once, in the December 2026 recording, with no payload. The device answered with command `0x24`
and the payload `58` followed by zeros, which is the form of the `0x55` answer. Its meaning is
explained in [Change notices](#change-notices). The controller restarted 11 seconds later, but one
example does not show a connection.

## Decoded in code so far

- `IAQMessage_DeviceId` (`0x51`): the NUL-terminated ASCII text. The name of the class is historical. Three
  other panels in the logs of the AqualinkD project, and the training emulator, send the same text.

## TODO

- Decode `0x50` / `0x61` / `0x59` / `0x52` structurally, with **no invented semantics**.
- The iAqualink2's *actuation* commands travel **TO** the master (`0x00`), not on the `0xa3`
  side. Use the `--decode-to-master` developer tool (see `docs/to_master_decoding.md`) to
  capture and decode them — live, or offline by replaying the labelled portal captures.
- Emulation: a panel-configured virtual iAqualink2 must answer the probe (`0x00`), the init
  messages (`0x50`/`0x51`/…), and the heartbeat (`0x53`) to be adopted. Requires the
  panel-config step on the controller + iteration against the live wire.
- Confirm every field meaning above against additional captures / a different unit.

## MainStatus (`0x70`) layout

The payload is a count, that many field IDs, then one value per ID in the same order. The panel leaves out fields it has no equipment for, so the offset of a value depends on the ID list.

| ID | Value | Width |
| --- | --- | --- |
| `0x00` | Pump on | 1 |
| `0x01` | Pool heater (`0x00` off, `0x01` heating, `0x03` enabled) | 1 |
| `0x02` | Spa mode on | 1 |
| `0x03` | Spa heater | 1 |
| `0x04` | Solar heater | 1 |
| `0x05` | Pool setpoint | 2, big-endian |
| `0x06` | Spa setpoint | 2, big-endian |
| `0x07` | Air temperature | 2, big-endian |
| `0x08` | Water temperature of the circulating body (on a Dual panel, of the pool); present only while the pump runs | 2, big-endian |
| `0x09` | On a Dual panel, water temperature of the spa; present only while the spa pump runs | 2, big-endian |
| `0x0e` | Panel type (`0x00` Combo, `0x01` Only, `0x02` Dual) | 1 |
| `0x0f` | Temperature units (`0x00` Fahrenheit, `0x01` Celsius) | 1 |
| `0x11` | On an Only panel, heater for the first set point | 1 |
| `0x12` | On an Only panel, first set point ("Temp1") | 2, big-endian |
| `0x13` | On an Only panel, heater for the second set point | 1 |
| `0x14` | On an Only panel, second set point ("Temp2") | 2, big-endian |
| `0x1a` | Freeze protection is active | 1 |

Checked against the RS-8 Combo captures in `test/fixtures/`. `0x09` comes from the training emulator set to RS-2/10 Dual (T.0.1, 2026-12-29); no capture of a Combo panel has it. On that Dual, `0x00` is the pool pump and `0x02` the spa pump. Each temperature comes some seconds after its pump starts. After heating, the panel sets `0x02` to `0x00` at once but keeps the spa pump on, and `0x09` stays until that pump stops. `0x0e`, `0x0f` and `0x1a` come from the training emulator of the manufacturer (revision T.0.1). The captures agree with the first two (a Combo panel set to Celsius), and `0x1a` was always `0x00` in them.

Temperatures are whole degrees in the panel's own units, which `0x0f` gives. No capture shows `0x0f` on a Fahrenheit panel, so the values have priority: a setpoint above 40, or a measured temperature above 60, means Fahrenheit.

`0x11` to `0x14` come from the training emulator set to RS-8 Only (T.0.1, 2027-01-01), which sends no `0x01`, `0x03`, `0x05` and `0x06`. In the answer to `0x73`, the same panel uses the numbers differently from this table: `0x06` sets "Temp1" and `0x05` sets "Temp2". It does not examine that "Temp1" is higher than "Temp2".

## OneTouch buttons (`0x71`)

The payload is a count, that many button numbers, then for each button its state (`0x00` off), the length of its name, and the name. A capture from an RS-8 Combo has `All OFF`, `Spa Mode`, `Clean Mode` and `OneTouch 4`. The AqualinkD project shows that panels with revision Yg also send a different list, with one ID and many pump names. The app does not decode that list.

## Pop-up message (`0x2c`)

The payload is two bytes, the text, and the texts of the buttons. Each text ends with `0x00`, and `0x0a` starts a new line. The layout comes from logs of the AqualinkD project (`Invalid Pump Speed` with an `Ok` button). The two bytes are not decoded. The app writes the text to its log.
