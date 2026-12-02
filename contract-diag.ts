import fs from "node:fs";
import path from "node:path";
import os from "node:os";
import { fixtureToken, startContractServer } from "./cli/tests/support/native-ipc";
const ROOT = process.cwd();
const FIX = path.join(ROOT, "tests/contract/fixtures");
const callStart = JSON.parse(fs.readFileSync(path.join(FIX,"call_start.json"),"utf8"));
const id = callStart.instance_id;
const tmp = fs.mkdtempSync(path.join(os.tmpdir(),"gda-diag-"));
process.env.GODOT_AUTOPILOT_HOME = tmp;
process.env.GODOT_AUTOPILOT_CLI_HOME = path.join(tmp,"cli");
const exe = path.join(ROOT,"build/debug/tests/gda_contract_server.exe");
const server = await startContractServer({serverPath:exe, fixtureDir:FIX, instanceId:id, token:fixtureToken()});
console.log("PORT",server.port);
for (const args of [["call","task_echo","--args",'{"k":1}'],["call","mock_echo","--args",'{"k":1}'],["job","logs","--detach","--limit","10"],["call","mock_denied"]]) {
  const env = {...process.env, GODOT_AUTOPILOT_HOME:tmp, GODOT_AUTOPILOT_USERDATA:tmp, GODOT_AUTOPILOT_CLI_HOME:path.join(tmp,"cli")};
  const p = Bun.spawn([Bun.which("bun")??process.execPath, path.join(ROOT,"cli/bin/gda.ts"), "--id", id, ...args], {cwd:ROOT, env, stdout:"pipe", stderr:"pipe"});
  const [out,err,code] = await Promise.all([new Response(p.stdout).text(), new Response(p.stderr).text(), p.exited]);
  console.log("ARGS",args.join(" "),"EXIT",code,"OUT",out.slice(0,900),"ERR",err.slice(0,900));
}
await server.close();