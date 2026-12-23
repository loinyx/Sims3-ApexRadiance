<#
Makes a stand-in game for a launcher test: <Out>\<Name>\Game\Bin\TS3W.exe (a small Windows program carrying the build
time the launcher knows Steam 1.67.2 by) and <Out>\Documents with an empty Mods folder, its Resource.cfg and Options.ini.
Nothing of the game is in it. Prints the game's folder.
#>
param([Parameter(Mandatory)] [string]$Out, [string]$Name = 'The Sims 3')
$ErrorActionPreference = 'Stop'
$bin = Join-Path $Out "$Name\Game\Bin"
$docs = Join-Path $Out 'Documents'
New-Item -ItemType Directory -Force $bin, (Join-Path $docs 'Mods\Packages'), (Join-Path $docs 'Saves') | Out-Null
$exe = Join-Path $bin 'TS3W.exe'
$bytes = [IO.File]::ReadAllBytes("$env:SystemRoot\SysWOW64\where.exe")
[BitConverter]::GetBytes([uint32]0x52DEC247).CopyTo($bytes, [BitConverter]::ToInt32($bytes, 0x3C) + 8)
[IO.File]::WriteAllBytes($exe, $bytes)
[IO.File]::WriteAllText((Join-Path $docs 'Mods\Resource.cfg'), "Priority 500`r`nPackedFile Packages/*.package`r`nPackedFile Packages/*/*.package`r`nPackedFile Packages/*/*/*.package`r`n")
[IO.File]::WriteAllText((Join-Path $docs 'Options.ini'), "[options]`r`nedgesmoothing = 0`r`n")
Join-Path $Out $Name
