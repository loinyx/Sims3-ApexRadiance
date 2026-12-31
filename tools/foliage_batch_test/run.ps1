param([string]$OutDir = (Join-Path $env:TEMP 'ApexFoliageBatchTest'))
# foliage_batch.h, offline (read-only: prints to stdout; the compiler's outputs stay in -OutDir)
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
. (Join-Path $repo 'tools/terrain_lighting_test/compiler_env.ps1')
Initialize-TerrainCompiler
New-Item -ItemType Directory -Path $OutDir -Force | Out-Null
$exe = Join-Path $OutDir 'foliage_batch_test.exe'
Push-Location $OutDir
try {
    & cl.exe /nologo /std:c++20 /utf-8 /EHsc /W4 /O2 /MT /DNOMINMAX ('/I' + $repo) ('/I' + (Join-Path $repo 'features')) ('/Fe' + $exe) (Join-Path $PSScriptRoot 'check.cpp')
    if ($LASTEXITCODE -ne 0) { throw 'Foliage batch test did not compile' }
    & $exe
    if ($LASTEXITCODE -ne 0) { throw 'Foliage batch test failed' }
} finally { Pop-Location }
