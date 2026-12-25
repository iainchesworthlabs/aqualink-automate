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
| 0x51 | `"1BA62825B7C69A4C" 00`          | NUL-terminated ASCII, 16 hex chars | device serial / identity — *tentative* |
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

## One-message commands

A module can send a command without pages. The sequence comes from AqualinkD and does not occur in our
recordings, so it is a **hypothesis** for this controller:

1. The module answers a heartbeat with type `0x3f` and command `0x20`.
2. The controller sends `0x73` (CommandReady).
3. The module answers with command `0x24` and 17 bytes: `73 01 <field> 00 <value>`, then zeros.

`<field>` is `0x05` for the pool set point and `0x06` for the spa set point. These are the same numbers
as the field IDs of MainStatus. A real module on a REV T panel answers heartbeats with type `0x1f`, and
asks for MainStatus with command `0x08`.

`IAQDirectDevice` implements this for the temperature set points (`--jandy-one-message-setpoints`, off
by default). It answers the start-up messages as the real module does. For `0x55` and `0x58`, it sends
the command byte and zeros, because it has no firmware version to show.

## Firmware query (`0x55`)

Four captures in `test/fixtures` (for example `onetouch_chlorinator.cap`) contain one `0x55` frame
from the master to `0xa3`. The device answers with command `0x24` and the payload `55` followed by
the ASCII text `4.0.6-e`. The panel shows the same text on a OneTouch page as `FW Rev. 4.0.6-e`, so
this is the module's firmware version. The app does not decode it. The simulator's command-name
table calls `0x55` `ENCRYPT`, which does not fit this traffic.

## Command `0x58`

Seen once, in the December 2026 recording, with no payload. The device answered with command `0x24`
and the payload `58` followed by zeros, which is the form of the `0x55` answer. Its meaning is
**UNKNOWN**. The controller restarted 11 seconds later, but one example does not show a connection.

## Decoded in code so far

- `IAQMessage_DeviceId` (`0x51`) — parses the NUL-terminated ASCII id string. **Structure is
  solid; the "serial/identity" label is a working hypothesis** (named for the content, not from
  any authoritative source).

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
| `0x08` | Water temperature of the circulating body; present only while the pump runs | 2, big-endian |
| `0x0e` | Panel type (`0x00` Combo, `0x01` Only, `0x02` Dual) | 1 |
| `0x0f` | Temperature units (`0x00` Fahrenheit, `0x01` Celsius) | 1 |
| `0x1a` | Freeze protection is active | 1 |

Checked against the RS-8 Combo captures in `test/fixtures/`. `0x09` is decoded as a water temperature too, on the **hypothesis** that it is the spa's reading; no capture confirms it. `0x0e`, `0x0f` and `0x1a` come from the training emulator of the manufacturer (revision T.0.1). The captures agree with the first two (a Combo panel set to Celsius), and `0x1a` was always `0x00` in them.

Temperatures are whole degrees in the panel's own units, which `0x0f` gives. No capture shows `0x0f` on a Fahrenheit panel, so the values have priority: a setpoint above 40, or a measured temperature above 60, means Fahrenheit.

## OneTouch buttons (`0x71`)

The payload is a count, that many button numbers, then for each button its state (`0x00` off), the length of its name, and the name. A capture from an RS-8 Combo has `All OFF`, `Spa Mode`, `Clean Mode` and `OneTouch 4`. The AqualinkD project shows that panels with revision Yg also send a different list, with one ID and many pump names. The app does not decode that list.

## Pop-up message (`0x2c`)

The payload is two bytes, the text, and the texts of the buttons. Each text ends with `0x00`, and `0x0a` starts a new line. The layout comes from logs of the AqualinkD project (`Invalid Pump Speed` with an `Ok` button). The two bytes are not decoded. The app writes the text to its log.
