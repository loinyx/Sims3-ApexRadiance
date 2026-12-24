param([string]$OutDir=(Join-Path $env:TEMP 'ApexSunRaysChecks'),[string]$Patch='',[string]$Features='',[string]$Pictures='',[string]$Only='')
$ErrorActionPreference='Stop'
$repo=(Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
if(-not $Patch){$Patch=Join-Path $repo 'patches/sun_rays_patch.cpp'}
New-Item -ItemType Directory -Path $OutDir -Force | Out-Null
$source=[IO.File]::ReadAllText($Patch)
$end=$source.IndexOf('class SunRaysPatch')
if($end -lt 0){throw 'The pass was not found in the patch'}
$diag=$source.IndexOf('std::string SunRays::DiagText()'); $stop=$source.IndexOf('APEX_REGISTER_FEATURE',$end)
$report=if($diag -gt $end){$source.Substring($diag,$stop-$diag)}else{'std::string SunRays::DiagText() { return std::string(32, 0x20); }'}
[IO.File]::WriteAllText((Join-Path $OutDir 'sun_rays_pass.inc'),$source.Substring(0,$end))
[IO.File]::WriteAllText((Join-Path $OutDir 'sun_rays_report.inc'),$report)
. (Join-Path $repo 'tools/terrain_lighting_test/compiler_env.ps1')
Initialize-TerrainCompiler
$include=@($OutDir)+@($Features | Where-Object {$_})+@($PSScriptRoot,$repo,(Join-Path $repo 'framework'),(Join-Path $repo 'features'),(Join-Path $repo 'patches'),(Join-Path $repo 'third_party'),(Join-Path $repo 'vcpkg_installed/x86-windows-static/include')) | ForEach-Object {'/I'+$_}
Push-Location -LiteralPath $OutDir
try {
 $defs=@(if($source.Contains('OnPsConstants(')){'/DREADS_PS_CONSTANTS'};if($source.Contains('ObserveReissuedDraws(kLogName)')){'/DREADS_REISSUED_DRAWS'};if($source.Contains('void DrawDust(')){'/DDRAWS_DUST'})
 & cl.exe /nologo /std:c++20 /EHsc /O2 /MT /W0 /utf-8 $defs $include '/Fesun_rays_check.exe' (Join-Path $PSScriptRoot 'sun_rays_check.cpp') /link d3d9.lib d3dcompiler.lib user32.lib
 if($LASTEXITCODE){throw 'compilation failed'}
 & (Join-Path $OutDir 'sun_rays_check.exe') $(if($Pictures){$Pictures}else{'-'}) $Only
 if($LASTEXITCODE){throw 'the check failed'}
} finally {Pop-Location}
