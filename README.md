# RoleColorEverywhere for Sunbird

**0.2.8 preview · Windows x64 · tested with Discord Phoenix 2.0.101321 and Sunbird 0.8.4**

Show role colors on names in voice channels and on @mentions in posted server messages. Enhanced roles get a left-to-right gradient. Single-color roles keep their color. Regular message text stays unchanged.

> [!WARNING]
> **Install and use at your own risk.** This community plugin runs native code inside Phoenix. Phoenix or Sunbird updates can break compatibility, cause crashes, or lead to data loss. Back up your settings first and only approve builds you trust.
>
> Using a modified client may put your Discord account at risk of restrictions, suspension, or a ban. Review [Discord’s Terms of Service](https://discord.com/terms) before installing.

## Install

1. [Download the plugin and source](https://github.com/Arrests-Local/RoleColorEverywhere/archive/refs/heads/main.zip) and extract the ZIP. You need Phoenix with Sunbird already installed.
2. Fully quit Phoenix before upgrading. Open PowerShell in the extracted folder containing Stage-Native.ps1 and run the command below. It verifies the included DLL and copies it into Sunbird’s native directory.
   
   ~~~powershell
   .\Stage-Native.ps1
   ~~~

   For a custom installation, pass -SunbirdHome with the directory containing the plugins folder. If scripts are restricted, manually verify the SHA-256 below and copy voice-color.dll to the native folder using the lowercase hash as its filename followed by .dll.
3. Start Phoenix. In **Settings → Sunbird**, import **role-color-everywhere.js** and enable it. Only approve **Allow Native Code** if you trust the build. Switch channels once to refresh messages that were already open.

**Native DLL SHA-256**  
`6ec898c15820508fd88f8f25b36383da76ab0fbb60f0c3e1ee0242b14fa9f39d`

## Compatibility and privacy

The plugin uses gateway events and local cached role, member and message data. The native library runs inside Phoenix and depends on its text layout. A client update can break rendering or crash Phoenix. Disable the plugin and fully restart Phoenix if that happens. If Phoenix cannot start, move role-color-everywhere.js out of the Sunbird plugins folder while Phoenix is closed.

Missing or conflicting cached colors can leave tags unchanged. Tags longer than 64 code points fall back to one color. Composer behavior is unverified. Member headers, reactors and poll results are still experimental lookup code.

## Development

Use Node.js 22+, the official Zig 0.15.2 Windows x64 distribution and the Windows SDK. Run from the repository root in a disposable checkout. Compiling replaces the DLL, generated plugin and staging hash.

~~~powershell
.\compile.ps1 -Zig C:\zig\zig.exe
node --test *.test.mjs
~~~

Use -Kernel32 to specify an alternate SDK path to the x64 kernel32.lib. For JavaScript-only changes edit the template or modules and run node build.cjs. The published hash above applies only to the bundled build.

Inspired by [Vencord’s RoleColorEverywhere](https://github.com/Vendicated/Vencord/tree/main/src/plugins/roleColorEverywhere). This is an independent community plugin for Sunbird.

## License and liability

Copyright © 2026 Arrests-Local and RoleColorEverywhere contributors.

RoleColorEverywhere for Sunbird is licensed under the [GNU General Public License, version 3 only](LICENSE) (`GPL-3.0-only`). You may use, modify, and redistribute it under those terms.

The plugin is provided **as is, without warranty**, to the extent permitted by applicable law. Sections 15–17 of the [license](LICENSE) explain the warranty disclaimer, limits on liability for damages, and how local law affects those limits.
