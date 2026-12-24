# Offline checks of the in-game runner: no game, nothing installed, scratch files under %TEMP% only.
# Covers the TOML switches, the ABBA load order, the log pass rule, the frame statistics, one result row per load, the
# exit codes, the start-up watch on a stand-in game, log and agent marker, every job file, and the mailbox client
# against an in-process stand-in for the game's agent (same layout, same magic).
#   ./tools/ingame_runner/selftest.ps1
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'runner_lib.ps1')
$script:checks = 0; $script:failures = 0
function Check([bool]$Ok, [string]$What) { $script:checks++; if (-not $Ok) { $script:failures++; Write-Output "FAIL: $What" } }

# TOML: replace a key, add a key to an existing table, add a table, leave other tables alone
$t = "[ui]`r`ndeveloper_mode = false`r`n`r`n[patches.FastMemory]`r`nenabled = true`r`nspin = 4`r`n`r`n[patches.Other]`r`nenabled = true`r`n"
$r = Set-TomlValue $t 'patches.FastMemory' 'enabled' $false
Check ($r -match '\[patches\.FastMemory\]\r\nenabled = false\r\nspin = 4') 'existing key replaced in place'
Check ($r -match '\[patches\.Other\]\r\nenabled = true') 'other table unchanged'
$r = Set-TomlValue $t 'patches.Other' 'budget_ms' 3.5
Check ($r -match '\[patches\.Other\]\r\nbudget_ms = 3\.5\r\nenabled = true') 'missing key added under its table'
$r = Set-TomlValue $t 'patches.ResourceLookupCache' 'enabled' $true
Check ($r.TrimEnd().EndsWith("[patches.ResourceLookupCache]`r`nenabled = true")) 'missing table appended'
Check ((Set-TomlValue '' 'ui' 'developer_mode' $true) -eq "[ui]`r`ndeveloper_mode = true`r`n") 'empty file'
Check ((ConvertTo-TomlLiteral 'a"b\c') -eq '"a\"b\\c"') 'string escaping'
$o = '{ "patches.A": { "enabled": false }, "ui": { "developer_mode": true } }' | ConvertFrom-Json
$r = Set-TomlOverrides $t $o
Check ($r -match '\[patches\.A\]\r\nenabled = false' -and $r -match 'developer_mode = true') 'overrides from job JSON'
$r = Set-TomlOverrides $t ('{ "patches.Empty": {}, "patches.Other": {} }' | ConvertFrom-Json)
Check ($r.TrimEnd().EndsWith('[patches.Empty]') -and ([regex]::Matches($r, 'patches\.Other')).Count -eq 1) 'an empty table is written, and once'
$t2 = "[ patches.FastMemory ]  # tuned`r`nenabled = true`r`n[patches.Other] # x`r`nenabled = true`r`n"
$r = Set-TomlValue (Set-TomlValue $t2 'patches.FastMemory' 'enabled' $false) 'patches.Other' 'enabled' $false
Check ($r -match '\[ patches\.FastMemory \]  # tuned\r\nenabled = false' -and $r -match '\[patches\.Other\] # x\r\nenabled = false' -and ([regex]::Matches($r, 'patches\.')).Count -eq 2) 'header with spaces or a comment found, no duplicate table'

# Load order
$job = '{ "id": "x", "variants": { "off": {}, "on": {} } }' | ConvertFrom-Json
Check ((@(Get-JobLoads $job -AB | ForEach-Object Variant) -join ',') -eq 'off,on,on,off') 'ABBA order'
Check ((@(Get-JobLoads $job | ForEach-Object Variant) -join ',') -eq 'on') 'default is the last variant'
Check ((@(Get-JobLoads $job -Variant off | ForEach-Object Name) -join ',') -eq 'x-1-off') 'one variant'
$failed = $false; try { Get-JobLoads $job -Variant nope | Out-Null } catch { $failed = $true }
Check $failed 'unknown variant refused'

# Log pass rule
$log = @('12:00:00.000 [INFO] [Patches] 21 features: A, B', '12:00:01.000 [INFO] [ResourceCache] On: FindProvider 0x004AFFC0',
         '12:00:02.000 [ERROR] [ObjectIndex] Verification mismatch: manager 1; the index turns itself off for this session')
$c = Test-ApexLog $log @('\[ResourceCache\] On:') $script:DefaultFailPatterns
Check (-not $c.Ok -and $c.Failures.Count -eq 1 -and $c.Missing.Count -eq 0) 'mismatch fails the load'
$c = Test-ApexLog $log[0..1] @('\[ResourceCache\] On:', '\[FileListCache\] On:') $script:DefaultFailPatterns
Check (-not $c.Ok -and $c.Missing -contains '\[FileListCache\] On:') 'missing expected line fails the load'
Check (Test-ApexLog $log[0..1] @('\[ResourceCache\] On:') $script:DefaultFailPatterns).Ok 'clean log passes'
foreach ($bad in '12:00:03.000 [WARNING] [SceneBudget] Node 0x0a0b0c0d was found destroyed but still queued in a drain; unlinked and skipped (please report)',
                 '12:00:03.000 [WARNING] [LotLightingMotion] Lot build slice left as it is (the code at 0x00123456 differs or could not be written)',
                 '12:00:03.000 [WARNING] [RoomLightQueue] Could not put back the game code at 0x123456',
                 '12:00:03.000 [INFO] [RoomLightQueue] Stopped, but some game code could not be put back') {
    Check (-not (Test-ApexLog @($bad) @() $script:DefaultFailPatterns).Ok) "fails a load: $($bad.Substring(13, 40))"
}
# a job's own fail patterns: the start-up line of a routing entry another mod already hooks passes, the feature's failures fail
$startup = @('12:00:00.000 [ERROR] [Transition routing] Pattern not found (memory_patch.cpp:367)',
             '12:00:00.001 [WARNING] [TransitionCalls] Transition routing unavailable or already changed; other observers remain independent.')
foreach ($id in 'night-lot-switch-pan', 'room-solve-share-pan') {
    $jf = @((Get-Content -LiteralPath (Join-Path $PSScriptRoot "jobs/$id.json") -Raw | ConvertFrom-Json).fail)
    Check (Test-ApexLog $startup @() $jf).Ok "${id}: the hooked routing entry's start-up lines pass"
}
$jf = @((Get-Content -LiteralPath (Join-Path $PSScriptRoot 'jobs/night-lot-switch-pan.json') -Raw | ConvertFrom-Json).fail)
Check (-not (Test-ApexLog @('12:00:02.000 [ERROR] [RtOutdoorLamps] Active lot tracker could not attach') @() $jf).Ok) 'night-lot-switch-pan: another ERROR fails'
$jf = @((Get-Content -LiteralPath (Join-Path $PSScriptRoot 'jobs/room-solve-share-pan.json') -Raw | ConvertFrom-Json).fail)
foreach ($bad in '12:00:03.000 [WARNING] [LotLightingMotion] Shared room solve time left off: the lot pass call: busy',
                 '12:00:03.000 [ERROR] [RoomSolveShare] The room solve call could not be put back; the gate stays in place and passes every call through') {
    Check (-not (Test-ApexLog @($bad) @() $jf).Ok) "room-solve-share-pan fails: $($bad.Substring(13, 40))"
}

# Frame statistics: 100 focused frames of 16 ms, one of 120 ms, 10 unfocused frames that do not count
$csv = Join-Path ([IO.Path]::GetTempPath()) ('apex-ingame-selftest-' + [Guid]::NewGuid().ToString('N') + '.csv')
$rows = @('epochMs,qpcMs,frameMs,workMs,fg') + (1..100 | ForEach-Object { "$_,$_,16,5,1" }) + @('101,101,120,5,1') + (1..10 | ForEach-Object { "$_,$_,33,5,0" })
try {
    Set-Content -LiteralPath $csv -Value $rows
    $f = Get-FrameStats $csv
    Check ($f.Frames -eq 101 -and $f.P50 -eq 16 -and $f.Max -eq 120) 'frame percentiles over focused frames'
    Check ([math]::Abs($f.Over50PerMin - (1 / (1720 / 60000))) -lt 0.1) 'long frames per minute'
} finally { Remove-Item -LiteralPath $csv -ErrorAction SilentlyContinue }

# Pair statistics: exact Poisson (Garwood) and Clopper-Pearson intervals, verdict rule, loads needed
$ci = Get-PoissonCI 0; Check ($ci[0] -eq 0 -and [math]::Abs($ci[1] - 3.689) -lt 0.001) 'Garwood k=0'
$ci = Get-PoissonCI 10; Check ([math]::Abs($ci[0] - 4.795) -lt 0.001 -and [math]::Abs($ci[1] - 18.39) -lt 0.01) 'Garwood k=10'
$ci = Get-PoissonCI 2000; Check ($ci[0] -gt 1900 -and $ci[1] -lt 2100) 'Garwood k=2000 without overflow'
$ci = Get-BinomialCI 5 10; Check ([math]::Abs($ci[0] - 0.187) -lt 0.001 -and [math]::Abs($ci[1] - 0.813) -lt 0.001) 'Clopper-Pearson 5/10'
Check ((Compare-Rates 20 100 2 100 'on').Verdict -eq 'fewer with on') '2 vs 20 events: fewer'
Check ((Compare-Rates 4 100 3 100 'on').Verdict -eq 'not enough events (7 < 10)') '3 vs 4 events: not enough'
Check ((Compare-Rates 33 100 30 100 'on').Verdict -eq 'no clear difference') '30 vs 33 events: no clear difference'
Check ((Compare-Rates 10 100 40 100 'on').Verdict -eq 'more with on') '40 vs 10 events: more'
$c = Compare-Rates 10 100 40 100 'on'; Check ([math]::Abs($c.Diff.Est - 3) -lt 1e-9 -and $c.Ratio.Est -eq 4 -and $c.Ratio.Lo -gt 1) 'difference and ratio'
Check ((Get-LoadsNeeded 5.4 0.3 3.5) -eq 80 -and $null -eq (Get-LoadsNeeded 0 0.3 3.5)) 'loads needed for a 30% cut'
Check ((Get-TailPercentile @(60, 80, 400) 1000 99) -eq $null -and (Get-TailPercentile @(60, 80, 400) 1000 99.9) -eq 400) 'percentile from the tail'

# Real hitches only: a fixture profile of 120 s with every exclusion reason
$fx = Join-Path ([IO.Path]::GetTempPath()) ('apex-ingame-selftest-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $fx | Out-Null
try {
    $base = Join-Path $fx 'measure3'
    Set-Content -LiteralPath "$base-seconds.csv" -Value (@('iters,maxIterMs,publishes,t') + (1..120 | ForEach-Object { "30,40,30,$($_ * 1000)" }))
    $h = @(@{ t = 30000; wallMs = 400; steps = 1; n = 50 },     # first minute
           @{ t = 70000; wallMs = 350; steps = 1; n = 100 },    # real
           @{ t = 80000; wallMs = 500; steps = 1; n = 120 },    # inside the camera_pan step
           @{ t = 95000; wallMs = 1200; steps = 0; n = 150 },   # save or load
           @{ t = 100000; wallMs = 300; steps = 1; n = 160 },   # agent call
           @{ t = 110000; wallMs = 60; steps = 1; n = 170 },    # real
           @{ t = 119500; wallMs = 200; steps = 1; n = 180 })   # profiler edge
    Set-Content -LiteralPath "$base-hitches.jsonl" -Value ($h | ForEach-Object { $_ | ConvertTo-Json -Compress })
    $g = @(@{ t0 = 69600; t1 = 70050; gapMs = 450; prevGapMs = 30; n = 100; iters = 1 },   # the 350 ms iteration inside: real
           @{ t0 = 105000; t1 = 105400; gapMs = 400; prevGapMs = 30; n = 200; iters = 3 }, # no slow iteration, 3 iterations
           @{ t0 = 106000; t1 = 106200; gapMs = 200; prevGapMs = 30; n = 210; iters = 1 }) # no slow iteration: render-paced
    Set-Content -LiteralPath "$base-freezes.jsonl" -Value ($g | ForEach-Object { $_ | ConvertTo-Json -Compress })
    $head = 'epochMs,qpcMs,frameMs,workMs,fg,loadMs,idleMs,svcMs,consumeMs,captureMs,rcbMs,beginMs,drawMs,presentMs,postMs,endMs,otherMs,consumes,tryFail,notReady,drains,msgs,svc1,svc1Ms,svc2,svc2Ms,svc3,svc3Ms'
    # one slow frame at 70092 ms led by the services stage (Canvas 60 of its 80 ms)
    $fr = @($head) + (1..3600 | ForEach-Object { $q = $_ * 33
        if ($q -eq 70092) { "$q,$q,120,5,0,0,na,90,10,3,1,1,20,2,1,1,1,1,0,0,1,4,Canvas,60,UTFWin,20,," } else { "$q,$q,33,5,0,0,na,5,1,3,1,1,20,2,1,1,1,1,0,0,1,4,Canvas,2,,,," } })
    Set-Content -LiteralPath "$base-frames.csv" -Value $fr
    # the same collection types run.ps1 passes (List[object])
    $cmds = New-Object System.Collections.Generic.List[object]
    $cmds.Add([pscustomobject]@{ label = 'camera_pan'; kind = 'step'; t0 = 79000; t1 = 79500 }); $cmds.Add([pscustomobject]@{ label = 'game_state'; kind = 'call'; t0 = 99900; t1 = 99950 })
    $quiet = New-Object System.Collections.Generic.List[object]
    $quiet.Add([pscustomobject]@{ t = 1000; game = 30; other = 50 }); $quiet.Add([pscustomobject]@{ t = 90000; game = 30; other = 2 })
    $m = Get-Measurement $base 120 $cmds $quiet
    Check ($m.RealMin -eq 0.75) "real minutes leave excluded rows (got $($m.RealMin))"
    Check (($m.Walls -join ',') -eq '350,60' -and $m.Sim.Hitches -eq 2) 'only real iterations count'
    Check ($m.Excluded['first minute'].N -eq 1 -and $m.Excluded['profiler edge'].N -eq 1 -and $m.Excluded['harness step'].N -eq 2 -and $m.Excluded['agent call'].N -eq 1) 'iterations excluded by reason'
    Check ($m.Harness['camera_pan'].N -eq 1 -and $m.Harness['save or load (iteration without a sim step)'].N -eq 1 -and $m.Harness['game_state'].N -eq 1) 'harness commands reported as their own cost'
    Check (($m.Gaps -join ',') -eq '450' -and $m.GapsExcluded['render-paced'].N -eq 2) 'publish gaps without a slow iteration are render-paced'
    $m2 = Get-Measurement $base 120 $cmds $quiet -NoInactiveIdle
    Check (($m2.Gaps -join ',') -eq '450,400' -and $m2.GapsExcluded['render-paced'].N -eq 1) 'NoInactiveIdle: a gap over 3 iterations stays real'
    Check ($null -eq $m.Invalid) 'clean load is valid'
    Check ($m.FramesExcluded['first minute'].N -gt 0 -and $m.FramesExcluded['harness step'].N -gt 0 -and $m.Frames.Frames -lt 3601) 'frames in excluded windows leave the frame stats'
    Check ($m.SlowFrames.N -eq 1 -and $m.SlowFrames.Stages[0].Stage -eq 'services' -and $m.SlowFrames.Stages[0].Lead -eq 1 -and $m.SlowFrames.Services[0].Service -eq 'Canvas') 'slow frame led by the services stage, Canvas first'
    Check ((Get-Measurement $base 600 $cmds $quiet).Invalid -match 'cut short') 'profile shorter than 80% is invalid'
    Check ((Get-Measurement $base 120 $cmds @([pscustomobject]@{ t = 90000; game = 30; other = 15 })).Invalid -match 'noisy machine') 'other programs >= 10% make the load invalid'
    Check ((Get-Measurement $base 120 $cmds $quiet -Crash 'crash report written').Invalid -match 'crash') 'a crash makes the load invalid'
    Check ($null -eq (Get-Measurement (Join-Path $fx 'none') 120 @() @())) 'no profile, no measurement'
} finally { Remove-Item -LiteralPath $fx -Recurse -Force -ErrorAction SilentlyContinue }

# The bridge server's CPU counts as the game's: per process, a new process from zero, a gone one dropped
Check ((Get-HelperTicksDelta @{ 1 = 100L; 2 = 50L } @{ 1 = 160L; 3 = 30L }) -eq 90) 'helper CPU: delta per process id'
Check ((Get-HelperTicksDelta $null @{ 1 = 40L }) -eq 40 -and (Get-HelperTicksDelta @{ 1 = 5L } @{}) -eq 0) 'helper CPU: no previous sample, no process'

# Results page
$res = @([pscustomobject]@{ Name = 'x-1-off'; JobId = 'x'; Variant = 'off'; Ok = $true; Closed = 'quit'; Frames = $f; Sim = $null; Notes = @() },
         [pscustomobject]@{ Name = 'x-2-on'; JobId = 'x'; Variant = 'on'; Ok = $false; Closed = 'quit'; Frames = $null; Sim = $null; Notes = @('log: a|b') })
$md = Format-Results $res 'Self-test'
Check ($md -match '\| x-2-on \| FAIL \|' -and $md -match '## x: A/B' -and $md -match 'log: a/b') 'results page'
$res = @([pscustomobject]@{ Name = 'x-1-off'; JobId = 'x'; Variant = 'off'; Ok = $true; Closed = 'quit'; Frames = $m.Frames; Sim = $m.Sim; M = $m; Notes = @() },
         [pscustomobject]@{ Name = 'x-2-on'; JobId = 'x'; Variant = 'on'; Ok = $true; Closed = 'quit'; Frames = $m2.Frames; Sim = $m2.Sim; M = $m2; Notes = @() },
         [pscustomobject]@{ Name = 'x-3-on'; JobId = 'x'; Variant = 'on'; Ok = $true; Closed = 'quit'; Frames = $null; Sim = $null; M = [pscustomobject]@{ RealMin = 1; Invalid = 'noisy machine (x)'; HasFreezes = $false }; Notes = @() })
$md = Format-Results $res 'Self-test'
Check ($md -match '### x-1-off' -and $md -match '\| harness step \| 2 \|' -and $md -match '\| camera_pan \| 1 \|' -and $md -match '\| services \| 1 \|') 'load detail: excluded, harness cost, slow frames'
Check ($md -match '\| iterations \| 300 \| 1, ' -and $md -match '\| visible freezes \| 300 \|' -and $md -match 'not enough events \(3 < 10\)') 'pair rows with intervals and the verdict rule'
Check ($md -match 'Left out \(invalid\): x-3-on \(noisy machine' -and $md -match 'INVALID: noisy') 'invalid loads named and left out of the pair'
$res = @([pscustomobject]@{ Name = 'y-1-off'; JobId = 'y'; Variant = 'off'; Ok = $true; Closed = 'quit'; Frames = $null; Sim = $null; Notes = @(); Info = @('largest free block 900 MB (after the pan)'); FreeMB = 900 },
         [pscustomobject]@{ Name = 'y-2-on'; JobId = 'y'; Variant = 'on'; Ok = $true; Closed = 'quit'; Frames = $null; Sim = $null; Notes = @(); Info = @('1 *.mp4 in captures: a.mp4 1.50 MB'); FreeMB = 880 },
         [pscustomobject]@{ Name = 'y-3-on'; JobId = 'y'; Variant = 'on'; Ok = $true; Closed = 'quit'; Frames = $null; Sim = $null; Notes = @(); FreeMB = 860 })
$md = Format-Results $res 'Self-test'
Check ($md -match '\| y-1-off \| pass \|.*largest free block 900 MB' -and $md -match 'a\.mp4 1\.50 MB' -and $md -match '\| on \| 2 \| 2 \| .* \| 870 \|') 'memory and file readings in the notes, free block mean per variant'

# Results: progress lines go to the host, so a load returns exactly one row; exit code 0 / 1 / 2
function Test-Load { Say 'starting the game'; Say '  test agent: 30 s'; [pscustomobject]@{ Name = 'x-1-on'; Ok = $false } }
$rows = @(Test-Load 6>$null)
Check ($rows.Count -eq 1 -and $rows[0].Name -eq 'x-1-on') 'one result row per load (no status lines in the results)'
$pass = [pscustomobject]@{ Ok = $true }; $fail = [pscustomobject]@{ Ok = $false }
Check ((Get-RunExitCode @($pass, $pass) 2) -eq 0) 'exit 0 when every load passed'
Check ((Get-RunExitCode @($pass, $fail) 2) -eq 1) 'exit 1 when a load failed'
Check ((Get-RunExitCode @($pass) 2) -eq 2 -and (Get-RunExitCode @() 1) -eq 2) 'exit 2 when the run stopped early'
Check ((Get-RunExitCode @($pass, $pass) 2 $true) -eq 2) 'exit 2 when the check after the last load failed'
Check ((Get-RunExitCode @($pass, $pass) 2 $false $true) -eq 3) 'exit 3 when files are still to put back'

# Backup, lock and restore on stand-in game files: an interrupted run, a file that cannot be put back, the job's save
# folder and Apex Radiance's own files
$sb = Join-Path ([IO.Path]::GetTempPath()) ('apex-ingame-selftest-' + [Guid]::NewGuid().ToString('N'))
$held = $null
try {
    $state = Join-Path $sb 'state'; $run = Join-Path $state 'run1'; $game = Join-Path $sb 'game'
    New-Item -ItemType Directory -Path (Join-Path $game 'Saves/Town.sims3'), (Join-Path $game 'Apex Radiance') -Force | Out-Null
    $f = @{ toml = 'Apex Radiance/ApexRadiance.toml'; asi = 'ApexRadiance.asi'; log = 'Apex Radiance/ApexRadiance_LOG.txt'; crash = 'Apex Radiance/ApexRadiance_Crash.txt'
            hitches = 'Apex Radiance/ApexRadiance_Hitches.txt'; cache = 'Apex Radiance/ApexRadiance_ShaderCache.bin'; agent = 'Mods/Packages/ApexTestAgent.package'; save = 'Saves/Town.sims3' }
    $p = @{}; foreach ($k in $f.Keys) { $p[$k] = Join-Path $game $f[$k] }
    foreach ($k in 'toml', 'asi', 'log', 'crash', 'cache') { Set-Content -LiteralPath $p[$k] -Value "player $k" }
    Set-Content -LiteralPath (Join-Path $p.save 'Town.nhd') -Value 'player save'
    $paths = @($p.toml, $p.asi, $p.agent, $p.log, $p.crash, $p.hitches, $p.cache, $p.save)

    New-Item -ItemType Directory -Path $run -Force | Out-Null
    Enter-RunLock $state $run
    $man = New-RunBackup $run $paths
    Check (@($man | Where-Object existed).Count -eq 6 -and @($man | Where-Object folder).Count -eq 1) 'backup lists files, missing files and the save folder'
    $why = $null; try { Enter-RunLock $state (Join-Path $state 'run2') } catch { $why = $_.Exception.Message }
    Check ($why -match 'in progress') 'a second run started mid-run refuses'

    # the test run: everything replaced, new files written, the save touched
    foreach ($k in 'toml', 'asi', 'log', 'crash', 'cache', 'hitches') { Set-Content -LiteralPath $p[$k] -Value "test $k" }
    New-Item -ItemType Directory -Path (Split-Path $p.agent) -Force | Out-Null; Set-Content -LiteralPath $p.agent -Value 'agent'
    Set-Content -LiteralPath (Join-Path $p.save 'Town.nhd') -Value 'overwritten'; Set-Content -LiteralPath (Join-Path $p.save 'extra.tmp') -Value 'x'

    # power loss: the marker stays with a runner process that no longer exists
    $dead = Start-Process -FilePath (Get-Process -Id $PID).Path -ArgumentList '-NoProfile', '-Command', 'exit' -PassThru -WindowStyle Hidden; $dead.WaitForExit()
    $mk = Get-PendingRun $state; $mk.pid = $dead.Id
    Set-Content -LiteralPath (Join-Path $state 'restore-pending.json') -Value ($mk | ConvertTo-Json -Compress)
    $why = $null; try { Enter-RunLock $state (Join-Path $state 'run2') } catch { $why = $_.Exception.Message }
    Check ($why -match [regex]::Escape("-Restore '$run'")) 'after an interrupted run the next run refuses and points to -Restore'

    # a file still held by a closing game: the others are put back, the held one is reported, the lock stays
    $held = [IO.File]::Open($p.asi, 'Open', 'ReadWrite', 'None')
    $r = Restore-RunBackup $run 2 50
    Check ($r.Pending.Count -eq 1 -and $r.Pending[0].path -eq $p.asi -and $r.Restored -eq 7) 'one held file stays pending, the rest are put back'
    Check ((Get-Content -LiteralPath $p.toml) -eq 'player toml' -and -not (Test-Path -LiteralPath $p.agent)) 'settings put back, installed agent removed'
    Check ((Get-Content -LiteralPath (Join-Path $p.save 'Town.nhd')) -eq 'player save' -and -not (Test-Path -LiteralPath (Join-Path $p.save 'extra.tmp'))) 'save folder put back as it was'
    Check ((Get-Content -LiteralPath $p.log) -eq 'player log' -and (Get-Content -LiteralPath $p.crash) -eq 'player crash' -and (Get-Content -LiteralPath $p.cache) -eq 'player cache' -and -not (Test-Path -LiteralPath $p.hitches)) 'Apex log, crash report, shader cache back; new hitch log removed'
    Check ($null -ne (Get-PendingRun $state)) 'lock kept while a file is pending'

    $held.Dispose(); $held = $null
    Set-Content -LiteralPath $p.toml -Value 'player changed it later'
    $r = Restore-RunBackup $run 2 50
    Check ($r.Pending.Count -eq 0 -and $r.Restored -eq 1 -and (Get-Content -LiteralPath $p.asi) -eq 'player asi') 'second restore puts back only what was pending'
    Check ((Get-Content -LiteralPath $p.toml) -eq 'player changed it later') 'entries already put back are not copied again'
    Exit-RunLock $state $run
    Check ($null -eq (Get-PendingRun $state) -and (Restore-RunBackup $run 1 0).Already) 'lock removed; the manifest is used up'
} finally { if ($held) { $held.Dispose() }; Remove-Item -LiteralPath $sb -Recurse -Force -ErrorAction SilentlyContinue }
$tmp = Join-Path ([IO.Path]::GetTempPath()) ('apex-ingame-selftest-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $tmp | Out-Null
try {
    # a run that cannot start ends non-zero (here: no TS3W.exe in -GameBin)
    $runArgs = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $PSScriptRoot 'run.ps1'), '-Job', (Join-Path $PSScriptRoot 'jobs/smoke.json'), '-GameBin', $tmp)
    $p = Start-Process -FilePath (Get-Process -Id $PID).Path -ArgumentList ($runArgs | ForEach-Object { '"' + $_ + '"' }) -Wait -PassThru -WindowStyle Hidden
    Check ($p.ExitCode -ne 0) "run.ps1 exits non-zero when it cannot run (exit $($p.ExitCode))"

    # Start-up watch: observations of a stand-in game (this process), log, marker and mailbox
    $started = (Get-Date).AddSeconds(-5)
    $log = Join-Path $tmp 'ApexRadiance_LOG.txt'
    $o = Get-StartObservation (Get-Process -Id $PID) $log $tmp $started $null
    Check ($o.Alive -and $o.LogBytes -eq -1 -and -not $o.Features -and -not $o.Marker -and -not $o.Found) 'observation before Apex and the agent'
    Set-Content -LiteralPath $log -Value @('12:00:00.000 [INFO] [Main] Loaded as ApexRadiance.asi', '12:00:20.000 [INFO] [Main] Features started')
    Set-Content -LiteralPath (Join-Path $tmp 'ScriptError_1234.xml') -Value '<ApexTestAgent version="1.0.1" stage="loaded" commands="ok" />'
    Set-Content -LiteralPath (Join-Path $tmp 'ScriptError_9999.xml') -Value '<ScriptError>another mod</ScriptError>'
    $o = Get-StartObservation (Get-Process -Id $PID) $log $tmp $started ([pscustomobject]@{ Found = $true; Heartbeat = 7 })
    Check ($o.LogBytes -gt 0 -and $o.Features -and $o.Marker -match 'stage="loaded"' -and $o.Found -and $o.Beat -eq 7) 'observation of log, marker and heartbeat'
    $o = Get-StartObservation (Get-Process -Id $PID) $log $tmp (Get-Date).AddMinutes(1) $null
    Check ($o.LogBytes -eq -1 -and -not $o.Marker) 'files from an earlier start do not count'

    # the rules, one 30 s check per observation
    function Obs([double]$Sec, [double]$Cpu, [long]$Log = 100, [bool]$Features = $false, [string]$Marker = $null, [bool]$Alive = $true) {
        [pscustomobject]@{ Sec = $Sec; Alive = $Alive; ExitCode = 3; Cpu = $Cpu; LogBytes = $Log; Features = $Features; Marker = $Marker; Found = $false; Beat = $null }
    }
    function Run-Watch($List) { $st = @{}; foreach ($x in $List) { $why = Step-StartWatch $st $x; if ($why) { return $why } }; return $null }
    Check ($null -eq (Run-Watch @((Obs 30 5), (Obs 60 9 200 $true), (Obs 90 14 300 $true '<a/>')))) 'healthy start keeps waiting'
    Check ((Run-Watch @((Obs 30 5 -1), (Obs 60 9 -1))) -match 'ApexRadiance.asi did not load') 'no Apex log after 60 s'
    Check ((Run-Watch @((Obs 30 5), (Obs 60 5 0 $false $null $false))) -match 'closed .*exit code 3') 'game closed'
    Check ((Run-Watch @((Obs 30 5), (Obs 60 5.5), (Obs 90 5.9))) -match 'no progress for 60 s') 'two flat checks fail'
    Check ($null -eq (Run-Watch @((Obs 30 5), (Obs 60 5.5), (Obs 90 9)))) 'one flat check is tolerated'
    Check ((Run-Watch @((Obs 30 5 100 $true), (Obs 60 9 200 $true), (Obs 90 13 300 $true), (Obs 120 17 400 $true))) -match 'did not load: no ApexTestAgent marker') 'agent not loaded 90 s after the features'
    Check ((Run-Watch @((Obs 30 5 100 $true), (Obs 120 17 400 $true '<ApexTestAgent stage="loaded" />'))) -match 'loaded \(<ApexTestAgent.*mailbox was not found') 'agent loaded, mailbox not found'
    $noApex = { param($List) $st = @{}; foreach ($x in $List) { $why = Step-StartWatch $st $x -NoApex; if ($why) { return $why } }; return $null }
    Check ($null -eq (& $noApex @((Obs 30 5 -1), (Obs 60 9 -1), (Obs 90 13 -1)))) 'without the mod a missing log is fine'
    Check ((& $noApex @((Obs 120 17 -1), (Obs 150 21 -1), (Obs 180 25 -1), (Obs 210 29 -1))) -match 'did not load: no ApexTestAgent marker') 'without the mod the agent deadline counts from 120 s'
    $st = @{}; $null = Step-StartWatch $st (Obs 30 5 100 $true); $found = Obs 150 30 900 $true; $found.Found = $true; $found.Beat = 4
    Check ($null -eq (Step-StartWatch $st $found)) 'a found mailbox never fails the agent rule'
} finally { Remove-Item -LiteralPath $tmp -Recurse -Force -ErrorAction SilentlyContinue }

Check ((Get-ClickLParam 640 360) -eq 23593600 -and (Get-ClickLParam 5 7) -eq 458757) 'click lParam packs y high, x low'
$sp = Get-ScreenPoint ([pscustomobject]@{ x = 0.25; y = 0.5 }) 1280 720; $px = Get-ScreenPoint ([pscustomobject]@{ x = 640.4; y = 359.6 }) 1280 720
Check ($sp[0] -eq 320 -and $sp[1] -eq 360 -and $px[0] -eq 640 -and $px[1] -eq 360) 'screenpos: fractions scaled, pixels kept'
$simPick = [pscustomobject]@{ type = 'Sim'; name = 'Bella Goth' }; $floorPick = [pscustomobject]@{ type = 'Floor' }
Check ((Get-PickKey $simPick) -eq 'Sim Bella Goth' -and (Get-PickKey $floorPick) -eq 'Floor') 'pick key: type and name'
Check ($null -eq (Test-PickExpect $simPick ([pscustomobject]@{ type = 'Sim'; same_target = $true }) ([pscustomobject]@{ name = 'Bella Goth' }))) 'expect_pick: Sim on its target matches'
Check ((Test-PickExpect $floorPick ([pscustomobject]@{ type = @('Sim') }) $null) -match 'expected type Sim') 'expect_pick: floor is not a Sim'
Check ($null -eq (Test-PickExpect $floorPick ([pscustomobject]@{ type = @('Floor', 'Terrain') }) $null)) 'expect_pick: one of several types'
Check ((Test-PickExpect $simPick ([pscustomobject]@{ same_target = $true }) ([pscustomobject]@{ name = 'Mortimer Goth' })) -match 'aimed at Mortimer') 'expect_pick: another Sim than the target'
Check ((Test-PickExpect $simPick ([pscustomobject]@{ name = '^Mort' }) $null) -match 'name matching') 'expect_pick: name pattern'
$pl = @{}
Check ($null -eq (Compare-PickLog $pl 'j|3' 'off' 'Sim A' 'off')) 'pick log: first load has nothing to compare'
Check ($null -eq (Compare-PickLog $pl 'j|3' 'on' 'Sim A' 'off')) 'pick log: same pick as off'
Check ((Compare-PickLog $pl 'j|3' 'on' 'Floor' 'off') -eq 'picked Floor, off picked Sim A') 'pick log: different pick than off'
Check ($null -eq (Compare-PickLog $pl 'j|4' 'on' 'Floor' 'off')) 'pick log: slots are separate'

# camera_turn: turned round the target from the same base, the distance kept unless zoomed
$cb = [pscustomobject]@{ pos = [pscustomobject]@{ x = 13.0; y = 25.0; z = 24.0 }; target = [pscustomobject]@{ x = 10.0; y = 21.0; z = 20.0 } }
$ct = (Get-TurnedCamera $cb ([pscustomobject]@{ yaw = 0 })).pos
Check ([math]::Abs($ct.x - 13) -lt 0.001 -and [math]::Abs($ct.y - 25) -lt 0.001 -and [math]::Abs($ct.z - 24) -lt 0.001) 'camera_turn: no turn keeps the camera'
$ct = (Get-TurnedCamera $cb ([pscustomobject]@{ yaw = 180 })).pos
Check ([math]::Abs($ct.x - 7) -lt 0.001 -and [math]::Abs($ct.y - 25) -lt 0.001 -and [math]::Abs($ct.z - 16) -lt 0.001) 'camera_turn: half a turn'
$ct = (Get-TurnedCamera $cb ([pscustomobject]@{ yaw = 90; pitch = 20; zoom = 0.5 })).pos
Check ([math]::Abs([math]::Sqrt([math]::Pow($ct.x - 10, 2) + [math]::Pow($ct.y - 21, 2) + [math]::Pow($ct.z - 20, 2)) - [math]::Sqrt(41) / 2) -lt 0.001 -and $ct.y -gt 22) 'camera_turn: half the distance, higher up'

# Every shipped job: valid JSON, an id equal to its file name, a save, known steps, patterns that compile
foreach ($file in Get-ChildItem (Join-Path $PSScriptRoot 'jobs') -Filter *.json) {
    $j = Get-Content -LiteralPath $file.FullName -Raw | ConvertFrom-Json
    Check ($j.id -eq $file.BaseName -and $j.save -and @(Get-JobLoads $j -AB).Count -ge 1) "$($file.Name): id, save, variants"
    $steps = @(Get-JobSteps $j)
    Check (@($steps | Where-Object { $script:KnownSteps -notcontains $_.do }).Count -eq 0) "$($file.Name): steps"
    Check (@($steps | Where-Object { $_.do -eq 'mode' -and -not $script:ModeStates.Contains([string]$_.mode) }).Count -eq 0) "$($file.Name): mode targets"
    # a job that starts a repro measures while it runs and stops it afterwards (event counts, spawned Sims removed)
    $does = @($steps | ForEach-Object { if ($_.do -eq 'wait' -and $_.measure) { 'measure' } else { $_.do } })
    $iRepro = [array]::IndexOf($does, @($does | Where-Object { $_ -in 'camera_jumps', 'vfx_burst' } | Select-Object -First 1)[0])
    if ($iRepro -ge 0) {
        $iStop = [array]::IndexOf($does, 'stop_repros'); $iMeasure = [array]::IndexOf($does, 'measure'); $iProfile = [array]::IndexOf($does, 'profile')
        Check ($iStop -gt $iRepro -and (($iMeasure -gt $iRepro -and $iStop -gt $iMeasure) -or ($iProfile -ge 0 -and $iProfile -lt $iStop))) "$($file.Name): repro measured, then stop_repros"
    }
    Check (@($does | Where-Object { $_ -eq 'profile' }).Count -le 1) "$($file.Name): at most one profile step"
    foreach ($u in @($steps | Where-Object { $_.until })) {
        $ok = $true; try { $null = Get-UntilCommand @($u.until.PSObject.Properties)[0].Name } catch { $ok = $false }
        Check ($ok -and $u.measure -and @($u.until.PSObject.Properties).Count -eq 1 -and [double]@($u.until.PSObject.Properties)[0].Value -ge 1) "$($file.Name): until is one repro count on a measured wait"
    }
    if ($j.variants.off -and $j.variants.on) { # an off load must prove the feature is off
        Check (@($j.variants.off.fail) -contains @($j.variants.on.expect)[0]) "$($file.Name): off fails on the feature's own start line"
    }
    $patterns = @($j.expect) + @($j.fail) + @($j.variants.PSObject.Properties | ForEach-Object { @($_.Value.expect) + @($_.Value.fail) }) | Where-Object { $_ }
    foreach ($p in $patterns) { $ok = $true; try { [regex]::new($p) | Out-Null } catch { $ok = $false }; Check $ok "$($file.Name): pattern $p" }
}
foreach ($file in Get-ChildItem (Join-Path $PSScriptRoot 'queues') -Filter *.json) {
    $q = Get-Content -LiteralPath $file.FullName -Raw | ConvertFrom-Json
    Check (@($q.jobs | Where-Object { -not (Test-Path (Join-Path $file.DirectoryName $_)) }).Count -eq 0) "$($file.Name): job files exist"
}

# Mailbox: a stand-in agent in this process answers on a thread like the game's poll task; the client finds it by
# scanning this process and exchanges one request and reply
Add-Type -Path (Join-Path $PSScriptRoot 'MailboxClient.cs')
Add-Type -TypeDefinition @'
using System; using System.Text; using System.Threading; using System.Runtime.InteropServices;
public static class FakeAgent {
    static byte[] sBuf; static GCHandle sPin;
    static uint U(int o) { return BitConverter.ToUInt32(sBuf, o); }
    static void P(int o, uint v) { BitConverter.GetBytes(v).CopyTo(sBuf, o); }
    public static void Start() {
        sBuf = new byte[1024 * 1024]; sPin = GCHandle.Alloc(sBuf, GCHandleType.Pinned);
        uint nonce = 12345; P(16, 1); P(20, nonce); P(40, 1024 * 1024); P(44, 1u ^ nonce ^ (1024u * 1024u) ^ 0x41505854u);
        Encoding.ASCII.GetBytes("APEXTEST-MBOX-01").CopyTo(sBuf, 0);
        Thread t = new Thread(delegate() {
            while (true) {
                P(48, U(48) + 1);
                uint req = U(24);
                if (req != U(28)) {
                    string text = Encoding.UTF8.GetString(sBuf, 64, (int)U(32));
                    byte[] reply = Encoding.UTF8.GetBytes("{\"id\":1,\"ok\":true,\"result\":{\"echo\":" + text + "}}");
                    reply.CopyTo(sBuf, 64 + 65536); P(36, (uint)reply.Length); P(28, req);
                }
                Thread.Sleep(5);
            }
        });
        t.IsBackground = true; t.Start();
    }
    public static void Stop() { Array.Clear(sBuf, 0, 64); sPin.Free(); }
}
'@
[FakeAgent]::Start()
$client = New-Object ApexIngame.MailboxClient($PID)
try {
    Check $client.Scan() 'mailbox found by scanning the process'
    $reply = $client.Call('game_state', '{"x":1}', 5000) | ConvertFrom-Json
    Check ($reply.ok -and $reply.result.echo.cmd -eq 'game_state' -and $reply.result.echo.args.x -eq 1) 'request and reply round trip'
    $b1 = $client.Heartbeat; Start-Sleep -Milliseconds 100
    Check ($client.Heartbeat -ne $b1) 'heartbeat moves'
    $free = $client.LargestFree()
    Check ($free -gt 1MB -and $free -le 0xFFFF0000L) "largest free block read below 4 GB ($([math]::Round($free / 1MB)) MB)"
} finally { $client.Dispose(); [FakeAgent]::Stop() }

# readback-bench: its wait holds the whole benchmark at 25 fps (cases from features/readback_bench.cpp's enum)
$rbJob = Get-Content -Raw (Join-Path $PSScriptRoot 'jobs/readback-bench.json') | ConvertFrom-Json
$rbSrc = Get-Content -Raw (Join-Path $PSScriptRoot '../../features/readback_bench.cpp')
$rbCases = if ($rbSrc -match 'enum[^{]*\{([^}]*?)kCases\s*\}') { ($Matches[1] -split ',' | Where-Object { $_.Trim() }).Count } else { 0 }
$rb = $rbJob.toml.readback_bench
$rbWaitS = 60 * ($rbJob.steps | Where-Object { $_.do -eq 'wait' } | Measure-Object -Property minutes -Sum).Sum
$rbNeedS = $rb.iterations * $rbCases * $rb.every_frames / 25 + $rb.delay_s
Check ($rbCases -gt 0 -and $rbNeedS -le $rbWaitS) "readback-bench wait ($rbWaitS s) holds the benchmark at 25 fps ($rbNeedS s, $rbCases cases)"
# Held mouse messages go back as Apex's private message with their number, never as themselves (a mouse message posted
# meanwhile would be taken for a held one): framework/overlay.cpp's Replay takes only that message, ReleaseHeldLocked posts it
$replayOnly = '(?s)bool Replay\([^)]*\)\s*\{\s*if \([^\n]*msg != ReplayMsg\(\)\) return false;'
$postsPrivate = '(?s)void ReleaseHeldLocked\(\)\s*\{[^}]*PostMessageW\(h\.hwnd, ReplayMsg\(\)'
$overlaySrc = Get-Content -Raw (Join-Path $PSScriptRoot '../../framework/overlay.cpp')
Check ($overlaySrc -match $replayOnly -and $overlaySrc -match $postsPrivate) 'held mouse messages are replayed as a private message by number'
Check (-not ("bool Replay(HWND hwnd, UINT msg) {`n    if (!IsMouseMessage(msg)) return false;" -match $replayOnly)) 'the replay check fails a Replay that matches mouse messages by value'
Check (-not ("void ReleaseHeldLocked() {`n    PostMessageW(h.hwnd, h.msg, h.wp, h.lp);`n}" -match $postsPrivate)) 'the replay check fails a release that posts the held message itself'
# Clicks aim in physical pixels as the DPI-aware game window: run.ps1's Resolve-StepPoint turns this thread per-monitor aware
# (V2) before it reads the client size, and that call does give a per-monitor aware thread
$dpiFirst = '(?s)function Resolve-StepPoint\([^)]*\)\s*\{(\s*#[^\n]*)*\s*\$null = \[ApexIngame\.Keys\]::SetThreadDpiAwarenessContext\(\[IntPtr\]\(-4\)\)[^\n]*\s*\$r = New-Object [^\n]*GetClientRect'
Check ((Get-Content -Raw (Join-Path $PSScriptRoot 'run.ps1')) -match $dpiFirst) 'click points read the client size per-monitor DPI aware'
Check (-not ("function Resolve-StepPoint(`$Step, [IntPtr]`$H) {`n    `$r = New-Object 'int[]' 4; `$null = [ApexIngame.Keys]::GetClientRect(`$H, `$r)" -match $dpiFirst)) 'the DPI check fails a Resolve-StepPoint without the awareness call'
Add-Type -Namespace SelfTest -Name Dpi -MemberDefinition '[DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr c); [DllImport("user32.dll")] public static extern IntPtr GetThreadDpiAwarenessContext(); [DllImport("user32.dll")] public static extern int GetAwarenessFromDpiAwarenessContext(IntPtr c);'
$oldDpi = [SelfTest.Dpi]::SetThreadDpiAwarenessContext([IntPtr](-4))
Check ([SelfTest.Dpi]::GetAwarenessFromDpiAwarenessContext([SelfTest.Dpi]::GetThreadDpiAwarenessContext()) -eq 2) 'SetThreadDpiAwarenessContext(PER_MONITOR_AWARE_V2) makes the thread per-monitor aware'
if ($oldDpi -ne [IntPtr]::Zero) { $null = [SelfTest.Dpi]::SetThreadDpiAwarenessContext($oldDpi) }
Write-Output "$($script:checks) checks, $($script:failures) failures"
if ($script:failures) { exit 1 }
