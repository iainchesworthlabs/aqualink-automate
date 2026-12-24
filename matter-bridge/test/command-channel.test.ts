import { strict as assert } from "node:assert";
import { test } from "node:test";

import { CommandChannel } from "../src/command-channel.js";

const OK = { ok: true, status: 200 };
const BUSY = { ok: false, status: 409 };
const settle = (ms = 10) => new Promise((resolve) => setTimeout(resolve, ms));

test("a busy controller is retried, then the command goes through", async () => {
  const replies = [BUSY, BUSY, OK];
  let sent = 0;
  const channel = new CommandChannel<boolean>({
    initial: false,
    busyRetryMs: 1,
    send: async () => replies[sent++]!,
    onRejected: () => assert.fail("must not be rejected"),
  });
  channel.request(true);
  await settle(30);
  assert.equal(sent, 3);
  assert.equal(channel.value, true);
});

test("a command that gets no answer is not sent again", async () => {
  let sent = 0;
  const rejected: Array<[boolean, number]> = [];
  const channel = new CommandChannel<boolean>({
    initial: false,
    send: async () => {
      sent++;
      throw new Error("timeout");
    },
    onRejected: (value, status) => void rejected.push([value, status]),
  });
  channel.request(true);
  await settle();
  assert.equal(sent, 1);
  assert.deepEqual(rejected, [[false, 0]]);
  assert.equal(channel.value, false);
});

test("on then off while the first command is in flight sends both, in order", async () => {
  const sent: boolean[] = [];
  const channel = new CommandChannel<boolean>({
    initial: false,
    send: async (value) => {
      sent.push(value);
      await settle(5);
      return OK;
    },
    onRejected: () => {},
  });
  channel.request(true);
  await settle(1);
  channel.request(false);
  await settle(30);
  assert.deepEqual(sent, [true, false]);
});

test("a report that disagrees is adopted once the settle time ends", async () => {
  const channel = new CommandChannel<boolean>({ initial: false, settleMs: 20, send: async () => OK, onRejected: () => {} });
  channel.request(true);
  await settle(5);
  assert.equal(channel.observe(false), true);
  await settle(25);
  assert.equal(channel.observe(false), false);
});

test("a report within the panel's rounding confirms the request", async () => {
  const channel = new CommandChannel<number>({
    initial: 28,
    confirms: (a, b) => Math.abs(a - b) < 0.6,
    send: async () => OK,
    onRejected: () => {},
  });
  channel.request(30);
  await settle(5);
  assert.equal(channel.observe(29.5), 29.5);
  assert.equal(channel.observe(28), 28); // confirmed, so later reports are trusted at once
});
