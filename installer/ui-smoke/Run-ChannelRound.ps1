<#
Installs Apex Radiance for real in a stand-in game (New-TestGame.ps1) and uses every screen on it in a dry run
(Run-UiSmoke.ps1), then changes its channel back and forth in the launcher's own window: Beta, Stable, Beta, Stable, with
Apply each time. After each one the mod's file must be the chosen channel's. From the third change on, with -BlockApi, api.github.com is refused on this machine (the hosts file, put back at
the end), as it is for a player whose 60 calls an hour are used up. Then two of its files are taken away, as an antivirus
would, and Repair must bring them back; and Uninstall everything must leave the game folder with only what was in it.
Everything stays in the stand-in's own folders: its Documents, the launcher's data in -Data, and no other game is looked
for, so Uninstall everything never reaches a player's. -BlockApi is only for a machine made for tests.

  powershell -ExecutionPolicy Bypass -File installer\ui-smoke\Run-ChannelRound.ps1 -Exe <ApexLauncher.exe> -Game <stand-in game> [-BlockApi] [-Shots <folder>]

Exit code: the number of failed steps.
#>
param([Parameter(Mandatory)] [string]$Exe, [Parameter(Mandatory)] [string]$Game, [string]$Data = "$env:TEMP\apex-channel-round", [string]$Shots = $null, [switch]$BlockApi)
$ErrorActionPreference = 'Stop'
$bin = Join-Path $Game 'Game\Bin'
if ((Get-ChildItem $bin -File).Count -gt 1 -or (Get-Item (Join-Path $bin 'TS3W.exe')).Length -gt 1MB) { throw "$bin is not a new stand-in game" }
$docs = Join-Path (Split-Path (Resolve-Path $Game).Path) 'Documents'
if (-not (Test-Path (Join-Path $docs 'Mods\Resource.cfg'))) { throw "$docs is not the Documents folder New-TestGame.ps1 makes beside the game" }
$env:APEX_SETUP_DOCUMENTS = $docs; $env:APEX_LAUNCHER_NO_DETECT = '1'
$env:APEX_SETUP_FAKE_NV = '|0|0|'; $env:APEX_SETUP_FAKE_AMD = 'none' # (the PC's drivers are neither read nor changed)
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, System.Drawing
Add-Type @"
using System; using System.Runtime.InteropServices;
public static class RoundWin {
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint f);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  public struct RECT { public int L, T, R, B; }
}
"@
$A = [System.Windows.Automation.AutomationElement]
$TS = [System.Windows.Automation.TreeScope]
$env:APEX_LAUNCHER_LOCALAPPDATA = $Data; $env:APEX_LAUNCHER_PORTABLE = '1'; $env:APEX_LAUNCHER_LANG = 'en'
Remove-Item Env:APEX_SETUP_DRY_RUN -ErrorAction SilentlyContinue
$mine = Join-Path $Data 'Apex Launcher'
New-Item -ItemType Directory -Force $mine | Out-Null
[IO.File]::WriteAllText((Join-Path $mine 'settings.json'), '{"BetaAsked":true,"WelcomedBack":true,"HomePicture":"none"}')
$log = Join-Path $mine 'ApexLauncher.log'
$failures = New-Object System.Collections.Generic.List[string]
$script:shot = 0

function Start-Launcher {
    $script:proc = Start-Process $Exe -ArgumentList "`"$Game`"" -PassThru
    for ($i = 0; $i -lt 60; $i++) { Start-Sleep -Milliseconds 500; $script:proc.Refresh(); if ($script:proc.MainWindowHandle -ne 0) { break } }
    if ($script:proc.MainWindowHandle -eq 0) { throw 'the launcher shows no window' }
    $script:hwnd = $script:proc.MainWindowHandle
    Start-Sleep -Seconds 3
}
function Stop-Launcher { if (-not $script:proc.HasExited) { Stop-Process -Id $script:proc.Id -Force; [void]$script:proc.WaitForExit(15000) } }
function Shot([string]$name) {
    if (-not $Shots) { return }
    Start-Sleep -Milliseconds 700 # (a page comes in with a short fade)
    New-Item -ItemType Directory -Force $Shots | Out-Null
    $r = New-Object RoundWin+RECT; [void][RoundWin]::GetWindowRect($script:hwnd, [ref]$r)
    $bmp = New-Object System.Drawing.Bitmap ($r.R - $r.L), ($r.B - $r.T)
    $g = [System.Drawing.Graphics]::FromImage($bmp); $dc = $g.GetHdc(); [void][RoundWin]::PrintWindow($script:hwnd, $dc, 2); $g.ReleaseHdc($dc); $g.Dispose()
    $script:shot++
    $bmp.Save((Join-Path $Shots ('round-{0:00}-{1}.png' -f $script:shot, $name)), [System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
}
function All($prop, $value) { $A::FromHandle($script:hwnd).FindAll($TS::Descendants, (New-Object System.Windows.Automation.PropertyCondition($prop, $value))) }
function ById([string]$id) { @(All $A::AutomationIdProperty $id)[0] }
function ByName([string]$n) { @(All $A::NameProperty $n | Where-Object { $_.Current.ControlType -eq [System.Windows.Automation.ControlType]::Button })[0] }
function Press($el) { $el.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern).Invoke() }
function Wait-For([string]$what, [int]$seconds, [scriptblock]$done) {
    $end = [DateTime]::Now.AddSeconds($seconds)
    while ([DateTime]::Now -lt $end) {
        if ($script:proc.HasExited) { throw "the launcher closed while waiting for: $what" }
        $r = & $done
        if ($r) { return $r }
        Start-Sleep -Milliseconds 400
    }
    Shot 'stuck'
    $texts = @(All $A::ControlTypeProperty ([System.Windows.Automation.ControlType]::Text) | ForEach-Object { $_.Current.Name } | Where-Object { $_ } | Select-Object -Unique)
    throw "waited $seconds s for: $what. On screen: $($texts -join ' | ')"
}
function Ready { $b = ById 'NextButton'; if ($b -and $b.Current.IsEnabled) { $b } }
function Components {
    $n = ById 'NavComponents'
    try { $n.GetCurrentPattern([System.Windows.Automation.SelectionItemPattern]::Pattern).Select() } catch { Press $n }
    Start-Sleep -Milliseconds 900
}
# Settings > Repair or remove, and one of its buttons; a question is answered with its main button
function Manage([string]$button, [switch]$Ask) {
    $nav = Wait-For 'Settings in the sidebar' 30 { @(All $A::NameProperty 'Settings')[0] }
    try { $nav.GetCurrentPattern([System.Windows.Automation.SelectionItemPattern]::Pattern).Select() } catch { Press $nav }
    Press (Wait-For "Settings' row" 30 { ById 'SettingsManage' })
    Press (Wait-For "the button $button" 60 { $b = ByName $button; if ($b -and $b.Current.IsEnabled) { $b } })
    if ($Ask) { Press (Wait-For 'the question' 15 { ById 'PrimaryButton' }) }
}
# (a beta's release notes come up once, over the end of its install)
function Leave-Done {
    for ($i = 0; $i -lt 10; $i++) { $ok = ByName 'Got it'; if ($ok) { Shot 'notes'; Press $ok; break }; Start-Sleep -Milliseconds 300 }
    Start-Sleep -Milliseconds 600
    $away = ById 'FooterLink'
    if ($away) { Press $away; Start-Sleep -Seconds 1 }
}
function Version { $f = Join-Path $bin 'ApexRadiance.asi'; if (Test-Path $f) { (Get-Item $f).VersionInfo.ProductVersion } else { '(none)' } }
function Step([string]$what, [scriptblock]$do) {
    $clock = [Diagnostics.Stopwatch]::StartNew()
    try { & $do; Write-Output ('ok   {0} ({1:0} s): Apex Radiance {2}' -f $what, $clock.Elapsed.TotalSeconds, (Version)) }
    catch { $failures.Add("${what}: $($_.Exception.Message)"); Write-Output "FAIL ${what}: $($_.Exception.Message)" }
}

$hosts = "$env:SystemRoot\System32\drivers\etc\hosts"
$hostsWere = if ($BlockApi) { [IO.File]::ReadAllBytes($hosts) }
try {
    Start-Launcher
    Step 'first install' {
        Shot 'welcome'
        Press (Wait-For 'Get started' 60 { ByName 'Get started' })
        # (the game, the components, the settings, the install: the one button at the foot, until the end's title)
        [void](Wait-For 'the end of the install' 420 {
            $end = ById 'FooterLink'
            if ((ById 'DoneTitle') -or ($end -and $end.Current.Name -eq 'Go to Home')) { return $true } # (the button there is Play)
            $b = Ready
            if ($b) { Shot 'step'; Press $b; Start-Sleep -Milliseconds 1200 }
            $false
        })
        Shot 'done'
        if ((Version) -eq '(none)' -or (Version) -like '*beta*') { throw "installed $(Version), not the stable release" }
        Leave-Done
    }
    # (a process of its own, so its dry run and its data folder stay out of the round; the card is a stand-in too)
    Step 'every screen, in a dry run' {
        Stop-Launcher
        try {
            $more = if ($Shots) { @('-Shots', $Shots) } else { @() }
            & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'Run-UiSmoke.ps1') -Exe $Exe -Game $Game -Data (Join-Path $Data 'smoke') `
                -FakeNv 'NVIDIA GeForce RTX 4070|62124|0|' -FakeAmd none -Runs 1 -Quick -Trace @more
            if ($LASTEXITCODE -ne 0) { throw "$LASTEXITCODE steps failed" }
        }
        finally { Start-Launcher }
    }
    $n = 0
    foreach ($to in 'Beta', 'Stable', 'Beta', 'Stable') {
        $n++
        if ($n -eq 3 -and $BlockApi) {
            Stop-Launcher
            [IO.File]::AppendAllText($hosts, "`r`n127.0.0.1 api.github.com`r`n")
            Clear-DnsClientCache
            Start-Launcher
        }
        Step "change $n, to $to$(if ($n -ge 3 -and $BlockApi) { ' without the API' })" {
            Components
            $b = Wait-For "the $to button" 60 { ByName $to }
            Press $b
            [void](Wait-For 'the Apply button' 60 { Ready })
            Shot "to-$to"
            Press (Ready)
            [void](Wait-For 'the end of the change' 240 { ById 'DoneTitle' })
            Shot "after-$to"
            if (((Version) -like '*-beta.*') -ne ($to -eq 'Beta')) { throw "Apex Radiance is $(Version)" }
            Leave-Done
        }
    }
    Step 'files taken away, then Repair' {
        # (a mod can be in the loader's scripts folder; the backup folder is not where it runs)
        $gone = @(Get-ChildItem $bin -Recurse -File -Include 'ts3native.asi', 'ts3wrap.exe' | Where-Object { $_.FullName -notlike '*Apex Radiance backup*' } | ForEach-Object FullName)
        if ($gone.Count -ne 2) { throw "the first install left these: $($gone -join ', ')" }
        $gone | Remove-Item -Force
        Components
        Shot 'files-gone'
        Manage 'Repair Repair or update'
        [void](Wait-For 'the end of the repair' 240 { ById 'DoneTitle' })
        Shot 'repaired'
        $still = $gone | Where-Object { -not (Test-Path $_) }
        if ($still) { throw "still missing: $($still -join ', ')" }
        Leave-Done
    }
    Step 'Uninstall everything' {
        Manage 'Uninstall Uninstall everything' -Ask
        [void](Wait-For 'the files to go' 120 { -not (Test-Path (Join-Path $bin 'ApexRadiance.asi')) })
        Start-Sleep -Seconds 3
        Shot 'uninstalled'
        $left = @(Get-ChildItem $bin -File | ForEach-Object Name | Where-Object { $_ -ne 'TS3W.exe' })
        $left += @(Get-ChildItem (Join-Path $docs 'Mods\Packages') -Recurse -File -ErrorAction SilentlyContinue | ForEach-Object Name)
        if ($left) { throw "left behind: $($left -join ', ')" }
    }
}
finally {
    if ($BlockApi) { [IO.File]::WriteAllBytes($hosts, $hostsWere) } # (needs administrator)
    if ($script:proc) { Stop-Launcher }
}
if ($failures.Count -and (Test-Path $log)) { Write-Output '--- the launcher''s log'; Get-Content $log -Tail 60 }
Write-Output "failures: $($failures.Count)"
exit $failures.Count
