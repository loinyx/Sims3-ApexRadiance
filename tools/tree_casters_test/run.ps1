param([string]$OutDir=(Join-Path $env:TEMP 'ApexTreeCasterChecks'))
# Sun Shadows: Tree shadows on plants caster selection (check.cpp)
$ErrorActionPreference='Stop'
$repo=(Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
New-Item -ItemType Directory -Path $OutDir -Force | Out-Null
. (Join-Path $repo 'tools/terrain_lighting_test/compiler_env.ps1')
Initialize-TerrainCompiler
Push-Location -LiteralPath $OutDir
try {
 & cl.exe /nologo /std:c++20 /EHsc /W4 /O2 /arch:SSE2 /fp:precise /MT ('/I'+(Join-Path $repo 'features')) /Fetree_casters_checks.exe (Join-Path $PSScriptRoot 'check.cpp')
 if($LASTEXITCODE -ne 0){throw 'Tree casters test compilation failed'}
 & '.\tree_casters_checks.exe'
 if($LASTEXITCODE -ne 0){throw 'Tree casters checks failed'}
} finally {Pop-Location}
