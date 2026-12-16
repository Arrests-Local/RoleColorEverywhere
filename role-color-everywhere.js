// @name RoleColorEverywhere
// @description Show role gradients in voice channels and role colors on @mentions.
// @version 0.2.8
// @platform windows-x86_64
// @permissions gateway native
// @enabled false

function isRgb(value) {
    return Number.isInteger(value) && value >= 0 && value <= 0xffffff;
}

/**
 * Resolve a voice participant's display palette using roles from the same guild.
 * The caller supplies that guild's member record, or null when it is unavailable.
 */
function resolveVoiceUserColor(guild, member) {
    if (!guild?.id || !Array.isArray(guild.roles) || !Array.isArray(member?.roles)) {
        return null;
    }

    const assigned = new Set(member.roles);
    let highest = null;
    let primary = null;

    for (const role of guild.roles) {
        if (role.id === guild.id || !assigned.has(role.id)) continue;

        const color = role.colors?.primary_color ?? role.color;
        if (!isRgb(color) || color === 0) continue;

        if (highest && (role.position < highest.position ||
            (role.position === highest.position && BigInt(role.id) >= BigInt(highest.id)))) {
            continue;
        }

        highest = role;
        primary = color;
    }

    if (!highest) return null;

    const { secondary_color: secondary, tertiary_color: tertiary } = highest.colors ?? {};
    if (!guild.features?.includes("ENHANCED_ROLE_COLORS") || !isRgb(secondary)) {
        return { primary };
    }

    return isRgb(tertiary) ? { primary, secondary, tertiary } : { primary, secondary };
}

const participantQuery = `
    SELECT
        json_extract(CAST(guilds.v AS TEXT), '$.roles') AS guild_roles,
        coalesce(json_extract(CAST(guilds.v AS TEXT), '$.properties.features'), json_extract(CAST(guilds.v AS TEXT), '$.features')) AS guild_features,
        json_extract(CAST(members.v AS TEXT), '$.roles') AS member_roles
    FROM guilds
    JOIN members ON members.k = ?
    WHERE guilds.k = ?
`;

async function resolveCachedParticipant(stores, guildId, userId) {
    const guildKey = guildId.padStart(20, "0");
    const memberKey = guildKey + ":" + userId.padStart(20, "0");
    const [record] = await stores.sql(participantQuery, memberKey, guildKey);
    if (!record) return null;

    const roles = JSON.parse(record.guild_roles);
    const assignedRoles = JSON.parse(record.member_roles);
    return resolveVoiceUserColor({ id: guildId, roles, features: JSON.parse(record.guild_features ?? "[]") }, { roles: assignedRoles });
}



// ID-only adapters for future native surfaces. Never match by display name.
async function resolveSurfaceColor(stores, surface, guildId, targetId) {
    if (![guildId,targetId].every(id => typeof id === "string" && /^[1-9]\d{0,19}$/.test(id))) return null;
    if (["userMention","composerUserMention","reactor","pollVoter"].includes(surface))
        return resolveCachedParticipant(stores,guildId,targetId);
    if (!["roleHeader","roleMention","composerRoleMention"].includes(surface)) return null;
    const [row] = await stores.sql("SELECT json_extract(CAST(v AS TEXT),'$.roles') AS roles, coalesce(json_extract(CAST(v AS TEXT),'$.properties.features'),json_extract(CAST(v AS TEXT),'$.features')) AS features FROM guilds WHERE k = ?",guildId.padStart(20,"0"));
    if (!row) return null;
    return resolveVoiceUserColor({id:guildId,roles:JSON.parse(row.roles),features:JSON.parse(row.features ?? "[]")},{roles:[targetId]});
}

// Input is one parsed inline token. Plain text and message authors have no color override.
async function mentionForeground(stores, guildId, token) {
    if (typeof token !== "string") return null;
    const match = /^<@([!&]?)([1-9][0-9]{0,19})>$/.exec(token);
    if (!match || match[0] !== token) return null;
    const surface = match[1] === "&" ? "roleMention" : "userMention";
    const palette = await resolveSurfaceColor(stores,surface,guildId,match[2]);
    return palette ? 0xff000000 + palette.primary : null;
}

// Only Discord's parsed user/role references, never the message author or body.
async function messageTags(stores, ids) {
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

if (phoenix.native && phoenix.stores) {
    const native = phoenix.native;
    const cacheOnlyUrl = "https://role-color-everywhere.invalid/voice-color.dll";
    let active = true;
    let accountGeneration = 0;
    let library;
    const queue = new Set(), processed = new Map();
    let epoch=0, removeMentions;
    function resetMentions(){
        epoch++;queue.clear();processed.clear();
        if(library!==undefined)native.call(library,"mention_set","");
    }
    async function observeMentions(){
        removeMentions=phoenix.ui.addMessageAccessory({placement:"content",render(ctx){
            const id=ctx.messageId;
            if(active && settings.mentions && id && queue.size<256 && !(processed.get(id)>Date.now()))queue.add(id);
            return null;
        }});
        removeMentions?.update?.();
        let warned=false;
        while(active){
            await phoenix.sleep(200);
            if(!active||!settings.mentions||!queue.size)continue;
            const ids=[...queue].slice(0,32),gen=epoch;
            for(const id of ids)queue.delete(id);
            try{
                const tags=await messageTags(phoenix.stores,ids);
                if(!active||gen!==epoch||!settings.mentions)continue;
                for(const tag of tags)native.call(library,"mention_set",tag);
                for(const id of ids){
                    if(processed.size>=1024)processed.delete(processed.keys().next().value);
                    processed.set(id,Date.now()+60000);
                    if(tags.length)removeMentions?.update?.(id);
                }
            }catch{
                if(!warned)phoenix.log.warn("Could not resolve inline mentions.");
                warned=true;
            }
        }
    }

    const settings = phoenix.settings.define({
        mentions:{type:"switch",title:"Chat Mentions",default:true,
            description:"Apply role gradients to @mentions only.",
            onChange(){resetMentions();removeMentions?.update?.();}},
        voiceUsers: {
            type:"switch", title:"Voice Users", default:true,
            description:"Show role colors and gradients in voice channels. Speaking brightens the name.",
            onChange() {
                accountGeneration++;
                if (library !== undefined) native.call(library,"role_reset");
            }
        }
    });


    phoenix.onUnload(() => {
        active = false; resetMentions(); removeMentions?.();

    });

    phoenix.onAccountSwitch?.(() => { resetMentions();
        accountGeneration++;

        if (library !== undefined) native.call(library, "role_reset");
    });

    async function run() {
        library = await native.load(cacheOnlyUrl, "6ec898c15820508fd88f8f25b36383da76ab0fbb60f0c3e1ee0242b14fa9f39d");
        if(!active)return; observeMentions().catch(()=>phoenix.log.warn("Mention tracking unavailable."));
        let reportedColor = false;
        let reportedCacheError = false;

        while (active) {
            if (!settings.voiceUsers) { await phoenix.sleep(450); continue; }
            const request = native.call(library, "role_next");
            if (request && /^[1-9]\d{0,19}:[1-9]\d{0,19}:[1-9]\d{0,19}$/.test(request)) {
                const [guildId, userId] = request.split(":");
                const generation = accountGeneration;
                let color = null;
                try {
                    color = await resolveCachedParticipant(phoenix.stores, guildId, userId);
                } catch {
                    if (!reportedCacheError) {
                        reportedCacheError = true;
                        phoenix.log.warn("RoleColorEverywhere could not read the Phoenix role cache.");
                    }
                }

                if (active && settings.voiceUsers && generation === accountGeneration) {
                    const accepted = native.call(library, "role_set", [request, color?.primary ?? 0, (color?.secondary ?? -1)+1, (color?.tertiary ?? -1)+1].join(":"));
                    if (accepted === "1" && color && !reportedColor) {
                        reportedColor = true;
                        phoenix.log.info("RoleColorEverywhere resolved a sidebar voice participant’s role color.");
                    }
                }
            }
            await phoenix.sleep(request ? 100 : 450);
        }
    }

    run().catch(error => {
        if (active) phoenix.log.error("RoleColorEverywhere could not load.", String(error));
    });
}








