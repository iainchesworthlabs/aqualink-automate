import { strict as assert } from "node:assert";
import { test } from "node:test";

import { AqualinkClient } from "../src/aqualink-client.js";

interface Captured {
  url: string;
  method: string;
  headers: Record<string, string>;
  body?: string;
}

function makeFetch(captured: Captured[], response: { ok?: boolean; status?: number; json?: unknown }): typeof fetch {
  return (async (input: unknown, init?: { method?: string; headers?: Record<string, string>; body?: string }) => {
    captured.push({
      url: String(input),
      method: init?.method ?? "GET",
      headers: init?.headers ?? {},
      body: init?.body,
    });
    return {
      ok: response.ok ?? true,
      status: response.status ?? 200,
      json: async () => response.json ?? {},
    };
  }) as unknown as typeof fetch;
}

test("getButtons GETs /api/equipment/buttons and unwraps the list", async () => {
  const captured: Captured[] = [];
  const client = new AqualinkClient({
    apiUrl: "http://127.0.0.1:80/",
    fetchImpl: makeFetch(captured, { json: { buttons: [{ id: "a1", device_type: "Pump" }] } }),
  });

  assert.deepEqual(await client.getButtons(), [{ id: "a1", device_type: "Pump" }]);
  assert.equal(captured[0]!.url, "http://127.0.0.1:80/api/equipment/buttons");
  assert.equal(captured[0]!.method, "GET");
});

test("setButton skips the toggle when the device is already in the wanted state", async () => {
  const captured: Captured[] = [];
  const client = new AqualinkClient({ apiUrl: "http://h", fetchImpl: makeFetch(captured, { json: { status: "Running" } }) });

  assert.equal((await client.setButton("u", true, true)).ok, true);
  assert.deepEqual(captured.map((c) => c.method), ["GET"]);

  await client.setButton("u", false, true);
  assert.deepEqual(captured.map((c) => c.method), ["GET", "GET", "POST"]);

  await client.setButton("u", true, false); // the reported state is not to be trusted
  assert.deepEqual(captured.map((c) => c.method), ["GET", "GET", "POST", "POST"]);
});

test("usesHomeAssistantMqtt is true only when MQTT and discovery are on", async () => {
  const ask = (json: unknown, ok = true) =>
    new AqualinkClient({ apiUrl: "http://h", fetchImpl: makeFetch([], { ok, status: ok ? 200 : 403, json }) }).usesHomeAssistantMqtt();

  assert.equal(await ask({ enabled: true, home_assistant_enabled: true }), true);
  assert.equal(await ask({ enabled: true, home_assistant_enabled: false }), false);
  assert.equal(await ask({ enabled: false }), false);
  assert.equal(await ask({}, false), undefined);
});

test("setHeater names the heater, and commands carry the CSRF header", async () => {
  const captured: Captured[] = [];
  const client = new AqualinkClient({ apiUrl: "http://h", fetchImpl: makeFetch(captured, {}) });

  await client.setHeater("solar", true);
  assert.equal(captured[0]!.url, "http://h/api/equipment/heater");
  assert.deepEqual(JSON.parse(captured[0]!.body!), { body: "solar", enable: true });
  assert.ok(captured[0]!.headers["X-Requested-With"]);

  await client.setSpaMode(true);
  await client.setSpaMode(false);
  assert.equal(captured[1]!.url, "http://h/api/equipment/circulation");
  assert.deepEqual(captured.slice(1).map((c) => JSON.parse(c.body!)), [{ mode: "spa" }, { mode: "pool" }]);
});

test("toggleButton POSTs to the uuid path", async () => {
  const captured: Captured[] = [];
  const client = new AqualinkClient({
    apiUrl: "http://127.0.0.1:80",
    fetchImpl: makeFetch(captured, { ok: true, status: 200 }),
  });

  const outcome = await client.toggleButton("550e8400-e29b-41d4-a716-446655440000");
  assert.equal(outcome.ok, true);
  assert.equal(outcome.status, 200);
  assert.equal(
    captured[0]!.url,
    "http://127.0.0.1:80/api/equipment/buttons/550e8400-e29b-41d4-a716-446655440000",
  );
  assert.equal(captured[0]!.method, "POST");
});

test("setSetpoints sends Celsius body", async () => {
  const captured: Captured[] = [];
  const client = new AqualinkClient({
    apiUrl: "http://127.0.0.1:80",
    fetchImpl: makeFetch(captured, { ok: true, status: 200 }),
  });

  await client.setSetpoints({ pool: 26, spa: 38 });
  assert.equal(captured[0]!.url, "http://127.0.0.1:80/api/equipment/setpoints");
  assert.equal(captured[0]!.method, "POST");
  assert.deepEqual(JSON.parse(captured[0]!.body!), { pool: 26, spa: 38 });
});

test("setChlorinator sends percentage/boost body", async () => {
  const captured: Captured[] = [];
  const client = new AqualinkClient({
    apiUrl: "http://127.0.0.1:80",
    fetchImpl: makeFetch(captured, { ok: true, status: 200 }),
  });

  await client.setChlorinator({ percentage: 75, boost: true });
  assert.deepEqual(JSON.parse(captured[0]!.body!), { percentage: 75, boost: true });
});

test("a bearer token is attached when configured", async () => {
  const captured: Captured[] = [];
  const client = new AqualinkClient({
    apiUrl: "http://127.0.0.1:80",
    token: "s3cr3t",
    fetchImpl: makeFetch(captured, { json: {} }),
  });

  await client.getEquipment();
  assert.equal(captured[0]!.headers.Authorization, "Bearer s3cr3t");
});

test("isReady reflects API reachability", async () => {
  const okClient = new AqualinkClient({
    apiUrl: "http://127.0.0.1:80",
    fetchImpl: makeFetch([], { ok: true, status: 200, json: {} }),
  });
  assert.equal(await okClient.isReady(), true);

  const failFetch = (async () => {
    throw new Error("ECONNREFUSED");
  }) as unknown as typeof fetch;
  const downClient = new AqualinkClient({ apiUrl: "http://127.0.0.1:80", fetchImpl: failFetch });
  assert.equal(await downClient.isReady(), false);
});
