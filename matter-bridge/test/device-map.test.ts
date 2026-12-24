import { strict as assert } from "node:assert";
import { test } from "node:test";

import {
  MatterKind,
  stateIsOn,
  mapDeviceKind,
  parseDevices,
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

test("mapDeviceKind maps buckets and chlorinator heuristic", () => {
  assert.equal(mapDeviceKind("heater", {}), MatterKind.Thermostat);
  assert.equal(mapDeviceKind("pump", {}), MatterKind.OnOffPlugInUnit);
  assert.equal(mapDeviceKind("auxillary", {}), MatterKind.OnOffPlugInUnit);
  assert.equal(
    mapDeviceKind("auxillary", { generating_percentage: 50 }),
    MatterKind.OnOffLevelChlorinator,
  );
});

// Payloads below follow the shapes GET /api/equipment returns.
const temperature = (celsius: number) => ({ celsius, fahrenheit: celsius * 1.8 + 32, last_updated: 1, stale: false });

test("parseDevices flattens buckets, maps state and skips id-less entries", () => {
  const devices = parseDevices({
    devices: {
      auxillaries: [
        { id: "a1", label: "Aux3", display_label: "Spillway", state: "On", body_of_water: "Shared" },
        { id: "a2", label: "AquaPure", state: "On", generating_percentage: 0 },
        { label: "no id - dropped", state: "On" },
      ],
      heaters: [{ id: "h1", label: "Spa Heat", state: "Heating", body_of_water: "Spa" }],
      pumps: [
        { id: "p1", label: "Filter Pump", state: "Running" },
        { id: "p2", label: "Absent Pump", state: "NotInstalled" },
      ],
    },
    temperatures: { pool: temperature(26), spa: temperature(37), pool_setpoint: temperature(28), spa_setpoint: temperature(38) },
    chemistry: { chlorinator: { pool_setpoint_percent: 75, spa_setpoint_percent: 10, setpoint_percent: 10 } },
  });
  const byId = Object.fromEntries(devices.map((d) => [d.uuid, d]));

  assert.deepEqual(Object.keys(byId), ["a1", "a2", "h1", "p1"]);
  assert.deepEqual(byId.a1, {
    uuid: "a1", label: "Spillway", bucket: "auxillary", kind: MatterKind.OnOffPlugInUnit, on: true, bodyOfWater: "Shared",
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
      devices: { auxillaries: [{ id: "a", generating_percentage: 0 }] },
      chemistry: { chlorinator },
    })[0]!.level;
  assert.equal(level({ pool_setpoint_percent: null, spa_setpoint_percent: null, setpoint_percent: 40 }), 40);
  assert.equal(level({ pool_setpoint_percent: null, spa_setpoint_percent: 20, setpoint_percent: 20 }), undefined);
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
