param([string]$Zig='zig')
$ErrorActionPreference='Stop'
Push-Location $PSScriptRoot
try {
    $compiler=(Get-Command $Zig -ErrorAction Stop).Source
    $headers=Join-Path (Split-Path -Parent $compiler) 'lib\libc\include\any-windows-any'
    if(!(Test-Path (Join-Path $headers 'windows.h'))){throw 'Use the zig.exe from the official Zig Windows archive (0.14.1).'}
    $null=New-Item -ItemType Directory -Force 'dist'
    & $compiler rc /fo dist/app.res src/app.rc
    if($LASTEXITCODE){throw 'Resource compilation failed'}
    & $compiler cc -target x86_64-windows-gnu -std=c17 -Oz -Wall -Wextra -Wno-missing-field-initializers -Werror -nostdlib -isystem $headers -fno-builtin -DUNICODE -D_UNICODE '-Wl,--subsystem,windows' -s -o dist/DualScreenAlerts.exe src/main.c dist/app.res -lkernel32 -luser32 -lgdi32 -lshell32 -ldwmapi -lshcore -lole32 -lwtsapi32
    if($LASTEXITCODE){throw 'Compilation failed'}
    Get-Item dist/DualScreenAlerts.exe | Select-Object Name,Length
    Write-Output ("SHA256  "+(Get-FileHash dist/DualScreenAlerts.exe -Algorithm SHA256).Hash)
} finally {
    Pop-Location
}
