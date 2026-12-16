import assert from "node:assert/strict";
import { DatabaseSync } from "node:sqlite";
import test from "node:test";
import { resolveCachedParticipant } from "./voice-cache.mjs";

test("looks up a participant only in the voice channel's guild", async () => {
    const db = new DatabaseSync(":memory:");
    try {
        db.exec("CREATE TABLE guilds (k TEXT PRIMARY KEY, v BLOB); CREATE TABLE members (k TEXT PRIMARY KEY, v BLOB)");
        const addGuild = db.prepare("INSERT INTO guilds VALUES (?, ?)");
        const addMember = db.prepare("INSERT INTO members VALUES (?, ?)");
        const user = "123456789012345678";
        for (const [guild, color] of [["11", 0xf9d000], ["12", 0x41ad8f]]) {
            const key = guild.padStart(20, "0");
            addGuild.run(key, Buffer.from(JSON.stringify({ roles: [{ id: "3", position: 1, color }] })));
            addMember.run(key + ":" + user.padStart(20, "0"), Buffer.from('{"roles":["3"]}'));
        }
        const stores = { sql: (query, ...args) => db.prepare(query).all(...args) };
        assert.deepEqual(await resolveCachedParticipant(stores, "11", user), { primary: 0xf9d000 });
        assert.deepEqual(await resolveCachedParticipant(stores, "12", user), { primary: 0x41ad8f });
        assert.equal(await resolveCachedParticipant(stores, "13", user), null);
    } finally {
        db.close();
    }
});

test("retains enhanced palettes only for eligible guilds", async () => {
    const db = new DatabaseSync(":memory:");
    try {
        db.exec("CREATE TABLE guilds (k TEXT PRIMARY KEY, v BLOB); CREATE TABLE members (k TEXT PRIMARY KEY, v BLOB)");
        const key = "1".padStart(20, "0");
        db.prepare("INSERT INTO members VALUES (?,?)").run(key+":"+"2".padStart(20,"0"),Buffer.from('{"roles":["3"]}'));
        const stores = {sql:(sql,...args)=>db.prepare(sql).all(...args)};
        for (const features of [[], ["ENHANCED_ROLE_COLORS"]]) {
            const roles = [{id:"3",position:1,colors:{primary_color:123,secondary_color:456,tertiary_color:789}}];
            db.prepare("INSERT OR REPLACE INTO guilds VALUES (?,?)").run(key,Buffer.from(JSON.stringify({properties:{features},roles})));
            assert.deepEqual(await resolveCachedParticipant(stores,"1","2"), features.length ? {primary:123,secondary:456,tertiary:789} : {primary:123});
        }
    } finally { db.close(); }
});

