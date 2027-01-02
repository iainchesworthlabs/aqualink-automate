import { strict as assert } from "node:assert";
import { test } from "node:test";

import {
  MatterKind,
  stateIsOn,
  mapDeviceKind,
  parseDevices,
  parseStateSensors,
  parseTemperatureSensors,
  heaterBody,
  hiddenDeviceIds,
  levelToPercent,
  percentToLevel,
} from "../src/device-map.js";

test("stateIsOn treats active enum names as on", () => {
  for (const s of ["On", "on", "Running", "Heating", "Enabled", "Generating"]) {
    assert.equal(stateIsOn(s), true, `${s} should be on`);
  }
  for (const s of ["Off", "off", "NotRunning", "Unknown", "", undefined]) {
    assert.equal(stateIsOn(s as string | undefined), false, `${s} should be off`);
  }
});

test("mapDeviceKind maps the buckets", () => {
  assert.equal(mapDeviceKind("heater"), MatterKind.Thermostat);
  assert.equal(mapDeviceKind("pump"), MatterKind.OnOffPlugInUnit);
  assert.equal(mapDeviceKind("auxillary"), MatterKind.OnOffPlugInUnit);
  assert.equal(mapDeviceKind("chlorinator"), MatterKind.OnOffLevelChlorinator);
});

// Payloads below follow the shapes GET /api/equipment returns.
const temperature = (celsius: number) => ({ celsius, fahrenheit: celsius * 1.8 + 32, last_updated: 1, stale: false });

test("parseDevices flattens buckets, maps state and skips id-less entries", () => {
  const devices = parseDevices({
    devices: {
      auxillaries: [
        { id: "a1", label: "Aux3", display_label: "Spillway", state: "On", body_of_water: "Shared" },
        { label: "no id - dropped", state: "On" },
      ],
      chlorinators: [{ id: "a2", label: "AquaPure", state: "On" }],
      heaters: [{ id: "h1", label: "Spa Heat", state: "Heating", body_of_water: "Spa" }],
      pumps: [
        { id: "p1", label: "Filter Pump", state: "Running" },
        { id: "p2", label: "Absent Pump", state: "NotInstalled" },
      ],
    },
    temperatures: { pool: temperature(26), spa: temperature(37), pool_setpoint: temperature(28), spa_setpoint: temperature(38) },
    chemistry: { chlorinator: { pool_setpoint_percent: 75, spa_setpoint_percent: 10, setpoint_percent: 10 } },
    configuration: { matter_sensors: ["chlorinator"] },
  });
  const byId = Object.fromEntries(devices.map((d) => [d.uuid, d]));

  assert.deepEqual(Object.keys(byId), ["a1", "a2", "boost-a2", "h1", "p1"]);
  assert.deepEqual(byId.a1, {
    uuid: "a1", label: "Spillway", bucket: "auxillary", kind: MatterKind.OnOffPlugInUnit, switches: "button", on: true, bodyOfWater: "Shared",
  });
  assert.equal(byId.a2!.kind, MatterKind.OnOffLevelChlorinator);
  assert.equal(byId.a2!.level, 75); // the pool target, not the momentary output
  assert.deepEqual(byId.h1, {
    uuid: "h1", label: "Spa Heat", bucket: "heater", kind: MatterKind.Thermostat, on: true, bodyOfWater: "Spa",
    heaterBody: "spa", celsius: 37, setpointCelsius: 38,
  });
  assert.equal(byId.p1!.on, true);
});

test("the active target stands in for the pool target only when no target was read", () => {
  const level = (chlorinator: object) =>
    parseDevices({
      devices: { chlorinators: [{ id: "a" }] },
      configuration: { matter_sensors: ["chlorinator"] },
      chemistry: { chlorinator },
    })[0]!.level;
  assert.equal(level({ pool_setpoint_percent: null, spa_setpoint_percent: null, setpoint_percent: 40 }), 40);
  assert.equal(level({ pool_setpoint_percent: null, spa_setpoint_percent: 20, setpoint_percent: 20 }), undefined);
});

test("a pool and spa system adds spa mode, chlorinator boost and a spa output", () => {
  const snapshot = {
    configuration: { bodies: [{ id: "Pool", is_active: false }, { id: "Spa", is_active: true }], matter_sensors: ["chlorinator"] },
    chemistry: { chlorinator: { pool_setpoint_percent: 60, spa_setpoint_percent: 15 } },
    devices: { chlorinators: [{ id: "swg", label: "AquaPure", boost_mode: "Boost" }] },
  };
  const summary = parseDevices(snapshot).map((d) => [d.uuid, d.label, d.switches ?? d.outputBody, d.level ?? d.on]);
  assert.deepEqual(summary, [
    ["swg", "AquaPure", "pool", 60],
    ["boost-swg", "AquaPure Boost", "boost", true],
    ["spa-swg", "AquaPure Spa", "spa", 15],
    ["spa-mode", "Spa Mode", "spaMode", true],
  ]);

  const poolOnly = { ...snapshot, configuration: { bodies: [{ id: "Pool", is_active: true }], matter_sensors: ["chlorinator"] } };
  assert.deepEqual(parseDevices(poolOnly).map((d) => d.uuid), ["swg", "boost-swg"]);

  // Off by default: "turn everything off" in a home app must not stop the chlorine.
  const notSelected = { ...snapshot, configuration: { bodies: snapshot.configuration.bodies, matter_sensors: [] } };
  assert.deepEqual(parseDevices(notSelected).map((d) => d.uuid), ["spa-mode"]);
});

test("colour-light controllers are hidden, because the API refuses their commands", () => {
  const hidden = hiddenDeviceIds([
    { id: "light", device_type: "Light" },
    { id: "relay", device_type: "Auxillary" },
  ]);
  const devices = parseDevices({ devices: { auxillaries: [{ id: "light" }, { id: "relay" }] } }, hidden);
  assert.deepEqual(devices.map((d) => d.uuid), ["relay"]);
});

test("heaterBody matches the web UI's rules", () => {
  assert.equal(heaterBody("Solar Heat"), "solar");
  assert.equal(heaterBody("Spa Heat"), "spa");
  assert.equal(heaterBody("Pool Heat"), "pool");
  assert.equal(heaterBody("Heat Pump"), undefined);
});

test("parseDevices tolerates missing and null buckets", () => {
  assert.deepEqual(parseDevices({}), []);
  assert.deepEqual(parseDevices({ devices: { auxillaries: null, heaters: null, pumps: null } }), []);
});

test("parseTemperatureSensors reads the serialised temperature objects", () => {
  assert.deepEqual(parseTemperatureSensors({ pool: temperature(26.5), spa: null, air: temperature(22) }), [
    { id: "pool", label: "Pool Temperature", celsius: 26.5 },
    { id: "air", label: "Air Temperature", celsius: 22 },
  ]);
  assert.deepEqual(parseTemperatureSensors(undefined), []);
});

test("every whole percentage survives the trip through a Matter level", () => {
  for (let percent = 1; percent <= 100; percent++) assert.equal(levelToPercent(percentToLevel(percent)), percent);
  assert.equal(percentToLevel(100), 254);
});

test("parseStateSensors gives only the selected sensors, and only problems count as a pool problem", () => {
  const configuration = { freeze_protection_active: null, equipment_mode: "TimeOut", heater_cooldown: false };
  assert.deepEqual(parseStateSensors({ configuration }, undefined), []); // also an older app, which sends no selection
  assert.deepEqual(parseStateSensors({}, undefined), []);

  const matter_sensors = ["heater_cooldown", "service_mode", "pool_problem", "freeze_protection", "not_known"];
  const states = (alerts: string[]) =>
    Object.fromEntries(parseStateSensors({ configuration: { ...configuration, matter_sensors } }, alerts).map((s) => [s.id, s.active]));
  const others = { freeze_protection: undefined, service_mode: true, heater_cooldown: false };
  assert.deepEqual(states(["service_mode", "temperature_stale"]), { ...others, pool_problem: false });
  assert.deepEqual(states(["temperature_stale", "chlorinator_fault"]), { ...others, pool_problem: true });
  assert.deepEqual(states(["heater_fault"]), { ...others, pool_problem: true });
  assert.deepEqual(states(["spa_not_warming"]), { ...others, pool_problem: true });
});
