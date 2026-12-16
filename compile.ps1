param(
    [string]$Zig = "zig",
    [string]$Kernel32 = "C:/Program Files (x86)/Windows Kits/10/Lib/10.0.26100.0/um/x64/kernel32.lib"
)
$ErrorActionPreference = "Stop"
$Zig = (Get-Command $Zig).Source
$lib = Join-Path (Split-Path $Zig) "lib"
if (!(Test-Path $Kernel32)) {throw "Supply -Kernel32 with your Windows SDK x64 kernel32.lib path"}
Push-Location $PSScriptRoot
try {
    & $Zig lld-link /lib /def:crt.def /machine:x64 /out:crt.lib
    if ($LASTEXITCODE) {throw "Cannot create CRT import library"}
    foreach ($name in "voice-color","voice-color-check") {
        & $Zig clang -target x86_64-w64-mingw32 -isystem "$lib/include" -isystem "$lib/libc/include/any-windows-any" -Os -c -nostdlib -fno-stack-protector "$name.c" -o "$name.obj"
        if ($LASTEXITCODE) {throw "Cannot compile $name"}
        & $Zig lld-link /dll /nodefaultlib /entry:DllMain "$name.obj" crt.lib $Kernel32 "/out:$name.dll"
        if ($LASTEXITCODE) {throw "Cannot link $name"}
    }
    node build.cjs
    if ($LASTEXITCODE) {throw "Cannot generate plugin"}
    $hash = (Get-FileHash voice-color.dll).Hash.ToLowerInvariant()
    $stage = Join-Path $PSScriptRoot "Stage-Native.ps1"
    [IO.File]::WriteAllText($stage, ([IO.File]::ReadAllText($stage) -replace '[a-f0-9]{64}', $hash))
} finally { Pop-Location }
