# OneTouch Schedule Protocol (read path — reverse-engineered)

Status: **read path decoded AND implemented** (parser + detection fix + store population landed
2026-07-05); **write path DECODED AND implemented** (add/change/delete keypress flow — see "Write
path" below — landed 2026-07-05 on `OneTouchDevice` as the `ControllerScheduleWriter` mixin).
Decoded from a live capture (`captures/onetouch_program.cap` in the schedule-reveng worktree + the
recorder log). Companion to the IAQ decode (`docs/iaq_schedule_protocol.md`).
This is the "OneTouch delta" of the controller-schedule integration: the OneTouch (device 0x40)
is a **16×12 character text-menu** panel (not a touchscreen), so its Program pages are
reconstructed by the existing OneTouch Screen capability (`onetouch_message_router.cpp` →
`ScreenDataPage`) and parsed by a `ScreenDataPage_Processor`.

Implementation:

- **Parser** `Devices::OneTouch::ParseProgramDetailPage` / `ParseProgramDetailLines`
  (`src/jandy/devices/onetouch/onetouch_schedule_parser.{h,cpp}`) — pure, mirrors the IAQ
  `ParseScheduleRow`. Extracts target (trimmed line 0), on/off (12h→24h from the ON/OFF rows),
  and the `days_of_week` bitmask (bit0=Mon..bit6=Sun) from the days row. Returns
  `std::optional<Scheduling::ControllerSchedule>` (nullopt for "No Programs" / malformed pages).
- **Detection fix** (see below): a second `ScreenDataPage_Processor` matcher `{ 2, "Pgm " }`
  routes the detail page to `PageProcessor_Program` (`onetouch_pageprocessors.cpp`).
- **Store population**: the OneTouch shows one program per detail page, so `OneTouchDevice`
  accumulates parsed programs keyed by `(target, program-index)` in `m_ControllerSchedules` and
  `Replace()`s the shared `Scheduling::ControllerScheduleStore` (status `Available`) with the
  whole snapshot on every detail-page visit. Entries above the page's `of M` count, and all of an
  equipment's entries on a `No Programs` page, are dropped. The store is resolved from the HubLocator in the
  constructor (`hub_locator.TryFind<Scheduling::ControllerScheduleStore>()`), exactly like the IAQ.
- **Tests**: `test/unit/devices/test_jandy_onetouch_schedule_parser.cpp` (the captured Filter Pump
  page, single-day + weekdays + midnight/noon variants, "No Programs" → nullopt, malformed →
  nullopt) and `test_jandy_onetouch_schedule_read.cpp` (drives the detail page through the real
  Screen/MessageLong/Status pipeline and asserts the store is populated + accumulates).

## Navigation

The OneTouch menu (`Menu/Help`) carries two relevant items (both open a submenu, marked `>`):

```
| Program        > |
| Program Group  > |
```

- **Program** → an equipment list; selecting an equipment opens **that equipment's Program detail
  page** (below). Equipment with no program shows `No Programs` + `Add Program` / `New Program`.
- **Program Group** → the A/B group selector (only the active group's programs are listed, same as
  the IAQ). Custom group labels + auto-switch live here too.

## Program detail page (per equipment) — the page to parse

```
+------------------+
|   Filter Pump    |   line 0: EQUIPMENT NAME (the schedule's target)
|                  |   line 1: blank
|    Pgm 1 of 1    |   line 2: "Pgm N of M"  (this program's index / total for the equipment)
| ON      11:00 AM |   line 3: "ON   <h:mm> <AM|PM>"
| OFF      2:00 PM |   line 4: "OFF  <h:mm> <AM|PM>"
| All Days         |   line 5: days — All Days / Weekdays / Weekends / Mon / Tue / ...
|                  |
| Add      Program |   action rows (the highlighted one carries the cursor `<--`)
| Delete   Program |
| Change   Program |
+------------------+
```

- Times are **12-hour + AM/PM** (convert to the store's 24-hour on/off, like the IAQ).
- Days line: `All Days`, `Weekdays`, `Weekends`, or a single day `Mon`/`Tue`/`Wed`/`Thu`/`Fri`/`Sat`/`Sun`
  (the controller's usual all/weekdays/weekends/single-day constraint).
- `Pgm N of M` — an equipment can hold several programs. Each (N) is one `ControllerSchedule` for that
  target. The key that goes to the next one is not recorded.

## The detection bug this capture exposed (FIXED)

The `Page_Program` matcher was `{ line 0, "Program" }` and `PageProcessor_Program` was a stub.
But the **detail page's line 0 is the equipment name** ("Filter Pump"), so the detail page did
NOT match that matcher — it fell through to **`PageProcessor_EquipmentOnOff`** (whose
`{ 0, "Filter Pump" }` matcher DID fire on the detail page), which then logged `Failed to convert
equipment status; malformed input -> Pgm 1 of 1` etc. (attempting to parse a program as an
equipment on/off list).

**Fix (landed):** a second matcher `{ 2, "Pgm " }` was added for `Page_Program` — the `Pgm N of M`
row is present on every detail page and absent from the Program *list* page — so the detail page
is now routed to `PageProcessor_Program`. The `{ 0, "Filter Pump" }` EquipmentOnOff matcher still
fires on the detail page, but every detail-page row is rejected by the aux state converter (none
end in `ON`/`OFF`/`ENA`/`***`), so that processor is a harmless no-op. The processor loop runs
**all** matching processors, so both fire; only `PageProcessor_Program` does real work.

## Read-path implementation notes

- Add a detector + `ScreenDataPage_Processor` for the Program **detail** page keyed off a stable row
  (e.g. line contains `Change   Program`, or a `Pgm ` row), separate from the `Program` menu/list.
- The processor parses: target = trimmed line 0; on/off from the `ON`/`OFF` rows (12h→24h); days
  from the days row; and emits one `ControllerSchedule` per visible `Pgm N of M`. Populate the
  shared `Scheduling::ControllerScheduleStore` (status `Available`, group from Program Group), the
  same store the IAQ read path and `/api/controller/schedules` use.
- `ProgramReadGoal` reads every entry at start-up and on request (see below).

## Reading the whole list (2026-12-25)

`OneTouch::ProgramReadGoal` (`src/jandy/devices/onetouch/onetouch_program_reader.{h,cpp}`) opens each
entry of the equipment list, records its program, and goes back. It runs one time after the
start-up crawl, unless an AqualinkTouch has already read the programs, and on request
(`POST /api/controller/schedules/refresh`). It uses only `Select` on a list entry, `Back`, and
`LineUp`/`LineDown`, so it changes nothing. It takes approximately half a minute on a list of 15
entries, and the keypad accepts no other command in that time.

The list behaviour comes from a recording of a real panel (RS-8 Combo, REV T.0.1).
The recording is not in the repository:

```
line 0      "    Program"
line 1      "    Group A     "     the program group
lines 2-10  nine entries, by name only
line 11     "   ^^ More __"
```

- From the menu, the list always opens with its first entry (`Filter Pump`) on row 2 and the cursor
  there. `LineDown` moves the cursor to row 10. After that the cursor stays on row 10 and the list
  scrolls: `PDA_ShiftLines` (first 2, last 10, shift -1), then one text line for row 10. There is no
  new highlight frame.
- After the last entry, the list starts again with the first one. The reader uses this to find the end.
- `Back` from a program page shows the list again with the same rows and the same cursor row.
- The page of an entry with no program shows `No Programs` on row 4, `Entered` on row 5 and
  `Add Program` on row 9.
- A NUL ends the text of a line. After it, the panel can send bytes that remain in its memory, also
  printable ones: row 4 is `  No Programs`, `00 00`, `e`. `JandyMessage_MessageLong` ignores them.
- Row 0 (the equipment name) comes last, after the highlight frame.
- **Names are not unique.** The recorded panel has three entries with the same name, and the program
  pages show only that name. The app lists the programs of all of them, but refuses to create, edit, or delete
  a program for such a name, because it cannot tell which entry is meant.
- The master polls again only when all the frames that answer a key are complete. A key goal must
  therefore act on polls only: at any other frame the screen can be half drawn, and a key that it
  chooses there waits for the next poll, where the goal's next step would replace it.

The Program Group page shows `Group A` (row 2), `Group B` (row 3), `Auto Pgrm Group` (row 4) and
`Label Group` (row 6). Nothing on it marks the active group, and the automatic change is behind
`Auto Pgrm Group`, which is not recorded. The app takes the group from line 1 of the equipment list.

**Not recorded:**

- The key that pages between two programs of one entry (`Pgm 1 of 2`). The reader records the first
  program and counts the others (`unread_programs`).
- The end of a list with nine entries or fewer. The reader accepts a cursor that stops and one that
  goes back to the first entry.
- That the group on line 1 is the active one when Group B is active. The recording has only Group A.

## Write path — DECODED (2026-07-05)

Decoded from the same capture (`captures/onetouch_program.cap` + recorder log), which recorded a full
**add → change-time → change-day → delete** cycle on the Pool Light equipment. Unlike the IAQ
touchscreen (fixed touch-grid `0x11+position` + a `0x31/0x24` value-submit handshake), the OneTouch
is driven entirely by **discrete navigation keys** — the same keys the existing `Navigator` /
`OneTouchDevice::m_KeyCommand_ToSend` path already emits. There is **no value payload on the wire**:
values are dialled in on the panel with arrow keys and the controller commits internally.

### Keypress wire encoding

A OneTouch keypress rides the device's **poll-ACK** to the master: `JandyMessage_Ack` with
`AckType = 0x80` (`V2_Normal`) and the `Command` byte = a `KeyCommands` value
(`onetouch_device.h`). Only four keys appear in the whole write session:

| Command | `KeyCommands` | Role in the write flow |
|--------:|---------------|------------------------|
| `0x02`  | `Back_Or_Select2` | Exit a page / editor without committing the remaining fields |
| `0x04`  | `Select`          | Enter a menu item; **commit the current editor field and advance to the next** |
| `0x05`  | `LineDown`        | Move cursor **down** one menu row; **−1** on the active editor field |
| `0x06`  | `LineUp`          | Move cursor **up** one menu row; **+1** on the active editor field |

(`PageDown_Or_Select1 = 0x01` / `PageUp_Or_Select3 = 0x03` were not used in this session.)
Acks with `AckType = 0x1f`/`Command = 0x00` are the chlorinator/idle heartbeat, **not** keys.

### Navigating to an equipment's Program detail page

```
Home ──Select(Menu/Help, row 11)──▶ Menu
Menu ──Select(Program, row 2)─────▶ Equipment list (Group A/B)
Equipment list ──scroll──▶ target equipment ──Select──▶ Program detail page
```

The **equipment list** is a scrolling list: the cursor parks on a fixed selectable row and the list
text scrolls beneath it (`LineDown` scrolls the list down, `LineUp` up — mirrors the IAQ device
picker). `Select` on the row holding the target equipment opens its detail page. The reader uses the
same navigation.

### Detail-page action rows → which editor

- Equipment **with** a program → detail shows three action rows: **`Add Program` (row 9)**,
  **`Delete Program` (row 10)**, **`Change Program` (row 11)**. `Select` the highlighted one.
- Equipment **with no** program → detail shows a single **`Add Program` (row 9)**; `Select` it.

### The editor (Add and Change share one wizard)

`Select`ing **Add Program** opens the editor titled **`New Program`** (line 1) with defaults
`ON 1:00 PM / OFF 1:00 PM / All Days`. `Select`ing **Change Program** opens the identical editor
titled **`Change Program`**, pre-filled with the program's current values. The editor also shows
`Use Arrow Keys / to set value. / Then SELECT.` (lines 7–9). The panel reports **no line highlight**
in the editor (`PDA_Highlight line_id = 255 / 0xFF`) — the field cursor is internal, so the driver
must track the active field itself.

**Field order (fixed):** `ON hour → ON minute → OFF hour → OFF minute → days`. For each field:

- **`LineUp` = +1, `LineDown` = −1** on that field's value (the screen echoes the new value on the
  next frame, so the driver can **closed-loop**: read the echoed value, step one key toward target,
  repeat).
- **`Select`** commits the current field and advances to the next.
- After the **last** field (days) is committed with `Select`, the program is **saved** and the panel
  returns to the detail page showing the new `Pgm N of M`. **There is no separate save opcode.**
- **`Back`** at any point abandons the edit.

Field value semantics:

- **Hour** is a single 12-hour-with-meridiem wheel: `… 11 AM, 12 PM, 1 PM, 2 PM …`; crossing 12
  flips AM/PM. There is **no separate AM/PM field** (simpler than the IAQ). Convert to/from the
  store's 24-hour value.
- **Minute** is a 0–59 wheel (wraps).
- **Days** is a wheel over the controller-allowed set only — observed `LineUp` order:
  `All Days → Weekends → Weekdays → Sun → Mon → Tue → Wed → Thu → Fri → Sat → …`. This is exactly the
  all/weekdays/weekends/single-day constraint the promotion checker (`ClassifyDaySelection`) already
  enforces — **no arbitrary multi-day** (so a promoted app schedule that isn't representable is
  rejected before we ever reach the panel).

Worked example from the capture (Add Pool Light `11:00 AM → 2:01 PM All Days`):

```
Select(Add Program)                     → New Program, ON 1:00 PM
LineDown ×2  (1PM→12PM→11AM)  Select    → ON hour = 11 AM, advance
Select                                   → ON minute = 00 (unchanged), advance
LineUp  (OFF 1PM→2PM)         Select    → OFF hour = 2 PM, advance
LineUp  (OFF 2:00→2:01)       Select    → OFF minute = 01, advance
Select                                   → days = All Days (unchanged) → SAVED
```

### Delete

`Select` **Delete Program** (row 10) on the detail page removes the program **immediately — there is
NO confirmation dialog** (contrast the IAQ, which pops a confirm dialog needing `0x01` Ok). The panel
returns to the detail page showing `No Programs`.

### Implementation (landed 2026-07-05)

`OneTouchDevice` now implements the shared `Capabilities::ControllerScheduleWriter` mixin
(`Create/Delete/EditControllerProgram`), driving the OneTouch **Navigator** + `m_KeyCommand_ToSend`
send path instead of the IAQ's touch commands. The `OneTouchDevice` already owned a Navigator, menu
model, and the read-path parser, so this slice added only the device-side actuation. The HTTP routes
+ dispatcher (`Create/Delete/EditControllerProgram` → `DispatchToCapable<ControllerScheduleWriter>`)
and the promotion/constraint checks were **already wired**, so once the OneTouch advertised the
capability the dispatcher reached it automatically.

- **Entry points** (`OneTouchDevice::{Create,Delete,Edit}ControllerProgram`): passive-guard
  (`!IsEmulationActive()` → `NotSupported`), fault-state guard, busy-guard (`GoalInProgress()` →
  `NotSupported`), and the `Scheduling::CheckControllerCandidate` feasibility gate for Create/Edit
  (→ `InvalidValue`; Delete rejects only an empty target). A validated goal is queued via
  `QueueScheduleWrite`; `GoalInProgress()` now includes the schedule-write goal so it and the other
  keypad goals are mutually exclusive on the single shared Navigator.
- **Service step** `ControllerScheduleWrite_ProcessStep` (runs 5th in `NormalOperation`), a
  screen-driven phase machine mirroring the spa-switch writer's shape:
  - **Create/Edit:** `ToProgramMenu` (Navigator → Program equipment list) `→ SelectEquipment`
    (scroll the list to the target row, cursor onto it, `Select`) `→ ChooseAction` (check the page shows
    the right equipment and, for Edit, the program being edited; then cursor onto the
    **Add** row for Create / **Change** row for Edit, `Select` → editor) `→ EnterEditor → SetOnHour →
    SetOnMinute → SetOffHour → SetOffMinute → SetDays` (each field closed-loop) `→ Verify` (re-parse
    the returned detail page via `ParseProgramDetailPage` and confirm target + on/off + days).
  - **Delete:** `ToProgramMenu → SelectEquipment → ChooseAction` (cursor onto the **Delete** row,
    `Select` — **immediate, no confirm**, so only once the page shows the requested program)
    `→ VerifyGone` (detail now shows `No Programs`, another program, or a lower `of M`).
- **Closed-loop field entry (not press-counting):** each field reads the current on-screen value
  (ON = line 3, OFF = line 4, days = line 5 — via `DisplayedTime` / `DisplayedDays`, which reuse the
  read-path `ParseProgramDetailLines` / `ParseDaysRow`), emits ONE `LineUp`/`LineDown` the shorter way
  round the wheel (hour mod-24, minute mod-60, days by `LineUp` toward the target), waits a frame for
  the echo, repeats until it matches, then `Select` to commit + advance. Robust to wheel direction,
  meridiem crossing, minute/day wrap, and pre-filled Edit values. The active field is tracked by the
  **phase progression** (each field's `Select` advances the phase) since the editor reports no field
  highlight. Every loop is bounded by `ONETOUCH_SCHEDULE_MAX_STEP` (per-field/list-scroll) and the
  whole goal by `ONETOUCH_SCHEDULE_STEP_LIMIT` (frame backstop) so a mis-detected page fails cleanly
  (`finish(false)`) rather than wedging `NormalOperation`.
- **Files:** `src/jandy/devices/onetouch_device.{h,cpp}` (the capability + phase machine + the
  `DisplayedTime`/`DisplayedDays` helpers + the `SetHighlightedLineForTest`/`PendingKeyCommandForTest`
  test seams); the capability-header comment in
  `src/jandy/devices/capabilities/controller_schedule_writer.h` was updated to note the OneTouch now
  implements it. No new `.cpp` (all in the existing device file) and no HTTP route/JSON change.
- **Tests:** `test/unit/devices/test_jandy_onetouch_schedule_write.cpp` drives the real phase machine
  frame by frame through the screen seams and asserts the emitted `KeyCommands` stream for Create
  (times + days), Delete (no confirm), Edit (steps only the changed field), the day-wheel stepping
  (All Days → Weekends → Weekdays), plus the request-gating (`NotSupported` when passive / busy,
  `InvalidValue` for a non-representable day selection or empty target).

Capture coverage is complete for a single-program add/change/delete on one equipment. **Deferred**
(not recorded, so not implemented): **multiple programs per equipment** (`Pgm N of M` > 1). Until the
paging key is recorded, the writer refuses unless the program on screen is the requested one.

`test/unit/devices/test_jandy_onetouch_program_menu.cpp` runs the reader and the writer against a
simulated panel that sends the recorded frames in the recorded order.
