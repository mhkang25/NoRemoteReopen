<#
  Build release packages:  .\package.ps1 [-OutDir <folder>]   (default: build\release)
  Runs build.ps1 (x64 + x86, unit tests), then writes to OutDir:
    NoRemoteReopen_v<ver>.zip        installer package (both architectures, scripts, docs)
    NoRemoteReopen_v<ver>_x64.zip    Plugins Admin format (DLL at the zip root)
    NoRemoteReopen_v<ver>_x86.zip    Plugins Admin format
    <zip>.sha256 for each zip
  and build\package\nppPluginList-entries.json (entries for nppPluginList).
#>
param([string]$OutDir = '')
$ErrorActionPreference = 'Stop'
if (-not $OutDir) { $OutDir = Join-Path $PSScriptRoot 'build\release' }
$root = $PSScriptRoot

& (Join-Path $root 'build.ps1')

$ver = (Select-String -Path (Join-Path $root 'src\Version.h') -Pattern 'NRR_VERSION_STR "(.+)"').Matches[0].Groups[1].Value
New-Item -ItemType Directory -Force $OutDir, (Join-Path $root 'build\package') | Out-Null
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem

# entries: ordered map of "path inside zip" -> source file
function New-Zip([string]$zip, $entries) {
    if (Test-Path $zip) { Remove-Item $zip -Force }
    $fs = [IO.File]::Open($zip, [IO.FileMode]::CreateNew)
    try {
        $za = New-Object IO.Compression.ZipArchive($fs, [IO.Compression.ZipArchiveMode]::Create, $false, [Text.Encoding]::UTF8)
        foreach ($k in $entries.Keys) {
            [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($za, $entries[$k], $k, [IO.Compression.CompressionLevel]::Optimal)
        }
        $za.Dispose()
    } finally { $fs.Dispose() }
    $hash = (Get-FileHash $zip -Algorithm SHA256).Hash.ToLower()
    [IO.File]::WriteAllText("$zip.sha256", "$hash *$(Split-Path $zip -Leaf)`r`n", (New-Object Text.UTF8Encoding($false)))
    Write-Host "$zip"
    Write-Host "  SHA256 $hash"
    return $hash
}

$dll64 = Join-Path $root 'build\x64\NoRemoteReopen.dll'
$dll86 = Join-Path $root 'build\x86\NoRemoteReopen.dll'
$license = Join-Path $root 'LICENSE'
$dist = Join-Path $root 'dist'

# installer package
$name = "NoRemoteReopen_v$ver"
[void](New-Zip (Join-Path $OutDir "$name.zip") ([ordered]@{
            "$name/x64/NoRemoteReopen.dll" = $dll64
            "$name/x86/NoRemoteReopen.dll" = $dll86
            "$name/설치.ps1"                = Join-Path $dist '설치.ps1'
            "$name/제거.ps1"                = Join-Path $dist '제거.ps1'
            "$name/설치_방법.txt"           = Join-Path $dist '설치_방법.txt'
            "$name/INSTALL.txt"             = Join-Path $dist 'INSTALL.txt'
            "$name/LICENSE.txt"             = $license
        }))

# Plugins Admin packages: DLL at the zip root
$ids = @{}
foreach ($a in 'x64', 'x86') {
    $dll = if ($a -eq 'x64') { $dll64 } else { $dll86 }
    $ids[$a] = New-Zip (Join-Path $OutDir "${name}_$a.zip") ([ordered]@{
            'NoRemoteReopen.dll' = $dll
            'LICENSE.txt'         = $license
            'README.txt'          = Join-Path $dist 'README.txt'
        })
}

# nppPluginList entries (pl.x64.json / pl.x86.json); the zips are attached to the GitHub release v<ver>.
$desc = 'Removes files on network drives and UNC paths from the saved session on exit, so Notepad++ starts without waiting for unreachable computers.'
$entries = [ordered]@{}
foreach ($a in 'x64', 'x86') {
    $entries[$a] = [ordered]@{
        'folder-name'             = 'NoRemoteReopen'
        'display-name'            = 'No Remote Reopen'
        'version'                 = $ver
        'npp-compatible-versions' = '[8.7,]'
        'id'                      = $ids[$a]
        'repository'              = "https://github.com/mhkang25/NoRemoteReopen/releases/download/v$ver/${name}_$a.zip"
        'description'             = $desc
        'author'                  = 'mhkang25'
        'homepage'                = 'https://github.com/mhkang25/NoRemoteReopen'
    }
}
$json = Join-Path $root 'build\package\nppPluginList-entries.json'
[IO.File]::WriteAllText($json, ($entries | ConvertTo-Json -Depth 4), (New-Object Text.UTF8Encoding($false)))
Write-Host $json
