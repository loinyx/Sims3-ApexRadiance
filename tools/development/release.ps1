# Builds, checks and packages one Apex Radiance release, stable (X.Y.Z) or beta (X.Y.Z-beta.N), and publishes it with
# -Publish. Without -Publish nothing leaves the machine: the files are in outputs\release\<version>\.
#   powershell -File tools\development\release.ps1 -Version 5.0.0-beta.1 -Notes docs\releases\5.0.0-beta.1.md [-Publish]
# -BridgeDir: the unzipped "RTX Remix bridge" package, needed when native\ changed since the latest release.
param(
    [Parameter(Mandatory)][string]$Version,
    [Parameter(Mandatory)][string]$Notes,
    [string]$BridgeDir,
    [switch]$Publish
)
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
$github = 'loinyx/Sims3-ApexRadiance'
Set-Location $repo
function Assert-Ok([string]$what) { if ($LASTEXITCODE -ne 0) { throw "$what failed ($LASTEXITCODE)" } }

if ($Version -notmatch '^(\d+)\.(\d+)\.(\d+)(-beta\.([1-9]\d*))?$') { throw "Version must be X.Y.Z or X.Y.Z-beta.N" }
$number = "$($Matches[1]).$($Matches[2]).$($Matches[3])"; $beta = [int]$Matches[5]
$notesFile = (Resolve-Path $Notes).Path

# apex_version.h says the same version as the tag
$h = Get-Content apex_version.h -Raw
$inHeader = @('MAJOR', 'MINOR', 'PATCH' | ForEach-Object { if ($h -match "#define APEX_VERSION_$_ (\d+)") { $Matches[1] } }) -join '.'
if ($inHeader -ne $number) { throw "apex_version.h says $inHeader, not $number" }
if ($h -notmatch '#define APEX_BETA_BUILD (\d+)' -or [int]$Matches[1] -ne $beta) { throw "APEX_BETA_BUILD must be $beta for $Version" }
if (-not (Select-String -Path apex_changelog.cpp -SimpleMatch "{`"$number`"" -Quiet)) { throw "apex_changelog.cpp has no What's new entry for $number" }

if (git status --porcelain --untracked-files=no) { throw 'Commit the changes first: a release is built from a commit' }
$sha = git rev-parse HEAD
if ($Publish -and -not (git branch -r --contains $sha)) { throw 'Push the commit first' }
if ($Publish -and (gh release list --repo $github --limit 100 --json tagName --jq '.[].tagName' | Where-Object { $_ -eq "v$Version" })) { throw "v$Version is already published" }
python tools\public_text_check.py --text-file $notesFile; Assert-Ok 'Public text check of the notes'

# the launcher updates itself only to a higher version: every release, beta or stable, raises it
$published = gh api "repos/$github/releases?per_page=30" --jq '[.[] | select(.draft == false and any(.assets[]; .name == \"ApexLauncher.exe\"))][0].tag_name'; Assert-Ok 'Listing releases'
$work = Join-Path $repo "outputs\release\$Version"
if (Test-Path $work) { Remove-Item $work -Recurse -Force }
New-Item -ItemType Directory -Force "$work\previous" | Out-Null
gh release download $published --repo $github --pattern ApexLauncher.exe --dir "$work\previous"; Assert-Ok 'Downloading the published launcher'
$was = [version](Get-Item "$work\previous\ApexLauncher.exe").VersionInfo.FileVersion
if (([xml](Get-Content installer\ApexSetup\ApexSetup.csproj -Raw)).Project.PropertyGroup.Version -as [string] -notmatch '(\d+\.\d+\.\d+)') { throw 'No <Version> in ApexSetup.csproj' }
if ([version]"$($Matches[1]).0" -le $was) { throw "Raise <Version> in ApexSetup.csproj above $was ($published)" }

& .\tools\development\build.ps1 -Flavor Public | Out-Null; Assert-Ok 'ASI build'
$asi = (Get-Item Public\ApexRadiance.asi).VersionInfo.ProductVersion
if ($asi -ne $Version) { throw "The ASI says $asi, the release is $Version" }
$dotnet = "$env:ProgramFiles\dotnet\dotnet.exe"
& $dotnet run --project installer\ApexSetup.Tests -c Release; Assert-Ok 'Launcher tests'
& $dotnet publish installer\ApexSetup -c Release -o installer\publish; Assert-Ok 'Launcher publish'

# the bridge: the one of the latest release unless its sources changed since
if (-not $BridgeDir) {
    $latest = gh release view --repo $github --json tagName --jq .tagName; Assert-Ok 'Reading the latest release'
    git fetch -q origin tag $latest --no-tags; Assert-Ok 'Fetching the latest tag'
    git diff --quiet $latest HEAD -- native; if ($LASTEXITCODE -ne 0) { throw "native\ changed since $latest`: run native\remix-bridge\package.ps1 and pass -BridgeDir" }
    gh release download $latest --repo $github --pattern '*-Manual-install.zip' --dir "$work\previous"; Assert-Ok 'Downloading the latest manual zip'
    Expand-Archive (Get-Item "$work\previous\*-Manual-install.zip").FullName "$work\previous\x"
    $BridgeDir = (Get-ChildItem "$work\previous\x" -Recurse -Directory -Filter 'RTX Remix bridge' | Select-Object -First 1).FullName
}
if (-not $BridgeDir -or -not (Test-Path "$BridgeDir\d3d9.dll")) { throw 'No RTX Remix bridge package' }

$folder = "Apex Radiance $Version - Manual install"
$stage = "$work\stage\$folder"
New-Item -ItemType Directory -Force $stage | Out-Null
Copy-Item Public\ApexRadiance.asi, Public\ts3wrap.exe, resources\ApexRadiance_Plants.bin $stage
Copy-Item $BridgeDir "$stage\RTX Remix bridge" -Recurse
$how = (Get-Content .github\scripts\manual-install.txt -Raw -Encoding utf8).Replace('{VERSION}', $Version) -replace "`r?`n", "`r`n"
[IO.File]::WriteAllText("$stage\How to install.txt", $how, (New-Object Text.UTF8Encoding($false)))
$zip = "$work\Apex-Radiance-$Version-Manual-install.zip"
# (Python's zipfile: Compress-Archive and .NET Framework write backslashes, which break the Nexus upload on Linux)
python -c "import sys,zipfile,pathlib; s=pathlib.Path(sys.argv[1]); z=zipfile.ZipFile(sys.argv[2],'w',zipfile.ZIP_DEFLATED,compresslevel=9); [z.write(f,f.relative_to(s).as_posix()) for f in sorted(s.rglob('*')) if f.is_file()]" "$work\stage" $zip; Assert-Ok 'Zip'
Copy-Item installer\publish\ApexLauncher.exe "$work\ApexLauncher.exe"
Copy-Item installer\publish\ApexLauncher.exe "$work\ApexRadianceSetup.exe"
$files = @("$work\ApexLauncher.exe", "$work\ApexRadianceSetup.exe", $zip)
$sums = $files | ForEach-Object { "{0}  {1}" -f (Get-FileHash $_).Hash.ToLower(), (Split-Path $_ -Leaf) }
$sums | Set-Content "$work\SHA256SUMS.txt" -Encoding ascii
"Built $Version from $sha in $work"; $sums
if (-not $Publish) { return }

$kind = @(if ($beta) { '--prerelease', '--latest=false' } else { '--latest' }) # (@(): a lone string splats as letters)
gh release create "v$Version" "$($files[0])#Apex Launcher (recommended)" "$($files[1])#Apex Launcher, for older Setups' update" "$($files[2])#Manual install" `
    --repo $github --target $sha --title "Apex Radiance $Version" --notes-file $notesFile @kind; Assert-Ok 'Publishing'
# the published files are the ones built here
$digests = gh release view "v$Version" --repo $github --json assets --jq '.assets[] | .digest + \"  \" + .name'; Assert-Ok 'Reading the release'
foreach ($line in $sums) { if ($digests -notcontains "sha256:$line") { throw "Published asset differs: $line" } }
"Published https://github.com/$github/releases/tag/v$Version (assets verified)"
