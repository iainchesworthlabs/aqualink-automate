# Schedules — design philosophy (two tiers, one view)

*For contributors. This page gives the design of the schedules, and the reasons for it.*

There are **two tiers** of schedule. The Schedules view shows them together in one timeline.
Each tier has different advantages, and a schedule can move from one tier to the other.

## Tier 1 — Controller schedules (the resilient baseline)

These are the built-in programs of the controller (Program Groups A and B). Use them for
the equipment that must always operate, such as the filter pump and the heaters. They
operate also when the app, the network, or the MQTT broker does not.

The app **reads** them from the Program pages (iAQ and OneTouch, see
[iaq_schedule_protocol.md](iaq_schedule_protocol.md)). It will also **edit** them, and
**promote** app schedules to them.

The hardware has these limits:

| Aspect | Controller capability (owner manual §6.4, §6.11–6.13) |
|---|---|
| Action | On and off for one equipment item only. No setpoints, percentages, or modes. |
| Days | **All days, weekdays, weekends, or one day.** Other combinations are not possible. |
| Time | The panel shows 12-hour time (AM/PM). On and off times are in full minutes. |
| Programs for each device | More than one is possible ("PGM 1 of 3"). |
| Program Groups | Two groups, **A and B**. Only one is active. Each group can have a **label**. |
| Automatic change of group | Optional. A start date (`mm/dd`) for each group changes the active group by season. |
| Variable-speed pumps | The speed programs are inside the filter-pump program. The app does not use them yet. |

The app can read only the programs of the **active** group. To read the other group, it
must change the active group, and this changes the operation of the controller. The app thus
shows the active group, and tells you that the other group exists.

## Tier 2 — App schedules (rich / exotic)

`SchedulerService` (`--schedules-file`, `/api/schedules`) sends `ICommandDispatcher` actions.
This tier is for schedules that the controller cannot do:

- one-time dates
- times that depend on sunrise or sunset
- readings that go across a threshold
- conditions on readings
- all combinations of days
- actions other than on and off: setpoints, chlorinator percentage and boost, heaters, and
  circulation mode (see `Scheduling::ActionType`)
- a scene, which is a sequence of actions.

The limits of the controller do **not** apply to app schedules. They apply only when you
promote one.

## Moving between tiers

**Promote (app → controller).** The schedule then operates also when the app does not. This
is possible only if the schedule obeys the limits of the controller: one equipment item, on
and off only, a permitted selection of days, and a free program slot.

The UI shows which app schedules you can promote. If you cannot promote a schedule, it
gives the reason. Example: the controller cannot store "Mon+Wed+Fri".

These functions in `src/core/scheduling/promotion_constraints.h` do the check, and return
codes that the UI translates:

- `Scheduling::CheckControllerCandidate`
- `ClassifyDaySelection`
- `IsControllerRepresentableAction`.

They examine one on-off period. `BuildPromotionCandidate` makes this period from an "on"
schedule and an "off" schedule.

The two app schedules stay active until the controller lists the program. Then
`ScheduleHandover` removes them. You can promote only weekly schedules with one action and no
conditions, because the controller has no equivalent for the others.

**Adopt (controller → app).** This moves a controller program to the app, where more
functions are available. You can then promote it again. `SplitProgram` makes the "on" and
"off" schedules. The app deletes the program from the controller only after it saves the two
schedules. If a program continues after midnight, the app sets the "off" time on the next day.
This is an assumption, because no capture shows such a program for one day.

## Filtration runs

The controller starts and stops the filter pump, and the app corrects it between these times. The
user marks a filter pump program as a filtration run. The app does not store its own times: it uses
the program in `ControllerScheduleStore`. A program of a group that is not active thus does nothing.

`Scheduling::FiltrationKeeper` follows the pump each second. When the pump stops in a run, it
decides who did it:

| Sign | Decision |
|---|---|
| The app sent a command to switch the pump off, not more than 15 minutes before | A person. The pump stays off until the next run. |
| The panel showed "Pump will remain on during heater cool down." on an iAqualink or a OneTouch, not more than 15 minutes before | A person, at a controller of the panel. The pump stays off until the next run. |
| No pool heat or solar heat is enabled, and no program of a heater has just started or ended | A person. This includes "All Off". |
| A heater cooldown or a check of the water temperature was in progress (`DataHub::PanelActivity`) | The panel |
| A heater changed at the time of one of its programs, not more than 3 minutes before | The panel |
| All other stops | A person |

After a stop by the panel, the app waits 60 seconds and switches the pump on. There is a maximum of
six commands in each run, and none for a stop in the last 10 minutes, because the clock of the panel
can be wrong. If the app switched the pump on and it is still on 10 minutes after the end of the
program, the app switches it off one time. It does not do this if a heater operates, in spa mode, if
a different pump program is active, or if a person switched the pump on with the app.

The controller gives its programs no identity, so a mark contains the device, the days, and the
times. `SchedulerService` keeps the marks in the schedules file. A version of the app that does not
know them keeps them in the file.

On an RS-8 Combo REV T, the panel sent the cooldown message when a person switched the pump off in the
iAqualink app (2 January 2027). It did not send it when it stopped the pump by itself (30 December
2026). On the training emulator (RS-8 Combo, T.0.1), only the OneTouch with the press showed the message,
for about 5 seconds. A command from the Serial Adapter gave no message.

In spa mode the panel has other messages, and the app does not use them. "Spa will remain on during
heater cool down" is the answer to a press on Spa: on the emulator, the filter pump came back for the
pool after the cooldown if it was on before the spa. "Pump will remain on while spa is on" is the
answer to a press on the filter pump, which then does not stop.

The history of an RS-8 Combo REV T shows why this is necessary: in December 2026, a program of 4 hours
gave between 1 hour 35 minutes and 3 hours 5 minutes of filtration.

## The unified view

The Schedules view (list and 24-hour timeline) shows the two tiers. Each row has a label for
its tier, and the view shows conflicts between all the schedules. The controller rows come
from `/api/controller/schedules` (`{status, schedules[]}`), and the app rows from
`/api/schedules`.

## Roadmap

1. **Read the controller schedules** into `ControllerScheduleStore`, with the program group
   and the limits on days. *(Done for iAQ and OneTouch, at startup and on request. OneTouch gives
   only the first program of each equipment item. To read the others, a capture is necessary.)*
2. Show the tier, source, and group in the view, and the conflicts between tiers.
3. **Promote** from the app to the controller. *(Done.)*
4. **Adopt** from the controller to the app. *(Done.)* Read and show the automatic change of
   group and the labels. Add the speed programs of variable-speed pumps.
