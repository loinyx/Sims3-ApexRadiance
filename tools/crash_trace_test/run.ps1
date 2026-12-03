param([string]$OutDir=(Join-Path $env:TEMP 'ApexCrashTraceChecks'))
# The crash report's tracing (framework/crash_report.cpp): return addresses with their arguments, the data they point to,
# and the check of the objects the game passes to the device. Read-only: writes the compiler outputs to -OutDir and one
# text file in %TEMP%, which it deletes. /Oy-: RtlCaptureContext on x86 finds its caller through the frame pointer.
$ErrorActionPreference='Stop'
$repo=(Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
New-Item -ItemType Directory -Path $OutDir -Force | Out-Null
. (Join-Path $repo 'tools/terrain_lighting_test/compiler_env.ps1')
Initialize-TerrainCompiler
Push-Location -LiteralPath $OutDir
try {
 & cl.exe /nologo /std:c++20 /EHsc /W4 /O2 /Oy- /MT /DNOMINMAX ('/I'+$repo) ('/I'+(Join-Path $repo 'framework')) /Fecrash_trace_checks.exe (Join-Path $PSScriptRoot 'check.cpp') /link dbghelp.lib user32.lib
 if($LASTEXITCODE -ne 0){throw 'Crash trace check compilation failed'}
 & '.\crash_trace_checks.exe'
 if($LASTEXITCODE -ne 0){throw 'Crash trace checks failed'}
} finally { Pop-Location }
