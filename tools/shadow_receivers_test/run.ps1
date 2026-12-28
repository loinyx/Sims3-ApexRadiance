param([Parameter(Mandatory=$true)][string]$Precomp, [string]$OutDir = (Join-Path $env:TEMP 'ApexShadowReceiversTest'))
# Sun Shadows soft edges over the game's shadow receivers, offline (read-only: prints to stdout; the compiler's outputs stay in $OutDir)
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
. (Join-Path $repo 'tools/terrain_lighting_test/compiler_env.ps1')
Initialize-TerrainCompiler
New-Item -ItemType Directory -Path $OutDir -Force | Out-Null
$exe = Join-Path $OutDir 'shadow_receivers_test.exe'
$inc = @('.', 'features', 'framework', 'patches', 'shaders', 'vcpkg_installed/x86-windows-static/include') | ForEach-Object { '/I' + (Join-Path $repo $_) }
Push-Location $OutDir
try {
    & cl.exe /nologo /std:c++20 /utf-8 /EHsc /O1 /MT /DWIN32 /DNDEBUG /DNOMINMAX /D_CRT_SECURE_NO_WARNINGS @inc ('/Fe' + $exe) (Join-Path $PSScriptRoot 'check.cpp') (Join-Path $repo 'features/shader_patches.cpp') d3dcompiler.lib /link /FORCE:UNRESOLVED
    if (-not (Test-Path $exe)) { throw 'Shadow receivers test did not compile' }
    & $exe (Resolve-Path -LiteralPath $Precomp).Path
    if ($LASTEXITCODE -ne 0) { throw 'Shadow receivers test failed' }
} finally { Pop-Location }
