import { resolveVoiceUserColor } from "./role-colors.mjs";

const participantQuery = `
    SELECT
        json_extract(CAST(guilds.v AS TEXT), '$.roles') AS guild_roles,
        coalesce(json_extract(CAST(guilds.v AS TEXT), '$.properties.features'), json_extract(CAST(guilds.v AS TEXT), '$.features')) AS guild_features,
        json_extract(CAST(members.v AS TEXT), '$.roles') AS member_roles
    FROM guilds
    JOIN members ON members.k = ?
    WHERE guilds.k = ?
`;

export async function resolveCachedParticipant(stores, guildId, userId) {
    const guildKey = guildId.padStart(20, "0");
    const memberKey = guildKey + ":" + userId.padStart(20, "0");
    const [record] = await stores.sql(participantQuery, memberKey, guildKey);
    if (!record) return null;

    const roles = JSON.parse(record.guild_roles);
    const assignedRoles = JSON.parse(record.member_roles);
    return resolveVoiceUserColor({ id: guildId, roles, features: JSON.parse(record.guild_features ?? "[]") }, { roles: assignedRoles });
}



// ID-only adapters for future native surfaces. Never match by display name.
export async function resolveSurfaceColor(stores, surface, guildId, targetId) {
    if (![guildId,targetId].every(id => typeof id === "string" && /^[1-9]\d{0,19}$/.test(id))) return null;
    if (["userMention","composerUserMention","reactor","pollVoter"].includes(surface))
        return resolveCachedParticipant(stores,guildId,targetId);
    if (!["roleHeader","roleMention","composerRoleMention"].includes(surface)) return null;
    const [row] = await stores.sql("SELECT json_extract(CAST(v AS TEXT),'$.roles') AS roles, coalesce(json_extract(CAST(v AS TEXT),'$.properties.features'),json_extract(CAST(v AS TEXT),'$.features')) AS features FROM guilds WHERE k = ?",guildId.padStart(20,"0"));
    if (!row) return null;
    return resolveVoiceUserColor({id:guildId,roles:JSON.parse(row.roles),features:JSON.parse(row.features ?? "[]")},{roles:[targetId]});
}

// Input is one parsed inline token. Plain text and message authors have no color override.
export async function mentionForeground(stores, guildId, token) {
    if (typeof token !== "string") return null;
    const match = /^<@([!&]?)([1-9][0-9]{0,19})>$/.exec(token);
    if (!match || match[0] !== token) return null;
    const surface = match[1] === "&" ? "roleMention" : "userMention";
    const palette = await resolveSurfaceColor(stores,surface,guildId,match[2]);
    return palette ? 0xff000000 + palette.primary : null;
}

// Only Discord's parsed user/role references, never the message author or body.
export async function messageTags(stores, ids) {
    const keys = ids.filter(id=>typeof id==="string" && /^[1-9][0-9]{0,19}$/.test(id)).slice(0,32).map(id=>id.padStart(20,"0"));
    if(!keys.length) return [];
    const rows = await stores.sql(
        "SELECT coalesce(json_extract(CAST(m.v AS TEXT),'$.guild_id'),json_extract(CAST(c.v AS TEXT),'$.guild_id')) guild, json_extract(CAST(m.v AS TEXT),'$.mentions') users, json_extract(CAST(m.v AS TEXT),'$.mention_roles') roles FROM messages m LEFT JOIN channels c ON substr(c.k,22)=substr(m.k,1,20) WHERE substr(m.k,22) IN ("+keys.map(()=>"?").join(",")+") AND instr(CAST(m.v AS TEXT),'<@')>0",...keys);
    const found = new Map();
    for(const row of rows){
        if(!row.guild)continue;
        for(const [kind,list] of [["",JSON.parse(row.users||"[]")],["&",JSON.parse(row.roles||"[]")]]){
            for(const item of list||[]){
                const id=kind?item:item.id;
                if(typeof id!=="string" || !/^[1-9][0-9]{0,19}$/.test(id))continue;
                const key=id+":"+row.guild;
                if(found.has(key))continue;
                const color=await resolveSurfaceColor(stores,kind?"roleMention":"userMention",row.guild,id);
                found.set(key,[key,color?.primary??0,(color?.secondary??-1)+1,(color?.tertiary??-1)+1].join(":"));
                if(found.size>=64)return [...found.values()];
            }
        }
    }
    return [...found.values()];
}
