param([ValidateSet('Smoke','Full','Lighting')][string]$Suite = 'Smoke')
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
. (Join-Path $repo 'tools/terrain_lighting_test/compiler_env.ps1')
Initialize-TerrainCompiler
$out = Join-Path $repo 'outputs/checks'
New-Item -ItemType Directory -Path $out -Force | Out-Null
if ($Suite -eq 'Lighting') {
    # Pure lighting harnesses: no captures, no shader package. Each runner compiles its harness and throws on a failure.
    foreach ($name in @('stairwell_bounce_test', 'opening_bounce_test', 'arch_ambient_test', 'lighting_prepare_test', 'render_cost_test', 'lighting_restart_test')) {
        & (Join-Path $repo "tools/$name/run.ps1") -OutDir (Join-Path $out $name) | Tee-Object -FilePath (Join-Path $out ($name + '.txt'))
    }
    Write-Output 'CPU Lighting suite passed. Gameplay validation remains separate.'
    return
}
$cases = @(
    @{ Name='dxt'; Source='tools/dxt_test/dxt_test.cpp'; Implementation='features/dxt_codec.cpp'; Args=@('--blocks','100000') },
    @{ Name='refpack'; Source='tools/refpack_test/refpack_test.cpp'; Implementation='features/refpack_codec.cpp'; Args=@('--quick') },
    @{ Name='cas-sort'; Source='tools/cas_sort_test/cas_sort_test.cpp'; Implementation='features/cas_tri_sort.cpp'; Args=@('--quick') }
)
Push-Location $out
try {
    foreach ($case in $cases) {
        $exe = Join-Path $out ($case.Name + '.exe')
        & cl.exe /nologo /O2 /EHsc /std:c++20 /arch:SSE2 /fp:precise /MT /utf-8 ('/I'+(Join-Path $repo 'features')) ('/Fe:'+ $exe) (Join-Path $repo $case.Source) (Join-Path $repo $case.Implementation)
        if ($LASTEXITCODE -ne 0) { throw "Compilation failed: $($case.Name)" }
        $caseArgs = if ($Suite -eq 'Full') { @() } else { $case.Args }
        & $exe @caseArgs 2>&1 | Tee-Object -FilePath (Join-Path $out ($case.Name + '.txt'))
        if ($LASTEXITCODE -ne 0) { throw "Checks failed: $($case.Name)" }
    }
} finally { Pop-Location }
# High-precision scene: pure logic, and its resolve shader on a native D3D9 device when one exists (SKIP otherwise)
& (Join-Path $repo 'tools/scene_target_test/run.ps1') -OutDir (Join-Path $out 'scene_target') | Tee-Object -FilePath (Join-Path $out 'scene_target.txt')
# Lot Streaming: the shared lot build time's decision, its replay over a synthetic burst, the detailed-lot hysteresis model
& (Join-Path $repo 'tools/lot_streaming_test/run.ps1') -OutDir (Join-Path $out 'lot_streaming') | Tee-Object -FilePath (Join-Path $out 'lot_streaming.txt')
# Shared room solve time: the decision and a replay of the lot lighting update over a synthetic pan
& (Join-Path $repo 'tools/room_solve_share_test/run.ps1') -OutDir (Join-Path $out 'room_solve_share') | Tee-Object -FilePath (Join-Path $out 'room_solve_share.txt')
# Room solve causes (development builds): the counters by camera state, caller, class and room, and their full tables
& (Join-Path $repo 'tools/room_solve_causes_test/run.ps1') -OutDir (Join-Path $out 'room_solve_causes') | Tee-Object -FilePath (Join-Path $out 'room_solve_causes.txt')
# CRT math replaced in hot code (half-float decode, hypot): same bits as the CRT
& (Join-Path $repo 'tools/crt_math_test/run.ps1') -OutDir (Join-Path $out 'crt_math') | Tee-Object -FilePath (Join-Path $out 'crt_math.txt')
# Sims3Performance.ini: the [Patches] values Apex reads and the two lines it changes on the player's click
& (Join-Path $repo 'tools/s3pp_settings_test/run.ps1') -OutDir (Join-Path $out 's3pp_settings') | Tee-Object -FilePath (Join-Path $out 's3pp_settings.txt')
& (Join-Path $repo 'tools/settings_migration_test/run.ps1') -OutDir (Join-Path $out 'settings_migration') | Tee-Object -FilePath (Join-Path $out 'settings_migration.txt')
# Lazy shader restore: every shader read-back and both UP draws settle a pending restore first
& python (Join-Path $repo 'tools/deferred_shader_sites_check.py') --self-check; if ($LASTEXITCODE -ne 0) { throw 'Checks failed: deferred_shader_sites self-check' }
& python (Join-Path $repo 'tools/deferred_shader_sites_check.py') | Tee-Object -FilePath (Join-Path $out 'deferred_shader_sites.txt'); if ($LASTEXITCODE -ne 0) { throw 'Checks failed: deferred_shader_sites' }
& (Join-Path $repo 'tools/shader_refusals_test/run.ps1') -OutDir (Join-Path $out 'shader_refusals') | Tee-Object -FilePath (Join-Path $out 'shader_refusals.txt')
Write-Output "CPU $Suite suite passed. Gameplay and D3D9/DXVK validation remain separate."
