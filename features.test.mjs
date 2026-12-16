import test from "node:test";
import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import {DatabaseSync} from "node:sqlite";
const plugin=new Function("phoenix",readFileSync(new URL("./role-color-everywhere.js",import.meta.url),"utf8"));
const key=id=>String(id).padStart(20,"0");
function fixture(){
 const db=new DatabaseSync(":memory:");
 for(const table of ["guilds","members","channels","messages"]) db.exec("CREATE TABLE "+table+" (k TEXT PRIMARY KEY, v BLOB)");
 function add(table,k,v){db.prepare("INSERT INTO "+table+" VALUES (?,?)").run(k,Buffer.from(JSON.stringify(v)))}
 for (const guild of ["11","12"]) {
    add("guilds",key(guild),{roles:[{id:"33",position:1,color:guild==="11"?0xfc00bb:0x42aa98}]});
    add("members",key(guild)+":"+key(99),{roles:["33"]});
 }
 add("channels",key(11)+":"+key(55),{guild_id:"11"});
 add("messages",key(55)+":"+key(88),{author:{id:"99"}});
 const f={calls:[],sql:0};
 const phoenix={settings:{define(spec){f.spec=spec;return f.settings=Object.fromEntries(Object.entries(spec).map(([k,v])=>[k,v.default]))}},
 ui:{addMessageAccessory(opts){f.render=opts.render;return ()=>{f.render=null}}},
 stores:{async sql(q,...args){f.sql++;return db.prepare(q).all(...args)}},
 native:{async load(){return 1},call(_,method){f.calls.push(method)}},
 sleep:ms=>new Promise(resolve=>{if(ms===800||ms===50)f.timer=resolve}),onUnload(fn){f.unload=fn},onAccountSwitch(fn){f.switch=fn},log:{error:assert.fail,warn:assert.fail}};
 plugin(phoenix); f.stores=phoenix.stores;
 f.toggle=(k,v)=>{f.settings[k]=v;f.spec[k].onChange(v)};
 return f;
}
import {resolveSurfaceColor} from "./voice-cache.mjs";
test("surface adapters distinguish roles from members and respect server boundaries", async()=>{
 const {stores}=fixture();
 for(const surface of ["roleHeader","roleMention","composerRoleMention","userMention","composerUserMention","reactor","pollVoter"]){
   const id=surface.toLowerCase().includes("role")?"33":"99";
   assert.equal((await resolveSurfaceColor(stores,surface,"11",id)).primary,0xfc00bb);
   assert.equal((await resolveSurfaceColor(stores,surface,"12",id)).primary,0x42aa98);
   assert.equal(await resolveSurfaceColor(stores,surface,"11",id==="33"?"99":"33"),null);
   assert.equal(await resolveSurfaceColor(stores,surface,null,id),null);
 }
});

import {mentionForeground} from "./voice-cache.mjs";
test("only an individual tagged target can receive a foreground override",async()=>{
 const f=fixture();
 assert.equal(f.render,undefined);
 assert.equal(f.spec.colorChatMessages,undefined);
 for(const text of ["hello","hello <@99>","<@99>!","@everyone","<#99>","<@99> <@33>","@name"])
  assert.equal(await mentionForeground(f.stores,"11",text),null);
 assert.equal(f.sql,0);
 for(const token of ["<@99>","<@!99>","<@&33>"])
  assert.equal(await mentionForeground(f.stores,"11",token),0xfffc00bb);
 assert.equal(await mentionForeground(f.stores,"11","<@88>"),null);
 assert.equal(await mentionForeground(f.stores,null,"<@99>"),null);
 f.toggle("voiceUsers",false);assert.equal(f.calls.at(-1),"role_reset");
});

import {messageTags} from "./voice-cache.mjs";
test("real message references select the tagged user only",async()=>{
 const f=fixture();
 await f.stores.sql("UPDATE messages SET v=?",JSON.stringify({author:{id:"5"},content:"hello <@99>",mentions:[{id:"99"}]}));
 assert.deepEqual(await messageTags(f.stores,["88"]),["99:11:"+0xfc00bb+":0:0"]);
 assert.deepEqual(await messageTags(f.stores,["87"]),[]);
});
