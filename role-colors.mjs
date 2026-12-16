function isRgb(value) {
    return Number.isInteger(value) && value >= 0 && value <= 0xffffff;
}

/**
 * Resolve a voice participant's display palette using roles from the same guild.
 * The caller supplies that guild's member record, or null when it is unavailable.
 */
export function resolveVoiceUserColor(guild, member) {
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
