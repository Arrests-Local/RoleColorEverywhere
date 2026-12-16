const fs = require("node:fs");
const read = path => fs.readFileSync(path,"utf8");
const inline = path => read(path).replace(/^import .*;\r?\n/m,"").replace(/^export /gm,"").trim();
const hash = require("node:crypto").createHash("sha256").update(fs.readFileSync("voice-color.dll")).digest("hex");
const plugin = read("role-color-everywhere.js.in").replace("@RESOLVER@",inline("role-colors.mjs")).replace("@VOICE_CACHE@",inline("voice-cache.mjs")).replace("@SHA256@",hash);
new Function(plugin);
fs.writeFileSync("role-color-everywhere.js",plugin);
