import fs from "node:fs";
import path from "node:path";

const root = path.resolve(import.meta.dir, "..", "..");
const version = fs.readFileSync(path.join(root, "VERSION"), "utf8").trim();
if (!/^0\.\d+\.\d+(?:-[0-9A-Za-z.-]+)?$/.test(version)) {
  throw new Error(`invalid VERSION: ${version}`);
}
const target = path.join(root, "cli", "src", "version.ts");
const content = `export const CLI_VERSION = "${version}";\n`;
const previous = fs.existsSync(target) ? fs.readFileSync(target, "utf8") : "";
if (previous !== content) fs.writeFileSync(target, content, "utf8");
process.stdout.write(`generated cli/src/version.ts from VERSION ${version}\n`);
