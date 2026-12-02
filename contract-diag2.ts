import fs from "node:fs"; import path from "node:path"; import os from "node:os"; import net from "node:net";
import { fixtureToken, startContractServer } from "./cli/tests/support/native-ipc";
const ROOT=process.cwd(); const FIX=path.join(ROOT,"tests/contract/fixtures");
const cs=JSON.parse(fs.readFileSync(path.join(FIX,"call_start.json"),"utf8")); const id=cs.instance_id;
const tmp=fs.mkdtempSync(path.join(os.tmpdir(),"gda-diag2-")); process.env.GODOT_AUTOPILOT_HOME=tmp; process.env.GODOT_AUTOPILOT_CLI_HOME=path.join(tmp,"cli");
const server=await startContractServer({serverPath:path.join(ROOT,"build/debug/tests/gda_contract_server.exe"),fixtureDir:FIX,instanceId:id,token:fixtureToken()});
function enc(v:unknown):Buffer{const p=Buffer.from(JSON.stringify(v));const h=Buffer.alloc(4);h.writeUInt32BE(p.length,0);return Buffer.concat([h,p]);}
const auth=JSON.parse(fs.readFileSync(path.join(FIX,"auth_request.json"),"utf8"));
const start={...cs,id:"diag-start-1",params:[{key:"tool",value:"task_echo"},{key:"k",value:"1"}]};
await new Promise<void>((resolve,reject)=>{
 const s=net.createConnection({host:"127.0.0.1",port:server.port}); let buf=Buffer.alloc(0); let n=0; let taskId="";
 s.on("connect",()=>s.write(enc(auth)));
 s.on("data",c=>{buf=Buffer.concat([buf,c]);while(buf.length>=4){const z=buf.readUInt32BE(0);if(buf.length<4+z)return;const t=buf.subarray(4,4+z).toString();buf=buf.subarray(4+z);const f=JSON.parse(t);if(f.request_id==="diag-get-1"){console.log("GET",JSON.stringify(f));s.destroy();resolve();return;}console.log("FRAME",n,JSON.stringify(f));n++;if(n===1){s.write(enc(start));}else if(n===2){taskId=f.task_id??"";s.write(enc({...start,id:"diag-get-1",method:"call.get",params:[{key:"task_id",value:taskId}]}));}}});
 s.on("error",reject); setTimeout(()=>{s.destroy();reject(new Error("timeout"));},8000);
});
await server.close();