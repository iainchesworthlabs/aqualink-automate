/**
 * The last water temperature of each heater, kept in the storage directory.
 *
 * The panel measures the spa only while its pump runs, so after a restart the temperature can
 * be unknown for days, and Apple Home shows an unknown temperature as 0 degrees. Only the
 * thermostats use this value. Nothing decides from it: the panel controls the heaters.
 */
import { mkdirSync, readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";

export class LastTemperatures {
  private readonly celsius = new Map<string, number>();
  private readonly path: string;

  constructor(private readonly storagePath: string) {
    this.path = join(storagePath, "last-temperatures.json");
    try {
      const stored = JSON.parse(readFileSync(this.path, "utf8")) as Record<string, unknown> | null;
      for (const [uuid, value] of Object.entries(stored ?? {})) {
        if (typeof value === "number" && Number.isFinite(value)) this.celsius.set(uuid, value);
      }
    } catch {
      // No file yet, or a damaged one: the temperature is unknown until the panel sends it.
    }
  }

  get(uuid: string): number | undefined {
    return this.celsius.get(uuid);
  }

  remember(uuid: string, celsius: number): void {
    if (this.celsius.get(uuid) === celsius) return;
    this.celsius.set(uuid, celsius);
    try {
      mkdirSync(this.storagePath, { recursive: true });
      writeFileSync(this.path, `${JSON.stringify(Object.fromEntries(this.celsius))}\n`);
    } catch (err) {
      console.warn(`[matter-bridge] cannot store the last temperatures: ${(err as Error).message}`);
    }
  }
}
