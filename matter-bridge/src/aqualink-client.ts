/**
 * Client for the aqualink-automate HTTP + WebSocket equipment API.
 *
 * REST is used for discovery + initial state and for sending commands; the
 * /ws/equipment WebSocket carries live state changes (ButtonStateChange,
 * TemperatureUpdate, ChemistryUpdate, ...). The client reconnects the WebSocket with
 * exponential backoff and degrades gracefully while the C++ system reports "starting".
 */

import WebSocket from "ws";

import { stateIsOn, type EquipmentSnapshot, type HeaterBody, type OutputBody, type RawButton } from "./device-map.js";

/** A request that takes longer than this counts as failed. */
const REQUEST_TIMEOUT_MS = 10_000;

/** A parsed /ws/equipment event: { type, payload }. */
export interface WsEvent {
  type: string;
  payload: unknown;
}

export interface AqualinkClientOptions {
  /** Base URL, e.g. http://127.0.0.1:80 (no trailing slash). */
  apiUrl: string;
  /** Optional bearer token for --api-auth-token deployments. */
  token?: string | undefined;
  /** Injectable fetch (defaults to global fetch) - used by unit tests. */
  fetchImpl?: typeof fetch;
}

export type CommandOutcome = { ok: boolean; status: number };

export class AqualinkClient {
  private readonly apiUrl: string;
  private readonly token: string | undefined;
  private readonly fetchImpl: typeof fetch;

  constructor(opts: AqualinkClientOptions) {
    this.apiUrl = opts.apiUrl.replace(/\/+$/, "");
    this.token = opts.token;
    this.fetchImpl = opts.fetchImpl ?? globalThis.fetch;
  }

  private headers(extra?: Record<string, string>): Record<string, string> {
    const h: Record<string, string> = { Accept: "application/json", ...extra };
    if (this.token) h.Authorization = `Bearer ${this.token}`;
    return h;
  }

  // ---- REST: discovery + state -------------------------------------------

  private async getJson<T>(path: string): Promise<T> {
    const res = await this.fetchImpl(`${this.apiUrl}${path}`, {
      headers: this.headers(),
      signal: AbortSignal.timeout(REQUEST_TIMEOUT_MS),
    });
    if (!res.ok) throw new Error(`GET ${path} failed: ${res.status}`);
    return (await res.json()) as T;
  }

  /** GET /api/equipment - the full snapshot (temperatures, chemistry, devices). */
  async getEquipment(): Promise<EquipmentSnapshot> {
    return this.getJson<EquipmentSnapshot>("/api/equipment");
  }

  /** GET /api/equipment/buttons - every device with its type. */
  async getButtons(): Promise<RawButton[]> {
    return (await this.getJson<{ buttons?: RawButton[] | null }>("/api/equipment/buttons")).buttons ?? [];
  }

  /** GET /api/alerts - the names of the active alerts. */
  async getActiveAlerts(): Promise<string[]> {
    const { active } = await this.getJson<{ active?: Array<{ condition: string }> | null }>("/api/alerts?limit=1");
    return (active ?? []).map((alert) => alert.condition);
  }

  /**
   * Whether Home Assistant already gets the equipment through MQTT. Undefined when the app
   * does not say, for example because the token cannot read the diagnostics.
   */
  async usesHomeAssistantMqtt(): Promise<boolean | undefined> {
    try {
      const mqtt = await this.getJson<{ enabled?: boolean; home_assistant_enabled?: boolean }>("/api/diagnostics/mqtt");
      return mqtt.enabled === true && mqtt.home_assistant_enabled === true;
    } catch {
      return undefined;
    }
  }

  /** True once the system is past "starting" and the API serves equipment. */
  async isReady(): Promise<boolean> {
    try {
      await this.getEquipment();
      return true;
    } catch {
      return false;
    }
  }

  // ---- REST: commands -----------------------------------------------------

  private async post(path: string, body?: unknown): Promise<CommandOutcome> {
    const res = await this.fetchImpl(`${this.apiUrl}${path}`, {
      method: "POST",
      // X-Requested-With satisfies --api-require-csrf-header deployments.
      headers: this.headers({ "Content-Type": "application/json", "X-Requested-With": "aqualink-matter-bridge" }),
      signal: AbortSignal.timeout(REQUEST_TIMEOUT_MS),
      ...(body === undefined ? {} : { body: JSON.stringify(body) }),
    });
    return { ok: res.ok, status: res.status };
  }

  /** POST /api/equipment/buttons/{uuid} - toggle an aux or pump. */
  async toggleButton(uuid: string): Promise<CommandOutcome> {
    return this.post(`/api/equipment/buttons/${encodeURIComponent(uuid)}`);
  }

  /**
   * Switch an aux or pump on or off. The API only offers a toggle, so when `checkFirst`
   * is set the current state is read and the toggle is skipped if nothing would change.
   */
  async setButton(uuid: string, on: boolean, checkFirst: boolean): Promise<CommandOutcome> {
    if (checkFirst) {
      const { status } = await this.getJson<{ status?: string }>(`/api/equipment/buttons/${encodeURIComponent(uuid)}`);
      if (stateIsOn(status) === on) return { ok: true, status: 200 };
    }
    return this.toggleButton(uuid);
  }

  /** POST /api/equipment/setpoints - body is Celsius { pool?, spa? }. */
  async setSetpoints(body: { pool?: number; spa?: number }): Promise<CommandOutcome> {
    return this.post("/api/equipment/setpoints", body);
  }

  /** POST /api/equipment/heater - enable or disable one heater. */
  async setHeater(body: HeaterBody, enable: boolean): Promise<CommandOutcome> {
    return this.post("/api/equipment/heater", { body, enable });
  }

  /** POST /api/equipment/circulation - make the spa or the pool the active body. */
  async setSpaMode(on: boolean): Promise<CommandOutcome> {
    return this.post("/api/equipment/circulation", { mode: on ? "spa" : "pool" });
  }

  /** POST /api/equipment/chlorinator - { percentage?, body?, boost? }. */
  async setChlorinator(body: { percentage?: number; body?: OutputBody; boost?: boolean }): Promise<CommandOutcome> {
    return this.post("/api/equipment/chlorinator", body);
  }

  // ---- WebSocket: live updates -------------------------------------------

  /**
   * Open /ws/equipment and stream parsed events to onEvent until close() on the
   * returned handle. Reconnects with exponential backoff (capped) on drop/error.
   */
  connectWebSocket(handlers: {
    onEvent: (event: WsEvent) => void;
    onOpen?: () => void;
    onClose?: () => void;
  }): { close: () => void } {
    const wsUrl = this.apiUrl.replace(/^http/, "ws") + "/ws/equipment";
    let closed = false;
    let socket: WebSocket | undefined;
    let backoffMs = 1000;
    const backoffMaxMs = 30000;
    let reconnectTimer: ReturnType<typeof setTimeout> | undefined;

    const wsHeaders: Record<string, string> = {};
    if (this.token) wsHeaders.Authorization = `Bearer ${this.token}`;

    const scheduleReconnect = () => {
      if (closed) return;
      reconnectTimer = setTimeout(connect, backoffMs);
      backoffMs = Math.min(backoffMs * 2, backoffMaxMs);
    };

    const connect = () => {
      if (closed) return;
      socket = new WebSocket(wsUrl, { headers: wsHeaders });

      socket.on("open", () => {
        backoffMs = 1000; // reset backoff on a successful connect
        handlers.onOpen?.();
      });

      socket.on("message", (data: WebSocket.RawData) => {
        try {
          const parsed = JSON.parse(data.toString()) as WsEvent;
          if (parsed && typeof parsed.type === "string") {
            handlers.onEvent(parsed);
          }
        } catch {
          // Ignore malformed frames; the next valid one will refresh state.
        }
      });

      socket.on("close", () => {
        handlers.onClose?.();
        scheduleReconnect();
      });

      socket.on("error", () => {
        // 'close' fires after 'error'; let it drive the reconnect.
        socket?.close();
      });
    };

    connect();

    return {
      close: () => {
        closed = true;
        if (reconnectTimer) clearTimeout(reconnectTimer);
        socket?.close();
      },
    };
  }
}
