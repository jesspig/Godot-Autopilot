import fs from "node:fs";
import path from "node:path";

export function writePluginInstances(home: string, records: unknown[]): void {
  const dir = path.join(home, ".godot-autopilot", "projects", "fixture", "instances");
  fs.mkdirSync(dir, { recursive: true });
  for (const [index, record] of records.entries()) {
    const doc = record as Record<string, unknown>;
    const id = String(doc["instance_id"] ?? "fixture-" + String(index)).replace(/[^A-Za-z0-9._-]/g, "_");
    fs.writeFileSync(path.join(dir, id + ".json"), JSON.stringify(doc));
  }
}

export function removePluginInstances(home: string): void {
  fs.rmSync(path.join(home, ".godot-autopilot", "projects", "fixture"), { recursive: true, force: true });
}
