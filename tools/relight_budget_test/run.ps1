param([string]$OutDir = (Join-Path $env:TEMP 'ApexRelightBudgetTest'))
# relight_budget.h, offline (read-only: prints to stdout; the compiler's outputs stay in -OutDir)
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
. (Join-Path $repo 'tools/terrain_lighting_test/compiler_env.ps1')
Initialize-TerrainCompiler
New-Item -ItemType Directory -Path $OutDir -Force | Out-Null
$exe = Join-Path $OutDir 'relight_budget_test.exe'
Push-Location $OutDir
try {
    & cl.exe /nologo /std:c++20 /utf-8 /EHsc /W4 /O2 /MT /DNOMINMAX ('/I' + $repo) ('/Fe' + $exe) (Join-Path $PSScriptRoot 'check.cpp')
    if ($LASTEXITCODE -ne 0) { throw 'Relight budget test did not compile' }
    & $exe
    if ($LASTEXITCODE -ne 0) { throw 'Relight budget test failed' }
} finally { Pop-Location }
