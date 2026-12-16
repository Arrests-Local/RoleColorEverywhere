import assert from "node:assert/strict";
import test from "node:test";
import { resolveVoiceUserColor } from "./role-colors.mjs";

test("uses the highest colored assigned role and compares tied snowflakes exactly", () => {
    const guild = {
        id: "1",
        roles: [
            { id: "9007199254740993", position: 3, color: 0xff0000 },
            { id: "9007199254740992", position: 3, color: 0x00ff00 },
            { id: "8", position: 4, color: 0 },
            { id: "9", position: 5, color: 0x0000ff },
        ],
    };
    const member = { roles: ["8", "9007199254740993", "9007199254740992"] };
    assert.deepEqual(resolveVoiceUserColor(guild, member), { primary: 0x00ff00 });
});

test("retains enhanced gradient colors for guilds that support them", () => {
    const role = {
        id: "2",
        position: 1,
        color: 0x123456,
        colors: { primary_color: 0xf9d000, secondary_color: 0, tertiary_color: 0xff0000 },
    };
    const guild = { id: "1", roles: [role], features: ["ENHANCED_ROLE_COLORS"] };
    const member = { roles: ["2"] };
    assert.deepEqual(resolveVoiceUserColor(guild, member), {
        primary: 0xf9d000, secondary: 0, tertiary: 0xff0000,
    });
    assert.deepEqual(resolveVoiceUserColor({ ...guild, features: [] }, member), {
        primary: 0xf9d000,
    });
});

test("allows native rendering for missing members, stale role IDs and uncolored roles", () => {
    const guild = { id: "1", roles: [{ id: "2", position: 1, color: 0 }] };
    assert.equal(resolveVoiceUserColor(guild, null), null);
    assert.equal(resolveVoiceUserColor(guild, { roles: ["2", "3"] }), null);
    assert.equal(resolveVoiceUserColor(null, { roles: ["2"] }), null);
});
