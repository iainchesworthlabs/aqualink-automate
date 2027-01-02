/**
 * Runs the real matter.js endpoints offline: a controller command is an `act()` on the
 * endpoint, and the aqualink API is a recorder. No network is used.
 */
import { strict as assert } from "node:assert";
import { mkdtempSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { after, before, beforeEach, test } from "node:test";

import { Environment, ServerNode } from "@matter/main";
import { MdnsService } from "@matter/main/protocol";
import { Thermostat } from "@matter/main/clusters";

import type { AqualinkClient } from "../src/aqualink-client.js";
import { MatterBridge } from "../src/bridge.js";
import type { BridgeConfig } from "../src/config.js";
import { type EquipmentSnapshot, parseDevices, parseStateSensors, parseTemperatureSensors, percentToLevel } from "../src/device-map.js";

type Call = [name: string, ...args: unknown[]];

const storagePath = mkdtempSync(join(tmpdir(), "matter-bridge-test-"));
const calls: Call[] = [];
let status = 200;

const record = (name: string) => async (...args: unknown[]) => {
  calls.push([name, ...args]);
  return { ok: status === 200, status };
};
const client = {
  setButton: record("button"),
  setSetpoints: record("setpoints"),
  setHeater: record("heater"),
  setChlorinator: record("chlorinator"),
  setSpaMode: record("spaMode"),
} as unknown as AqualinkClient;

const config: BridgeConfig = {
  apiUrl: "http://127.0.0.1:80",
  apiToken: undefined,
  passcode: 34567821,
  discriminator: 1234,
  matterPort: 5540,
  storagePath,
  statusPort: 8099,
  vendorId: 0xfff1,
  productId: 0x8000,
  vendorName: "Test",
  productName: "Pool Bridge",
  uniqueId: "aqualink-bridge-00000000-0000-0000-0000-000000000001",
};

/** The shape GET /api/equipment returns (webroute_equipment.cpp, json_equipment.cpp). */
function snapshot(over: { aux?: string; heater?: string; poolOutput?: number } = {}): EquipmentSnapshot {
  const t = (celsius: number) => ({ celsius, fahrenheit: celsius * 1.8 + 32, last_updated: 1, stale: false });
  return {
    temperatures: { pool: t(26.5), spa: null, air: t(21), pool_setpoint: t(29), spa_setpoint: t(38) },
    chemistry: { chlorinator: { pool_setpoint_percent: over.poolOutput ?? 50, spa_setpoint_percent: 20 } },
    configuration: { bodies: [{ id: "Pool", is_active: true }, { id: "Spa", is_active: false }], matter_sensors: ["chlorinator"] },
    devices: {
      auxillaries: [
        { id: "aux1", label: "Aux1", display_label: "Waterfall", state: over.aux ?? "Off" },
      ],
      chlorinators: [{ id: "a4f5c2e1-9b3d-5f8a-bc12-7e0d1a2b3c4d", label: "AquaPure", state: "On" }],
      heaters: [
        { id: "heat1", label: "Pool Heat", state: over.heater ?? "Off", body_of_water: "Pool" },
        { id: "heat2", label: "Spa Heat", state: "Enabled", body_of_water: "Spa" },
      ],
      pumps: null,
    },
  };
}

let bridge: MatterBridge;
// The endpoints are private to the bridge; the tests play the controller's part on them.
const endpoint = (id: string): any => (bridge as any).handles.get(id)?.endpoint;
const settle = (ms = 30) => new Promise((resolve) => setTimeout(resolve, ms));
const SLIDER = 650; // longer than the bridge's slider debounce

async function startBridge(): Promise<MatterBridge> {
  // A stand-in for the mDNS sockets. Closing a node drops it, so each start sets it again.
  Environment.default.set(MdnsService, { construction: Promise.resolve(), close: async () => {} } as unknown as MdnsService);
  const started = new MatterBridge(config, client);
  await started.start();
  return started;
}

before(() => {
  // These tests need no commissioning, so the node never goes online.
  ServerNode.prototype.start = async () => {};
});

beforeEach(async () => {
  await bridge?.stop();
  rmSync(storagePath, { recursive: true, force: true });
  calls.length = 0;
  status = 200;
  bridge = await startBridge();
  await bridge.syncDevices(parseDevices(snapshot()));
});

after(async () => {
  await bridge.stop();
  rmSync(storagePath, { recursive: true, force: true });
});

test("a thermostat shows the water temperature, setpoint and mode of its own body", () => {
  const pool = endpoint("heat1").state.thermostat;
  assert.equal(pool.localTemperature, 2650);
  assert.equal(pool.occupiedHeatingSetpoint, 2900);
  assert.equal(pool.systemMode, Thermostat.SystemMode.Off);

  const spa = endpoint("heat2").state.thermostat;
  assert.equal(spa.localTemperature, null);
  assert.equal(spa.occupiedHeatingSetpoint, 3800); // above the 30 °C spec-default limit
  assert.equal(spa.systemMode, Thermostat.SystemMode.Heat);
});

test("a thermostat follows later readings without sending a command", async () => {
  const next = snapshot({ heater: "Heating" });
  next.temperatures!.pool = { celsius: 27 };
  next.temperatures!.pool_setpoint = { celsius: 30 };
  await bridge.syncDevices(parseDevices(next));
  await settle(SLIDER);

  const pool = endpoint("heat1").state.thermostat;
  assert.equal(pool.localTemperature, 2700);
  assert.equal(pool.occupiedHeatingSetpoint, 3000);
  assert.equal(pool.systemMode, Thermostat.SystemMode.Heat);
  assert.deepEqual(calls, []);
});

test("a thermostat shows the last water temperature after a restart, and sends no command for it", async () => {
  const spa = () => endpoint("heat2").state.thermostat.localTemperature;
  assert.equal(spa(), null); // never measured

  const running = snapshot();
  running.temperatures!.spa = { celsius: 36.5 };
  await bridge.syncDevices(parseDevices(running));
  await bridge.syncDevices(parseDevices(snapshot()));
  assert.equal(spa(), 3650);

  await bridge.stop();
  bridge = await startBridge();
  await bridge.syncDevices(parseDevices(snapshot()));
  await settle(SLIDER);
  assert.equal(spa(), 3650);
  assert.deepEqual(parseTemperatureSensors(snapshot().temperatures).map((s) => s.id), ["pool", "air"]); // not a reading
  assert.deepEqual(calls, []);
});

test("thermostat mode and setpoint changes reach the matching heater", async () => {
  await endpoint("heat2").set({ thermostat: { systemMode: Thermostat.SystemMode.Off, occupiedHeatingSetpoint: 3850 } });
  await settle(SLIDER);
  assert.deepEqual(
    calls.sort((a, b) => a[0].localeCompare(b[0])),
    [
      ["heater", "spa", false],
      ["setpoints", { spa: 38.5 }],
    ],
  );
});

test("on followed at once by off sends both commands", async () => {
  await endpoint("aux1").act((a: any) => a.onOff.on());
  await settle();
  await endpoint("aux1").act((a: any) => a.onOff.off());
  await settle();
  assert.deepEqual(calls, [
    ["button", "aux1", true, true],
    ["button", "aux1", false, false], // the reported state is not trusted yet
  ]);
});

test("an out-of-date report does not undo a command", async () => {
  await endpoint("aux1").act((a: any) => a.onOff.on());
  await settle();
  await bridge.syncDevices(parseDevices(snapshot({ aux: "Off" })));
  assert.equal(endpoint("aux1").state.onOff.onOff, true);
  assert.equal(calls.length, 1);
});

test("a refused command restores the real state", async () => {
  status = 503;
  await endpoint("aux1").act((a: any) => a.onOff.on());
  await settle();
  assert.equal(endpoint("aux1").state.onOff.onOff, false);
  assert.equal(calls.length, 1);
});

test("the chlorinator level is the output target as a share of full scale", () => {
  const { onOff, levelControl } = endpoint("a4f5c2e1-9b3d-5f8a-bc12-7e0d1a2b3c4d").state;
  assert.equal(onOff.onOff, true);
  assert.equal(levelControl.currentLevel, 127);
});

test("chlorinator off sends 0 and on restores the previous output", async () => {
  await endpoint("a4f5c2e1-9b3d-5f8a-bc12-7e0d1a2b3c4d").act((a: any) => a.onOff.off());
  await settle(SLIDER);
  await bridge.syncDevices(parseDevices(snapshot({ poolOutput: 0 })));
  await endpoint("a4f5c2e1-9b3d-5f8a-bc12-7e0d1a2b3c4d").act((a: any) => a.onOff.on());
  await settle(SLIDER);
  assert.deepEqual(calls, [
    ["chlorinator", { percentage: 0, body: "pool" }],
    ["chlorinator", { percentage: 50, body: "pool" }],
  ]);
});

test("spa mode, boost and the spa output each send their own command", async () => {
  // Real ids are 36 characters long: the shortened endpoint ids must still differ.
  await endpoint("spa-mode").act((a: any) => a.onOff.on());
  await endpoint("boost-a4f5c2e1-9b3d-5f8a-bc12-7e0d1a2b3c4d").act((a: any) => a.onOff.on());
  await endpoint("spa-a4f5c2e1-9b3d-5f8a-bc12-7e0d1a2b3c4d").set({ levelControl: { currentLevel: percentToLevel(35) } });
  await settle(SLIDER);
  assert.deepEqual(calls, [
    ["spaMode", true],
    ["chlorinator", { boost: true }],
    ["chlorinator", { percentage: 35, body: "spa" }],
  ]);
});

test("a moving chlorinator slider sends only the last value", async () => {
  for (const percent of [60, 70, 80]) {
    await endpoint("a4f5c2e1-9b3d-5f8a-bc12-7e0d1a2b3c4d").set({ levelControl: { currentLevel: percentToLevel(percent) } });
  }
  await settle(SLIDER);
  assert.deepEqual(calls, [["chlorinator", { percentage: 80, body: "pool" }]]);
});

test("switching on a chlorinator with no known output is refused, not guessed", async () => {
  await bridge.stop();
  rmSync(storagePath, { recursive: true, force: true });
  bridge = await startBridge();
  await bridge.syncDevices(parseDevices(snapshot({ poolOutput: 0 })));
  await endpoint("a4f5c2e1-9b3d-5f8a-bc12-7e0d1a2b3c4d").act((a: any) => a.onOff.on());
  await settle(SLIDER);
  assert.deepEqual(calls, []);
  assert.equal(endpoint("a4f5c2e1-9b3d-5f8a-bc12-7e0d1a2b3c4d").state.onOff.onOff, false);
});

test("an absent device is unreachable at once and removed later", async (t) => {
  const without = snapshot();
  without.devices!.auxillaries = without.devices!.auxillaries!.filter((d) => d.id !== "aux1");
  const waterfall = endpoint("aux1");

  await bridge.syncDevices(parseDevices(without));
  assert.equal(waterfall.state.bridgedDeviceBasicInformation.reachable, false);

  const now = Date.now();
  t.mock.method(Date, "now", () => now + 5 * 60_000);
  await bridge.syncDevices(parseDevices(without));
  assert.equal(endpoint("aux1"), undefined);
});

test("a deselected chlorinator goes away at once, but stays for some time if the app stops listing it", async () => {
  const ids = ["", "boost-", "spa-"].map((prefix) => `${prefix}a4f5c2e1-9b3d-5f8a-bc12-7e0d1a2b3c4d`);
  const without = snapshot();
  without.devices!.chlorinators = null;
  await bridge.syncDevices(parseDevices(without), true);
  for (const id of ids) assert.equal(endpoint(id).state.bridgedDeviceBasicInformation.reachable, false);

  await bridge.syncDevices(parseDevices(without), false);
  for (const id of ids) assert.equal(endpoint(id), undefined);
  assert.notEqual(endpoint("aux1"), undefined);
});

test("devices and sensors are unreachable while the API is down, then recover", async () => {
  const info = () => endpoint("aux1").state.bridgedDeviceBasicInformation;
  assert.equal(info().nodeLabel, "Waterfall");
  await bridge.syncTemperatures(parseTemperatureSensors(snapshot().temperatures));
  const sensor = (bridge as any).tempEndpoints.get("pool");
  assert.equal(sensor.state.temperatureMeasurement.measuredValue, 2650);

  await bridge.markUnreachable();
  assert.equal(info().reachable, false);
  assert.equal(sensor.state.bridgedDeviceBasicInformation.reachable, false);

  await bridge.syncDevices(parseDevices(snapshot()));
  await bridge.syncTemperatures(parseTemperatureSensors(snapshot().temperatures));
  assert.equal(info().reachable, true);
  assert.equal(sensor.state.bridgedDeviceBasicInformation.reachable, true);
});

test("an optional sensor is an open contact while its state is active, and goes away when deselected", async () => {
  const sensor = (id: string): any => (bridge as any).stateEndpoints.get(id);
  const sync = (configuration: EquipmentSnapshot["configuration"], alerts?: string[]) =>
    bridge.syncStateSensors(parseStateSensors({ configuration }, alerts));

  await sync({ freeze_protection_active: true });
  assert.equal(sensor("freeze_protection"), undefined); // off by default

  const matter_sensors = ["freeze_protection", "pool_problem"];
  await sync({ matter_sensors, freeze_protection_active: false }, ["salt_low"]);
  assert.equal(sensor("freeze_protection").state.booleanState.stateValue, true);
  assert.equal(sensor("pool_problem").state.booleanState.stateValue, false);

  await sync({ matter_sensors, freeze_protection_active: true }, []);
  assert.equal(sensor("freeze_protection").state.booleanState.stateValue, false);
  assert.equal(sensor("pool_problem").state.booleanState.stateValue, true);

  await sync({ matter_sensors, freeze_protection_active: null }, []);
  assert.equal(sensor("freeze_protection").state.bridgedDeviceBasicInformation.reachable, false);
  await sync({ matter_sensors, freeze_protection_active: false }, []);
  assert.equal(sensor("freeze_protection").state.bridgedDeviceBasicInformation.reachable, true);
  await bridge.markUnreachable();
  assert.equal(sensor("pool_problem").state.bridgedDeviceBasicInformation.reachable, false);

  const number = sensor("pool_problem").number;
  await sync({ matter_sensors: [] });
  assert.equal(sensor("pool_problem"), undefined);
  await sync({ matter_sensors: ["pool_problem"] }, []);
  assert.equal(sensor("pool_problem").number, number); // the same accessory to a home app
});
