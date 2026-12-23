<#
Prints small JPEG copies of a folder's PNG pictures as base64, one "picture <name>" line each and then its text, so they can
be read from a build log where the build's files cannot be downloaded.
#>
param([Parameter(Mandatory)] [string]$Folder, [int]$Width = 900, [long]$Quality = 55)
Add-Type -AssemblyName System.Drawing
$jpeg = [System.Drawing.Imaging.ImageCodecInfo]::GetImageEncoders() | Where-Object { $_.MimeType -eq 'image/jpeg' }
$how = New-Object System.Drawing.Imaging.EncoderParameters 1
$how.Param[0] = New-Object System.Drawing.Imaging.EncoderParameter ([System.Drawing.Imaging.Encoder]::Quality), $Quality
Write-Output '::group::Pictures as text'
foreach ($f in Get-ChildItem $Folder -Filter *.png | Sort-Object Name) {
    $full = [System.Drawing.Image]::FromFile($f.FullName)
    $w = [Math]::Min($Width, $full.Width)
    $small = New-Object System.Drawing.Bitmap $full, $w, ([int]($full.Height * $w / $full.Width))
    $m = New-Object IO.MemoryStream
    $small.Save($m, $jpeg, $how); $small.Dispose(); $full.Dispose()
    Write-Output "picture $($f.BaseName)"
    $text = [Convert]::ToBase64String($m.ToArray())
    for ($i = 0; $i -lt $text.Length; $i += 4000) { Write-Output $text.Substring($i, [Math]::Min(4000, $text.Length - $i)) }
    Write-Output 'end of picture'
}
Write-Output '::endgroup::'
