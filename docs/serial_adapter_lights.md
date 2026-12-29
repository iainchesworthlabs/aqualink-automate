# Serial Adapter: the equipment lights in each poll

The controller polls the Serial Adapter (`0x48`) with command `0x02`. The poll has five data bytes.
They are the same as the lights on the panel of an RS keypad: twenty lights of two bits each. The app
thus sees the state of the equipment in each poll, and does not have to ask for it.

Light `n` (from 1) is `(byte[(n - 1) / 4] >> (2 * ((n - 1) % 4))) & 3`. Bit 0 is "on", and bit 1 is
"flashing". The panel changes something while a light flashes, so the app ignores such a light.
One exception: if the filter pump light flashes while the pump is on, and a heater was on in the last
minutes, the app reports a heater cooldown. An RS-8 Combo REV T showed this on 2026-12-27: the light bytes
changed from `00 14 00 00 01` to `00 24 00 00 00` during the cooldown, and to all `00` after it.

On a panel with separate equipment, light 7 is the pool pump and light 6 is the spa pump. The training
emulator (RS-2/10 Dual, T.0.1) flashes the light of a pump that it keeps on after heating: `00 18 00 00 00`
for the spa pump, with the pool pump on. With a shared heater, both lights also flash while the panel stops
both pumps for the valves (`00 28 00 40 00`). A heater is then enabled but not on, and this is not a cooldown.

| Light | Equipment |
| --- | --- |
| 5, 4, 3 | Aux 1, Aux 2, Aux 3 |
| 6 | Spa |
| 7 | Filter pump |
| 9, 8, 12, 1 | Aux 4 to Aux 7, on a panel with fewer than 10 auxiliaries |
| 2, 11, 10, 9 | Aux 4 to Aux 7, on a larger panel |
| 8, 12, 1, 13 | Aux B1 to Aux B4, on a larger panel |
| 15, 16 | Pool heater: heating, enabled |
| 17, 18 | Spa heater: heating, enabled |
| 19, 20 | Solar heat: heating, enabled |

**What is confirmed.** On an RS-8 Combo (REV T), recordings show Aux 5, Aux 7 and solar heat change
together with their lights. The pump and the pool heater agree with other messages. The other positions,
and all positions on larger panels, are the same as in AqualinkD, but no recording of ours shows them.

The app thus checks each auxiliary light before it uses it:

- It uses a light only after the panel's own reply for that relay agreed with it.
- If a light and the reply disagree two times in sequence, the app ignores that light and asks the panel.
- For relays with a light that agrees, it asks the panel in one of ten sweeps, to check again.
- A light never creates equipment, because a light that is off does not show that the equipment exists.

The code is in `src/jandy/devices/serial_adapter/serial_adapter_lights.h` and in
`SerialAdapterDevice::ApplyLights`.

## Remote power centers

On a panel with more than eight relays, the controller sends the same command (`0x02`, five data bytes) to
each remote power center. Address `0x28` has Aux B1 to B8, `0x29` has Aux C1 to C8, and `0x2A` has Aux D1
to D8. In this message, lights 4 to 11 are the eight relays of that board, and light 1 is always on.
`RemotePowerCenterDevice` reads it.

This comes from the AqualinkD project, which recorded it with the simulator of the manufacturer. Our
recordings have the message only from an RS-8, which has no such board. After a restart it sent the message
to `0x2A` with lights 4 to 11 off. The app thus changes only auxiliaries that it found by other means.
