/**
 * Pure mapping from the aqualink-automate equipment JSON onto Matter device kinds.
 *
 * This module is intentionally free of any matter.js import so the mapping rules can
 * be unit-tested in isolation; bridge.ts translates a MatterKind into the concrete
 * matter.js device type + behaviours.
 *
 * The device JSON (GET /api/equipment/devices, json_data_hub.cpp) groups devices into
 * four buckets - auxillaries[], chlorinators[], heaters[], pumps[] - and does NOT carry
 * the raw AuxillaryTypes enum on each device. The Matter kind therefore comes from the
 * bucket.
 * GET /api/equipment/buttons does carry the type, and says which devices accept commands.
 */

export enum MatterKind {
  /** Generic on/off equipment (aux, cleaner, spillover, sprinkler, pump, light-v1). */
  OnOffPlugInUnit = "OnOffPlugInUnit",
  /** Heater: Matter Thermostat (heat) driven by the per-body setpoint. */
  Thermostat = "Thermostat",
  /** Salt chlorinator: On/Off + Level Control (pool output target). */
  OnOffLevelChlorinator = "OnOffLevelChlorinator",
  /** Read-only pool/spa/air temperature. */
  TemperatureSensor = "TemperatureSensor",
}

export type DeviceBucket = "auxillary" | "chlorinator" | "heater" | "pump";

/** One device as the bridge will expose it (after flattening + mapping). */
export interface BridgedDevice {
  readonly uuid: string;
  readonly label: string;
  readonly bucket: DeviceBucket;
  readonly kind: MatterKind;
  readonly on: boolean;
  /** Switch: what it controls. */
  readonly switches?: SwitchTarget;
  /** Chlorinator: the body whose output target it controls. */
  readonly outputBody?: OutputBody;
  /** Chlorinator output target for that body (0-100 %), when known. */
  readonly level?: number | undefined;
  /** "Pool" | "Spa" | "Shared" | ... when known. */
  readonly bodyOfWater?: string;
  /** Heater: which heater the API must switch. Undefined when it cannot be switched. */
  readonly heaterBody?: HeaterBody;
  /** Heater: current water temperature, when known. */
  readonly celsius?: number;
  /** Heater: target water temperature, when known. */
  readonly setpointCelsius?: number;
}

/** What a switch controls: a relay or pump by uuid, or a whole-system function. */
export type SwitchTarget = "button" | "boost" | "spaMode";

/** The `body` values POST /api/equipment/chlorinator accepts. */
export type OutputBody = "pool" | "spa";

/** The `body` values POST /api/equipment/heater accepts. */
export type HeaterBody = "pool" | "spa" | "solar";

/** A read-only temperature sensor the bridge exposes from the temperatures section. */
export interface TemperatureSensorSpec {
  readonly id: string; // "pool" | "spa" | "air"
  readonly label: string;
  readonly celsius: number;
}

/** The raw shape of one device object in the equipment JSON (only fields we use). */
export interface RawDevice {
  id?: string;
  label?: string;
  /** The user's own name for the device, or `label` when none is set. */
  display_label?: string;
  state?: string;
  /** Chlorinator: "Off" | "Boost". */
  boost_mode?: string;
  body_of_water?: string;
}

/** A temperature as the API serialises it (SerializeTemperature); null when not measured. */
export type RawTemperature = { celsius?: number | null } | null | undefined;

/** One entry of GET /api/equipment/buttons (only fields we use). */
export interface RawButton {
  id?: string;
  device_type?: string;
}

/** The parts of the GET /api/equipment response the bridge uses. */
export interface EquipmentSnapshot {
  temperatures?: Record<string, unknown>;
  chemistry?: {
    chlorinator?: {
      pool_setpoint_percent?: number | null;
      spa_setpoint_percent?: number | null;
      /** The active body's target, or the last known output when no target was read. */
      setpoint_percent?: number | null;
    } | null;
  };
  configuration?: {
    bodies?: Array<{ id?: string; is_active?: boolean }> | null;
    /** The optional devices and sensors that the user selected in the web UI. */
    matter_sensors?: string[] | null;
    /** Null until the panel sends it. */
    freeze_protection_active?: boolean | null;
    /** "Normal" | "Service" | "TimeOut". */
    equipment_mode?: string;
    heater_cooldown?: boolean;
  };
  devices?: RawDevices;
}

export interface RawDevices {
  // The API sends null, not [], for an empty bucket.
  auxillaries?: RawDevice[] | null;
  /** Absent in an app before 0.18.0-rc.11. */
  chlorinators?: RawDevice[] | null;
  heaters?: RawDevice[] | null;
  pumps?: RawDevice[] | null;
}

/**
 * Whether a device status string means "on". Status strings are C++ enum names
 * (magic_enum), e.g. AuxillaryStatuses::On -> "On", PumpStatuses::Running -> "Running",
 * HeaterStatuses -> "Off"/"Heating"/"Enabled". Treat the active states as on.
 */
export function stateIsOn(state: string | undefined): boolean {
  if (!state) return false;
  return /^(on|running|heating|enabled|generating)$/i.test(state.trim());
}

/** Derive the Matter kind for a device from its bucket. */
export function mapDeviceKind(bucket: DeviceBucket): MatterKind {
  switch (bucket) {
    case "heater":
      return MatterKind.Thermostat;
    case "chlorinator":
      return MatterKind.OnOffLevelChlorinator;
    default:
      // Auxiliaries (also cleaners, spillovers, sprinklers and light relays) and pumps.
      return MatterKind.OnOffPlugInUnit;
  }
}

/** Read the Celsius value of a serialised temperature; undefined when not measured. */
export function readCelsius(raw: unknown): number | undefined {
  const celsius = (raw as RawTemperature)?.celsius;
  return typeof celsius === "number" && Number.isFinite(celsius) ? celsius : undefined;
}

/** Choose the heater the API must switch. Mirrors _heaterBodyFor() in pool-store.js. */
export function heaterBody(label: string): HeaterBody | undefined {
  const l = label.toLowerCase();
  if (l.includes("solar")) return "solar";
  if (l.includes("spa")) return "spa";
  if (l.includes("pool")) return "pool";
  return undefined;
}

/**
 * Device types the bridge must not expose. A Light here is a colour-light controller, not
 * the relay that switches it: the API refuses every command for it (issue #188), and the
 * relay is already listed as its own auxillary device.
 */
const HIDDEN_DEVICE_TYPES = new Set(["Light", "Unknown"]);

/** Ids of the devices that must not be exposed, from GET /api/equipment/buttons. */
export function hiddenDeviceIds(buttons: RawButton[] | null | undefined): Set<string> {
  const ids = (buttons ?? [])
    .filter((b) => b.device_type !== undefined && HIDDEN_DEVICE_TYPES.has(b.device_type))
    .map((b) => b.id);
  return new Set(ids.filter((id): id is string => typeof id === "string"));
}

function heaterFields(raw: RawDevice, temperatures: Record<string, unknown>): Partial<BridgedDevice> {
  // The panel has one setpoint per body; solar and other shared heaters follow the pool's.
  const body = raw.body_of_water === "Spa" ? "spa" : "pool";
  const heater = heaterBody(raw.label ?? "");
  const celsius = readCelsius(temperatures[body]);
  const setpointCelsius = readCelsius(temperatures[`${body}_setpoint`]);
  return {
    ...(heater !== undefined ? { heaterBody: heater } : {}),
    ...(celsius !== undefined ? { celsius } : {}),
    ...(setpointCelsius !== undefined ? { setpointCelsius } : {}),
  };
}

/** The chlorinator's pool output target; undefined when the panel has not reported one. */
function poolOutputPercent(snapshot: EquipmentSnapshot): number | undefined {
  const c = snapshot.chemistry?.chlorinator;
  if (!c) return undefined;
  // setpoint_percent can be the spa's target, so it only stands in when neither is known.
  return c.pool_setpoint_percent ?? (c.spa_setpoint_percent == null ? c.setpoint_percent : undefined) ?? undefined;
}

/**
 * True if the user selected the chlorinator. It is off by default, because a home app shows it
 * as a light or an outlet, and "turn everything off" then also stops the chlorine production.
 */
export function chlorinatorSelected(snapshot: EquipmentSnapshot): boolean {
  return snapshot.configuration?.matter_sensors?.includes("chlorinator") === true;
}

/** Map every device the bridge should expose from one equipment snapshot. */
export function parseDevices(snapshot: EquipmentSnapshot, hidden: ReadonlySet<string> = new Set()): BridgedDevice[] {
  const devices = snapshot.devices ?? {};
  const bodies = snapshot.configuration?.bodies ?? [];
  const spa = bodies.find((b) => b.id === "Spa");
  // Only a system with both bodies has a spa mode and separate chlorinator targets.
  const sharedSpa = bodies.some((b) => b.id === "Pool") ? spa : undefined;

  const mapBucket = (bucket: DeviceBucket, raws: RawDevice[] | null | undefined): BridgedDevice[] =>
    (Array.isArray(raws) ? raws : [])
      .filter((d) => typeof d.id === "string" && d.id.length > 0 && !hidden.has(d.id) && d.state !== "NotInstalled")
      .map((d) => {
        const kind = mapDeviceKind(bucket);
        return {
          uuid: d.id as string,
          label: d.display_label?.trim() || d.label?.trim() || "Aqualink Device",
          bucket,
          kind,
          on: stateIsOn(d.state),
          ...(d.body_of_water ? { bodyOfWater: d.body_of_water } : {}),
          ...(kind === MatterKind.OnOffPlugInUnit ? { switches: "button" as const } : {}),
          ...(kind === MatterKind.OnOffLevelChlorinator ? outputFields("pool", poolOutputPercent(snapshot)) : {}),
          ...(kind === MatterKind.Thermostat ? heaterFields(d, snapshot.temperatures ?? {}) : {}),
        };
      });

  const chlorinators = !chlorinatorSelected(snapshot)
    ? []
    : mapBucket("chlorinator", devices.chlorinators).flatMap((d) => {
        const raw = devices.chlorinators?.find((r) => r.id === d.uuid);
        return [d, ...chlorinatorExtras(d, raw?.boost_mode === "Boost", snapshot, sharedSpa !== undefined)];
      });

  return [
    ...mapBucket("auxillary", devices.auxillaries),
    ...chlorinators,
    ...mapBucket("heater", devices.heaters),
    ...mapBucket("pump", devices.pumps),
    ...(sharedSpa ? [spaModeSwitch(sharedSpa.is_active === true)] : []),
  ];
}

function outputFields(outputBody: OutputBody, level: number | null | undefined): Partial<BridgedDevice> {
  return { outputBody, ...(typeof level === "number" ? { level } : {}) };
}

/**
 * The accessories that go with a chlorinator: its boost switch, and the spa output target
 * where the spa has its own. Their ids start with a prefix so that they stay unique when
 * the bridge shortens them.
 */
function chlorinatorExtras(
  device: BridgedDevice,
  boosting: boolean,
  snapshot: EquipmentSnapshot,
  hasSpa: boolean,
): BridgedDevice[] {
  const boost: BridgedDevice = {
    uuid: `boost-${device.uuid}`,
    label: `${device.label} Boost`,
    bucket: device.bucket,
    kind: MatterKind.OnOffPlugInUnit,
    switches: "boost",
    on: boosting,
  };
  const spa: BridgedDevice = {
    ...device,
    uuid: `spa-${device.uuid}`,
    label: `${device.label} Spa`,
    level: undefined,
    ...outputFields("spa", snapshot.chemistry?.chlorinator?.spa_setpoint_percent),
  };
  return hasSpa ? [boost, spa] : [boost];
}

/** Spa mode circulates and heats the spa instead of the pool. */
function spaModeSwitch(on: boolean): BridgedDevice {
  return {
    uuid: "spa-mode",
    label: "Spa Mode",
    bucket: "pump",
    kind: MatterKind.OnOffPlugInUnit,
    switches: "spaMode",
    on,
  };
}

/**
 * Build the temperature-sensor specs from the /api/equipment temperatures section.
 * Only sensors with a reading are listed; HomeKit cannot show a sensor that never has a
 * value.
 */
export function parseTemperatureSensors(temperatures: Record<string, unknown> | undefined): TemperatureSensorSpec[] {
  const known = [
    { id: "pool", label: "Pool Temperature" },
    { id: "spa", label: "Spa Temperature" },
    { id: "air", label: "Air Temperature" },
  ];
  return known.flatMap(({ id, label }) => {
    const celsius = readCelsius(temperatures?.[id]);
    return celsius === undefined ? [] : [{ id, label, celsius }];
  });
}

/** An optional on/off state, which the bridge shows as a contact sensor: open means active. */
export interface StateSensorSpec {
  readonly id: string;
  readonly label: string;
  /** Undefined while the app does not know the state. */
  readonly active: boolean | undefined;
}

/** The alerts that mean that the pool needs attention. The others are states or short events. */
const PROBLEM_ALERTS = new Set(["chlorinator_fault", "heater_fault", "spa_not_warming", "salt_low", "serial_comms_loss", "device_lost_comms", "replies_paused"]);

/** The id of the sensor that needs the active alerts. */
export const POOL_PROBLEM = "pool_problem";

/** The optional sensors that the user selected. Names that this version does not know are ignored. */
export function parseStateSensors(
  snapshot: EquipmentSnapshot,
  activeAlerts: readonly string[] | undefined,
): StateSensorSpec[] {
  const configuration = snapshot.configuration ?? {};
  const mode = configuration.equipment_mode;
  const known: StateSensorSpec[] = [
    { id: "freeze_protection", label: "Freeze Protection", active: configuration.freeze_protection_active ?? undefined },
    { id: POOL_PROBLEM, label: "Pool Problem", active: activeAlerts?.some((alert) => PROBLEM_ALERTS.has(alert)) },
    { id: "service_mode", label: "Pool Service Mode", active: mode === undefined ? undefined : mode !== "Normal" },
    { id: "heater_cooldown", label: "Heater Cooldown", active: configuration.heater_cooldown },
  ];
  const selected = new Set(configuration.matter_sensors ?? []);
  return known.filter(({ id }) => selected.has(id));
}

// ---- Matter level <-> percentage --------------------------------------------

/** Matter levels run 1..254 and controllers show them as a share of 254. */
const LEVEL_MAX = 254;

export function percentToLevel(percent: number): number {
  return Math.max(1, Math.min(LEVEL_MAX, Math.round((percent * LEVEL_MAX) / 100)));
}

export function levelToPercent(level: number): number {
  return Math.max(0, Math.min(100, Math.round((level * 100) / LEVEL_MAX)));
}
