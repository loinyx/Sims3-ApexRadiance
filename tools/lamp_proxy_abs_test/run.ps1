param([string]$OutDir = (Join-Path $env:TEMP 'ApexLampProxyAbsTest'))
# ApexMath::Fabs against std::fabs in the lamp proxy and the learned foliage places, offline (read-only: prints to stdout;
# the compiler's outputs stay in -OutDir)
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
. (Join-Path $repo 'tools/terrain_lighting_test/compiler_env.ps1')
Initialize-TerrainCompiler
New-Item -ItemType Directory -Path $OutDir -Force | Out-Null
$exe = Join-Path $OutDir 'lamp_proxy_abs_test.exe'
Push-Location $OutDir
try {
    & cl.exe /nologo /std:c++20 /utf-8 /EHsc /W4 /O2 /MT /fp:precise /DNOMINMAX ('/I' + $repo) ('/Fe' + $exe) (Join-Path $PSScriptRoot 'check.cpp') (Join-Path $PSScriptRoot 'std_abs.cpp')
    if ($LASTEXITCODE -ne 0) { throw 'Lamp proxy absolute value test did not compile' }
    & $exe
    if ($LASTEXITCODE -ne 0) { throw 'Lamp proxy absolute value test failed' }
} finally { Pop-Location }
