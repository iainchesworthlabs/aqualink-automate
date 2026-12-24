/**
 * Serialises one controllable value (a switch, a setpoint, an output level) between a
 * Matter controller and the aqualink-automate command API.
 *
 * The API accepts a command long before the panel reports the result, so for a while the
 * reported value is older than the requested one. A channel tracks the value the endpoint
 * should show, sends one command at a time, and ignores out-of-date reports until the
 * panel catches up or the settle time ends.
 *
 * Free of any matter.js import so it can be unit-tested in isolation.
 */

import type { CommandOutcome } from "./aqualink-client.js";

/** HTTP 409: a capable controller exists but is still applying an earlier command. */
const STATUS_BUSY = 409;

const sleep = (ms: number): Promise<void> => new Promise((resolve) => setTimeout(resolve, ms));

export interface CommandChannelOptions<T> {
  /** The value currently shown on the endpoint. */
  initial: T;
  /**
   * Send one command. `settled` is false while an earlier command may not yet be
   * reflected in the API, so the implementation must not trust the reported state.
   */
  send: (value: T, settled: boolean) => Promise<CommandOutcome>;
  /** Restore the endpoint to `value` after a command was refused. */
  onRejected: (value: T, status: number) => Promise<void> | void;
  /** Whether a change on the endpoint is only an echo of the value already shown. */
  equals?: (a: T, b: T) => boolean;
  /** Whether a report confirms the requested value, allowing for the panel's rounding. */
  confirms?: (reported: T, wanted: T) => boolean;
  /** Wait this long for further changes before sending (sliders). */
  debounceMs?: number;
  /** How long to prefer the requested value over a report that disagrees with it. */
  settleMs?: number;
  busyRetryMs?: number;
  busyRetries?: number;
}

export class CommandChannel<T> {
  /** The value the endpoint should show. */
  private target: T;
  /** The last value the API reported or accepted. */
  private accepted: T;
  private settleUntil = 0;
  private running = false;

  constructor(private readonly opts: CommandChannelOptions<T>) {
    this.target = opts.initial;
    this.accepted = opts.initial;
  }

  /** The value the endpoint should show. */
  get value(): T {
    return this.target;
  }

  private equal(a: T, b: T): boolean {
    return this.opts.equals ? this.opts.equals(a, b) : a === b;
  }

  /** A controller changed the endpoint. A change to the value already shown is an echo. */
  request(value: T): void {
    if (this.equal(value, this.target)) return;
    this.target = value;
    if (this.running) return;
    this.run().catch((err: unknown) => console.warn(`[matter-bridge] command failed: ${String(err)}`));
  }

  /** The API reported a value. Returns the value the endpoint should show. */
  observe(value: T): T {
    if (this.running) return this.target;
    const confirmed = this.opts.confirms?.(value, this.target) ?? this.equal(value, this.target);
    if (Date.now() < this.settleUntil && !confirmed) return this.target;
    this.settleUntil = 0;
    this.accepted = value;
    this.target = value;
    return value;
  }

  private async run(): Promise<void> {
    this.running = true;
    try {
      if (this.opts.debounceMs) await sleep(this.opts.debounceMs);
      while (!this.equal(this.target, this.accepted)) {
        const wanted = this.target;
        const outcome = await this.sendWithRetry(wanted);
        if (outcome.ok) {
          this.accepted = wanted;
          this.settleUntil = Date.now() + (this.opts.settleMs ?? 30_000);
          continue;
        }
        // A newer request supersedes the refused one: try that instead of reverting.
        if (!this.equal(this.target, wanted)) continue;
        this.target = this.accepted;
        await this.opts.onRejected(this.accepted, outcome.status);
      }
    } finally {
      this.running = false;
    }
  }

  private async sendWithRetry(value: T): Promise<CommandOutcome> {
    const retries = this.opts.busyRetries ?? 5;
    for (let attempt = 0; ; attempt++) {
      let outcome: CommandOutcome;
      try {
        outcome = await this.opts.send(value, Date.now() >= this.settleUntil);
      } catch {
        // Unreachable or timed out. A toggle may still have been applied, so never resend.
        return { ok: false, status: 0 };
      }
      if (outcome.status !== STATUS_BUSY || attempt >= retries || !this.equal(value, this.target)) return outcome;
      await sleep(this.opts.busyRetryMs ?? 2_000);
    }
  }
}
