/**
 * The Matter bridge: a matter.js ServerNode hosting an Aggregator endpoint with one
 * bridged endpoint per pool device. Cluster command handlers call back into the
 * aqualink-automate command API; live state from /ws/equipment is pushed onto the
 * matching endpoint attributes. Fabric/commissioning state persists to a Docker
 * volume so pairing survives restarts.
 */

import { Endpoint, ServerNode, Environment, VendorId } from "@matter/main";
import { AggregatorEndpoint } from "@matter/main/endpoints";
import {
  OnOffPlugInUnitDevice,
  DimmablePlugInUnitDevice,
  ThermostatDevice,
  TemperatureSensorDevice,
  ContactSensorDevice,
} from "@matter/main/devices";
import { BridgedDeviceBasicInformationServer } from "@matter/main/behaviors/bridged-device-basic-information";
import { Thermostat } from "@matter/main/clusters";

import type { BridgeConfig } from "./config.js";
import type { AqualinkClient, CommandOutcome } from "./aqualink-client.js";
import {
  type BridgedDevice,
  type StateSensorSpec,
  type TemperatureSensorSpec,
  MatterKind,
  levelToPercent,
  percentToLevel,
} from "./device-map.js";
import { CommandChannel } from "./command-channel.js";
import { LastTemperatures } from "./last-temperatures.js";
import { AqualinkIdentifyServer, AqualinkThermostatServer } from "./matter-servers.js";
import { matterUniqueId, matterSerialNumber } from "./matter-ids.js";

/** Celsius -> Matter centi-degrees (1/100 °C), the wire unit for measured/setpoint. */
const toCenti = (c: number): number => Math.round(c * 100);
const fromCenti = (v: number): number => v / 100;

/** The setpoint range offered to controllers: what a panel accepts (up to 104 °F). */
const MIN_SETPOINT_C = 2;
const MAX_SETPOINT_C = 40;
/** A panel stores whole °F or °C, so it can report a setpoint this far from the request. */
const SETPOINT_ROUNDING_C = 0.55;
/** Some controllers set the chlorinator in 5 % steps. */
const OUTPUT_ROUNDING_PERCENT = 2.5;
/** Wait for a slider to stop moving before sending. */
const SLIDER_DEBOUNCE_MS = 500;
/** Keep an absent device, marked unreachable, for this long before removing it. */
const REMOVE_AFTER_MS = 5 * 60_000;

interface DeviceHandle {
  // Endpoints are heterogeneous (on/off, dimmable, thermostat) so we keep them loosely
  // typed here; the strongly-typed handle in each add* method wires the command events.
  endpoint: Endpoint<any>;
  device: BridgedDevice;
  /** Show a freshly reported device state on the endpoint. */
  apply: (device: BridgedDevice) => Promise<void>;
  /** When the device was first absent from the equipment list. */
  missingSince?: number;
}

/** matter.js state patches are device-type specific; apply through one loose helper. */
async function setState(endpoint: Endpoint<any>, patch: Record<string, unknown>): Promise<void> {
  await endpoint.set(patch as never);
}

export interface PairingInfo {
  qrPairingCode: string;
  manualPairingCode: string;
}

export class MatterBridge {
  private server?: ServerNode;
  private aggregator?: Endpoint<AggregatorEndpoint>;
  /** The last label written, so a name chosen in a home app is not overwritten. */
  private readonly labels = new Map<Endpoint<any>, string>();
  private readonly handles = new Map<string, DeviceHandle>();
  private readonly tempEndpoints = new Map<string, Endpoint<any>>();
  private readonly lastTemperatures: LastTemperatures;
  private readonly stateEndpoints = new Map<string, Endpoint<any>>();

  constructor(
    private readonly config: BridgeConfig,
    private readonly client: AqualinkClient,
  ) {
    this.lastTemperatures = new LastTemperatures(config.storagePath);
  }

  /** True once the node is created and serving the commissioning window. */
  get isRunning(): boolean {
    return this.server !== undefined;
  }

  /** The number of fabrics this node is commissioned into. */
  get fabricCount(): number {
    try {
      return this.server?.state.commissioning.fabrics
        ? Object.keys(this.server.state.commissioning.fabrics).length
        : 0;
    } catch {
      return 0;
    }
  }

  get isPaired(): boolean {
    return this.fabricCount > 0;
  }

  /** The QR payload + manual code for the C++ UI to render. */
  pairing(): PairingInfo | undefined {
    if (!this.server) return undefined;
    try {
      const codes = this.server.state.commissioning.pairingCodes;
      return { qrPairingCode: codes.qrPairingCode, manualPairingCode: codes.manualPairingCode };
    } catch {
      return undefined;
    }
  }

  /** Start the Matter node and the Aggregator. */
  async start(): Promise<void> {
    const environment = Environment.default;
    environment.vars.set("storage.path", this.config.storagePath);

    this.server = await ServerNode.create({
      id: this.config.uniqueId,
      environment,
      network: { port: this.config.matterPort },
      commissioning: {
        passcode: this.config.passcode,
        discriminator: this.config.discriminator,
      },
      productDescription: {
        name: this.config.productName,
        deviceType: AggregatorEndpoint.deviceType,
      },
      basicInformation: {
        vendorName: this.config.vendorName,
        vendorId: VendorId(this.config.vendorId),
        productName: this.config.productName,
        productId: this.config.productId,
        // BasicInformation caps both at 32 chars and requires them to differ (Core
        // §11.1.6); config.uniqueId is a 52-char `aqualink-bridge-<uuid>`, so derive
        // short, distinct values or the behavior fails its constraint check at init.
        serialNumber: matterSerialNumber(this.config.uniqueId),
        uniqueId: matterUniqueId(this.config.uniqueId),
        hardwareVersion: 1,
        hardwareVersionString: "1.0",
        softwareVersion: 1,
        softwareVersionString: this.config.productName,
      },
    });

    this.aggregator = new Endpoint(AggregatorEndpoint, { id: "aggregator" });
    await this.server.add(this.aggregator);

    await this.server.start();
  }

  /** Stop the node (used on shutdown). */
  async stop(): Promise<void> {
    await this.server?.close();
    this.server = undefined;
  }

  /** A short, stable, endpoint-id-safe slug derived from a device uuid. */
  private static endpointId(prefix: string, uuid: string): string {
    return `${prefix}-${uuid.replace(/[^a-zA-Z0-9]/g, "").slice(0, 24)}`;
  }

  private bridgedBasicInfo(device: BridgedDevice) {
    return {
      nodeLabel: device.label.slice(0, 32),
      productName: device.label.slice(0, 32),
      productLabel: device.label.slice(0, 32),
      serialNumber: device.uuid.slice(0, 32),
      reachable: true,
    };
  }

  /** Update reachability, and the name when it changed in aqualink-automate. */
  private async setBasicInfo(endpoint: Endpoint<any>, reachable: boolean, label?: string): Promise<void> {
    const patch: Record<string, unknown> = { reachable };
    if (label !== undefined && this.labels.get(endpoint) !== label) {
      patch.nodeLabel = label.slice(0, 32);
      this.labels.set(endpoint, label);
    }
    await setState(endpoint, { bridgedDeviceBasicInformation: patch });
  }

  /**
   * Mirror the current device list: add new devices, update known ones, retire absent ones.
   * An absent device can come back, so it stays for some time. Chlorinators go immediately if
   * the user no longer selects them.
   */
  async syncDevices(devices: BridgedDevice[], keepChlorinators = true): Promise<void> {
    const present = new Set(devices.map((d) => d.uuid));

    for (const device of devices) {
      const handle = this.handles.get(device.uuid);
      if (handle && handle.device.kind === device.kind) {
        delete handle.missingSince;
        handle.device = device;
        await this.setBasicInfo(handle.endpoint, true, device.label);
        await handle.apply(device);
        continue;
      }
      if (handle) await this.removeDevice(device.uuid, handle);
      await this.addDevice(device);
    }

    for (const [uuid, handle] of this.handles) {
      if (present.has(uuid)) continue;
      handle.missingSince ??= Date.now();
      const deselected = !keepChlorinators && handle.device.bucket === "chlorinator";
      if (deselected || Date.now() - handle.missingSince >= REMOVE_AFTER_MS) {
        await this.removeDevice(uuid, handle);
      } else {
        await this.setBasicInfo(handle.endpoint, false);
      }
    }
  }

  /** The aqualink API is not answering: nothing the bridge shows can be trusted. */
  async markUnreachable(): Promise<void> {
    const endpoints = [
      ...[...this.handles.values()].map((h) => h.endpoint),
      ...this.tempEndpoints.values(),
      ...this.stateEndpoints.values(),
    ];
    for (const endpoint of endpoints) await this.setBasicInfo(endpoint, false);
  }

  private async removeDevice(uuid: string, handle: DeviceHandle): Promise<void> {
    this.handles.delete(uuid);
    this.labels.delete(handle.endpoint);
    // close(), not delete(): matter.js then keeps the endpoint number, so a device that
    // comes back is the same accessory to a controller.
    await handle.endpoint.close();
  }

  private async addDevice(device: BridgedDevice): Promise<void> {
    switch (device.kind) {
      case MatterKind.OnOffLevelChlorinator:
        return this.addChlorinator(device);
      case MatterKind.Thermostat:
        return this.addThermostat(device);
      default:
        return this.addOnOff(device);
    }
  }

  private async register(
    endpoint: Endpoint<any>,
    device: BridgedDevice,
    apply: (device: BridgedDevice) => Promise<void>,
  ): Promise<void> {
    if (!this.aggregator) throw new Error("Bridge not started");
    await this.aggregator.add(endpoint);
    this.labels.set(endpoint, device.label);
    this.handles.set(device.uuid, { endpoint, device, apply });
  }

  private logRejected(device: BridgedDevice, status: number): void {
    console.warn(`[matter-bridge] command for '${device.label}' was not accepted (${status || "no response"})`);
  }

  private async addOnOff(device: BridgedDevice): Promise<void> {
    const endpoint = new Endpoint(OnOffPlugInUnitDevice.with(BridgedDeviceBasicInformationServer, AqualinkIdentifyServer), {
      id: MatterBridge.endpointId("aux", device.uuid),
      bridgedDeviceBasicInformation: this.bridgedBasicInfo(device),
      onOff: { onOff: device.on },
    });
    const show = (on: boolean) => setState(endpoint, { onOff: { onOff: on } });

    const power = new CommandChannel<boolean>({
      initial: device.on,
      send: (on, settled) => {
        switch (device.switches) {
          case "boost":
            return this.client.setChlorinator({ boost: on });
          case "spaMode":
            return this.client.setSpaMode(on);
          default:
            return this.client.setButton(device.uuid, on, settled);
        }
      },
      onRejected: (on, status) => {
        this.logRejected(device, status);
        return show(on);
      },
    });

    await this.register(endpoint, device, (d) => show(power.observe(d.on)));
    endpoint.events.onOff.onOff$Changed.on((value: boolean) => power.request(value));
  }

  private async addChlorinator(device: BridgedDevice): Promise<void> {
    // The switch and the level are one value to the panel: the output target, where 0 is off.
    const initial = device.level ?? 0;
    const body = device.outputBody ?? "pool";
    const endpoint = new Endpoint(DimmablePlugInUnitDevice.with(BridgedDeviceBasicInformationServer, AqualinkIdentifyServer), {
      id: MatterBridge.endpointId("swg", device.uuid),
      bridgedDeviceBasicInformation: this.bridgedBasicInfo(device),
      onOff: { onOff: initial > 0 },
      levelControl: { currentLevel: percentToLevel(initial) },
    });

    // At 0 % only the switch changes, so turning it back on restores the previous output.
    const show = (percent: number) =>
      setState(endpoint, {
        onOff: { onOff: percent > 0 },
        ...(percent > 0 ? { levelControl: { currentLevel: percentToLevel(percent) } } : {}),
      });

    const output = new CommandChannel<number>({
      initial,
      debounceMs: SLIDER_DEBOUNCE_MS,
      confirms: (a, b) => a > 0 === b > 0 && Math.abs(a - b) <= OUTPUT_ROUNDING_PERCENT,
      send: (percentage) => this.client.setChlorinator({ percentage, body }),
      onRejected: (percent, status) => {
        this.logRejected(device, status);
        return show(percent);
      },
    });

    await this.register(endpoint, device, async (d) => {
      // No target read from the panel yet: keep what is shown rather than report "off".
      if (d.level !== undefined) await show(output.observe(d.level));
    });

    const onControllerChange = () => {
      const { onOff, levelControl } = endpoint.state;
      const percent = onOff.onOff ? levelToPercent(levelControl.currentLevel ?? 0) : 0;
      if (onOff.onOff && percent === 0) {
        // Switched on with no previous output known. Do not guess a chlorine dose.
        void show(output.value);
        return;
      }
      output.request(percent);
    };
    endpoint.events.onOff.onOff$Changed.on(onControllerChange);
    endpoint.events.levelControl.currentLevel$Changed.on(onControllerChange);
  }

  private async addThermostat(device: BridgedDevice): Promise<void> {
    const modeFor = (on: boolean) => (on ? Thermostat.SystemMode.Heat : Thermostat.SystemMode.Off);
    const clampSetpoint = (c: number) => Math.max(MIN_SETPOINT_C, Math.min(MAX_SETPOINT_C, c));
    const initialSetpoint = clampSetpoint(device.setpointCelsius ?? 28);
    const initialCelsius = device.celsius ?? this.lastTemperatures.get(device.uuid);
    if (device.celsius !== undefined) this.lastTemperatures.remember(device.uuid, device.celsius);

    const endpoint = new Endpoint(
      ThermostatDevice.with(BridgedDeviceBasicInformationServer, AqualinkIdentifyServer, AqualinkThermostatServer),
      {
        id: MatterBridge.endpointId("heat", device.uuid),
        bridgedDeviceBasicInformation: this.bridgedBasicInfo(device),
        thermostat: {
          localTemperature: initialCelsius === undefined ? null : toCenti(initialCelsius),
          occupiedHeatingSetpoint: toCenti(initialSetpoint),
          // Without absolute limits matter.js applies the spec default of 7-30 °C.
          absMinHeatSetpointLimit: toCenti(MIN_SETPOINT_C),
          absMaxHeatSetpointLimit: toCenti(MAX_SETPOINT_C),
          minHeatSetpointLimit: toCenti(MIN_SETPOINT_C),
          maxHeatSetpointLimit: toCenti(MAX_SETPOINT_C),
          controlSequenceOfOperation: Thermostat.ControlSequenceOfOperation.HeatingOnly,
          systemMode: modeFor(device.on),
        },
      },
    );
    const showMode = (on: boolean) => setState(endpoint, { thermostat: { systemMode: modeFor(on) } });
    const showSetpoint = (c: number) => setState(endpoint, { thermostat: { occupiedHeatingSetpoint: toCenti(c) } });

    const refused = async (): Promise<CommandOutcome> => ({ ok: false, status: 422 });
    const mode = new CommandChannel<boolean>({
      initial: device.on,
      send: (on) => (device.heaterBody ? this.client.setHeater(device.heaterBody, on) : refused()),
      onRejected: (on, status) => {
        this.logRejected(device, status);
        return showMode(on);
      },
    });

    const isSpa = device.bodyOfWater === "Spa";
    const setpoint = new CommandChannel<number>({
      initial: initialSetpoint,
      debounceMs: SLIDER_DEBOUNCE_MS,
      equals: (a, b) => toCenti(a) === toCenti(b),
      confirms: (a, b) => Math.abs(a - b) <= SETPOINT_ROUNDING_C,
      // Not rounded: the API rounds to the panel's own unit.
      send: (c) => this.client.setSetpoints(isSpa ? { spa: c } : { pool: c }),
      onRejected: (c, status) => {
        this.logRejected(device, status);
        return showSetpoint(c);
      },
    });

    await this.register(endpoint, device, async (d) => {
      if (d.celsius !== undefined) {
        this.lastTemperatures.remember(d.uuid, d.celsius);
        await setState(endpoint, { thermostat: { localTemperature: toCenti(d.celsius) } });
      }
      if (d.setpointCelsius !== undefined) await showSetpoint(setpoint.observe(clampSetpoint(d.setpointCelsius)));
      await showMode(mode.observe(d.on));
    });

    const events = (endpoint.events as any).thermostat;
    events.occupiedHeatingSetpoint$Changed.on((value: number) => setpoint.request(fromCenti(value)));
    events.systemMode$Changed.on((value: number) => mode.request(value !== Thermostat.SystemMode.Off));
  }

  /** Create or update the read-only temperature sensors. */
  async syncTemperatures(specs: TemperatureSensorSpec[]): Promise<void> {
    if (!this.aggregator) return;

    const present = new Set(specs.map((s) => s.id));
    for (const [id, endpoint] of this.tempEndpoints) {
      if (!present.has(id)) await this.setBasicInfo(endpoint, false);
    }

    for (const spec of specs) {
      const measuredValue = toCenti(spec.celsius);
      const existing = this.tempEndpoints.get(spec.id);
      if (existing) {
        await setState(existing, {
          temperatureMeasurement: { measuredValue },
          bridgedDeviceBasicInformation: { reachable: true },
        });
        continue;
      }
      const endpoint = new Endpoint(TemperatureSensorDevice.with(BridgedDeviceBasicInformationServer, AqualinkIdentifyServer), {
        id: `temp-${spec.id}`,
        bridgedDeviceBasicInformation: {
          nodeLabel: spec.label,
          productName: spec.label,
          productLabel: spec.label,
          serialNumber: `temp-${spec.id}`,
          reachable: true,
        },
        temperatureMeasurement: { measuredValue },
      });
      await this.aggregator.add(endpoint);
      this.tempEndpoints.set(spec.id, endpoint);
    }
  }

  /**
   * Create, update or remove the optional sensors. They are contact sensors, because that is
   * the on/off sensor that all the home apps show. Matter says true for a closed contact.
   */
  async syncStateSensors(specs: StateSensorSpec[]): Promise<void> {
    if (!this.aggregator) return;

    const selected = new Set(specs.map((s) => s.id));
    for (const [id, endpoint] of this.stateEndpoints) {
      if (selected.has(id)) continue;
      this.stateEndpoints.delete(id);
      // close(), not delete(): see removeDevice().
      await endpoint.close();
    }

    for (const { id, label, active } of specs) {
      const existing = this.stateEndpoints.get(id);
      if (active === undefined) {
        if (existing) await this.setBasicInfo(existing, false);
        continue;
      }
      if (existing) {
        await setState(existing, {
          booleanState: { stateValue: !active },
          bridgedDeviceBasicInformation: { reachable: true },
        });
        continue;
      }
      const endpoint = new Endpoint(ContactSensorDevice.with(BridgedDeviceBasicInformationServer, AqualinkIdentifyServer), {
        id: `state-${id}`,
        bridgedDeviceBasicInformation: {
          nodeLabel: label,
          productName: label,
          productLabel: label,
          serialNumber: `state-${id}`,
          reachable: true,
        },
        booleanState: { stateValue: !active },
      });
      await this.aggregator.add(endpoint);
      this.stateEndpoints.set(id, endpoint);
    }
  }
}
