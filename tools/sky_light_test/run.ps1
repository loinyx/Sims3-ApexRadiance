param([string]$OutDir=(Join-Path $env:TEMP 'ApexSkyLightChecks'),[string]$EtherealGlowPackage='',[string]$DirectorsCutPackage='')
# Sky & Light look data, the curve evaluator port, the style compiler and the lighting mod import (check.cpp,
# features/sky_style.cpp, features/sky_style_import.cpp). The import's parity checks need the two source packages (not
# committed): -EtherealGlowPackage <path> -DirectorsCutPackage <path>; else they are skipped.
$ErrorActionPreference='Stop'
$env:APEX_SKY_IMPORT_ETHEREAL_GLOW=$EtherealGlowPackage
$env:APEX_SKY_IMPORT_DIRECTORS_CUT=$DirectorsCutPackage
$repo=(Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
New-Item -ItemType Directory -Path $OutDir -Force | Out-Null
. (Join-Path $repo 'tools/terrain_lighting_test/compiler_env.ps1')
Initialize-TerrainCompiler
Push-Location -LiteralPath $OutDir
try {
 foreach($flavourDefine in @('','/DAPEX_NO_DEV_TOOLS')){ # the developer build and the players' build
  $flavour=@($flavourDefine | Where-Object {$_})
  & cl.exe /nologo /std:c++20 /EHsc /W4 /O2 /arch:SSE2 /fp:precise /MT @flavour ('/I'+(Join-Path $repo 'features')) ('/I'+(Join-Path $repo 'vcpkg_installed/x86-windows-static/include')) /Fesky_light_checks.exe (Join-Path $PSScriptRoot 'check.cpp') (Join-Path $repo 'features/sky_style.cpp') (Join-Path $repo 'features/sky_style_import.cpp') (Join-Path $repo 'features/sky_hours.cpp') (Join-Path $repo 'features/refpack_codec.cpp')
  if($LASTEXITCODE -ne 0){throw 'Sky & Light test compilation failed'}
  & '.\sky_light_checks.exe'
  if($LASTEXITCODE -ne 0){throw "Sky & Light checks failed ($flavourDefine)"}
 }
} finally {Pop-Location}
