# The x86 MSVC environment for cl.exe. VsDevCmd needs vswhere and fails on some PATHs ("\Microsoft was unexpected"), so
# the environment is composed from the newest MSVC of a Visual Studio 2022 install and the newest Windows 10/11 SDK.
function Initialize-SnapshotCompiler {
    $compiler = Get-Command cl.exe -ErrorAction SilentlyContinue
    if ($compiler -and $compiler.Source -match '[\\/]bin[\\/]Host(?:x64|x86)[\\/]x86[\\/]cl\.exe$' -and $env:INCLUDE -and $env:LIB) { return }
    $vs = foreach ($base in ${env:ProgramFiles(x86)}, $env:ProgramFiles) { foreach ($edition in 'BuildTools','Community','Professional','Enterprise') { Join-Path $base "Microsoft Visual Studio/2022/$edition" } }
    $msvc = $vs | ForEach-Object { Join-Path $_ 'VC/Tools/MSVC' } | Where-Object { Test-Path -LiteralPath $_ } |
        ForEach-Object { Get-ChildItem -LiteralPath $_ -Directory } | Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'bin/Hostx64/x86/cl.exe') } |
        Sort-Object { [version]$_.Name } | Select-Object -Last 1
    if (-not $msvc) { throw 'No installed x86 MSVC toolchain found (Visual Studio 2022 with C++)' }
    $kits = Join-Path ${env:ProgramFiles(x86)} 'Windows Kits/10'
    $sdk = Get-ChildItem -LiteralPath (Join-Path $kits 'Include') -Directory | Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'um/windows.h') } |
        Sort-Object { [version]$_.Name } | Select-Object -Last 1
    if (-not $sdk) { throw 'No Windows SDK found' }
    $m = $msvc.FullName; $v = $sdk.Name
    $env:INCLUDE = (@("$m\include", "$kits\Include\$v\ucrt", "$kits\Include\$v\um", "$kits\Include\$v\shared", "$kits\Include\$v\winrt") -join ';')
    $env:LIB = (@("$m\lib\x86", "$kits\Lib\$v\ucrt\x86", "$kits\Lib\$v\um\x86") -join ';')
    $env:PATH = "$m\bin\Hostx64\x86;$m\bin\Hostx64\x64;$kits\bin\$v\x64;" + $env:PATH
}
