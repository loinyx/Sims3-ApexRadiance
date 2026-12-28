param([string]$OutDir=(Join-Path $env:TEMP 'ApexFloorShadowHeightChecks'), [string]$Exe='')
# Floor shadow height offline checks (check.cpp). Optional: -Exe (TS3W.exe or TS3.exe, read only).
$ErrorActionPreference='Stop'
$repo=(Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
New-Item -ItemType Directory -Path $OutDir -Force | Out-Null
. (Join-Path $repo 'tools/terrain_lighting_test/compiler_env.ps1')
Initialize-TerrainCompiler
Push-Location -LiteralPath $OutDir
try {
 & cl.exe /nologo /std:c++20 /EHsc /W4 /O2 /MT /DNOMINMAX ('/I'+(Join-Path $repo 'framework')) ('/I'+$repo) ('/I'+(Join-Path $repo 'vcpkg_installed/x86-windows-static/include')) /Fefloor_shadow_height_checks.exe (Join-Path $PSScriptRoot 'check.cpp')
 if($LASTEXITCODE -ne 0){throw 'Floor shadow height test compilation failed'}
 $runArgs=@()
 if($Exe){$runArgs+=@('--exe',$Exe)}
 & '.\floor_shadow_height_checks.exe' @runArgs
 if($LASTEXITCODE -ne 0){throw 'Floor shadow height checks failed'}
} finally {Pop-Location}
