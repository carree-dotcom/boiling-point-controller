# Builds build\DINPUT.dll and the ASI plugins in build\plugins. With -Test also builds the test DLL and harness.
param([switch]$Test)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$env:PATH = "$root\tools\w64devkit\bin;$env:PATH"
$flags = '-std=gnu11', '-O2', '-Wall', '-Wextra', '-msse2', '-mfpmath=sse', '-mstackrealign', '-static', '-s'
$libs = '-ldxguid', '-luser32', '-lgdi32'
function Invoke-Gcc { & gcc @args; if ($LASTEXITCODE) { throw "gcc failed ($LASTEXITCODE)" } }

New-Item -ItemType Directory -Force "$root\build", "$root\build\test" | Out-Null
Invoke-Gcc @flags -shared -o "$root\build\DINPUT.dll" "$root\src\dinput.c" "$root\src\dinput.def" @libs
Copy-Item "$root\src\controller.ini" "$root\build\controller.ini" -Force
New-Item -ItemType Directory -Force "$root\build\plugins" | Out-Null
Invoke-Gcc @flags -DBPC_ASI -shared -o "$root\build\plugins\controller.asi" "$root\src\dinput.c" "$root\src\asi.def" @libs
Invoke-Gcc @flags -shared -o "$root\build\plugins\hudscale.asi" "$root\src\hudscale.c" "$root\src\asi.def" @libs
Copy-Item "$root\src\controller.ini", "$root\src\hudscale.ini" "$root\build\plugins" -Force
if ($Test) {
    Invoke-Gcc @flags -DBPC_TEST -shared -o "$root\build\test\DINPUT.dll" "$root\src\dinput.c" "$root\test\hooks.c" "$root\src\dinput.def" @libs
    Copy-Item "$root\src\controller.ini" "$root\build\test\controller.ini" -Force
    Invoke-Gcc -std=gnu11 -O1 -Wall -Wno-cast-function-type -msse2 -mstackrealign -static -o "$root\build\test\harness.exe" "$root\test\harness.c" -luser32 -lwinmm
    Invoke-Gcc -std=gnu11 -O1 -Wall -Wno-cast-function-type -Wno-parentheses -msse2 -mstackrealign -static -o "$root\build\test\fit.exe" "$root\test\fit.c"
    Invoke-Gcc -std=gnu11 -O1 -Wall -Wno-cast-function-type -msse2 -mstackrealign -static -o "$root\build\test\hud.exe" "$root\test\hud.c"
    Invoke-Gcc -std=gnu11 -O1 -Wall -Wno-cast-function-type -msse2 -mstackrealign -static -o "$root\build\test\asi.exe" "$root\test\asi.c"
}
Get-ChildItem "$root\build" -Recurse -File | ForEach-Object { "$($_.Length)`t$($_.FullName.Substring($root.Length + 1))" }
