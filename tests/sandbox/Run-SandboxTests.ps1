<#
  Integration tests with a portable Notepad++ in sandbox\.

  Setup (see README):
    - Unzip official portable builds into sandbox\<name>\ (doLocalConf.xml keeps settings in that folder),
      e.g. sandbox\npp87 (8.7 x64), sandbox\npp896x64, sandbox\npp896x86 (8.9.6.2).
    - Build the DLLs with build.ps1.
    - Network drive: net use Y: \\localhost\C$\...\sandbox\netshare /persistent:no

  Run:  powershell -ExecutionPolicy Bypass -File tests\sandbox\Run-SandboxTests.ps1 -Npp npp896x86 -Drive Y
  Never sends messages to any other Notepad++ process (windows are found by process ID only).
#>
param(
    [string]$Npp = 'npp87',
    [string]$Drive = 'Y',
    [string]$Only = ''
)
$ErrorActionPreference = 'Stop'
Import-Module (Join-Path $PSScriptRoot 'NppDriver.psm1') -Force

$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$sandbox = Join-Path $repo 'sandbox'
$nppDir = Join-Path $sandbox $Npp
$share = Join-Path $sandbox 'netshare'
$localDir = Join-Path $sandbox 'local'
$pluginDir = Join-Path $nppDir 'plugins\NoRemoteReopen'
$cfgDir = Join-Path $nppDir 'plugins\Config'
$ini = Join-Path $cfgDir 'NoRemoteReopen.ini'
$log = Join-Path $cfgDir 'NoRemoteReopen.log'
$sessionXml = Join-Path $nppDir 'session.xml'
$configXml = Join-Path $nppDir 'config.xml'
$nativeLang = Join-Path $nppDir 'nativeLang.xml'
$pristine = Join-Path $sandbox "$($Npp).config.pristine.xml"

# \\localhost\C$\... UNC path to the share folder
$shareUnc = '\\localhost\' + $share.Substring(0, 1) + '$' + $share.Substring(2)

$menu = @{
    Session = 'Drop network files from session on exit'
    Recent  = 'Also clean recent files list'
    Find    = 'Also clean Find in Files folder history'
    Close   = 'Close network files now'
}

$script:pass = 0
$script:fail = 0
function Check([bool]$cond, [string]$what) {
    if ($cond) { $script:pass++; Write-Host "  ok    $what" }
    else { $script:fail++; Write-Host "  FAIL  $what" -ForegroundColor Red }
}

function Load-Xml([string]$path) {
    $x = New-Object System.Xml.XmlDocument
    $x.Load($path)
    return $x
}
function Session-Files {
    return @((Load-Xml $sessionXml).SelectNodes('/NotepadPlus/Session/*/File') | ForEach-Object {
            [pscustomobject]@{ Name = $_.filename; Backup = $_.backupFilePath; View = $_.ParentNode.Name } })
}
function History-Files { @((Load-Xml $configXml).SelectNodes('/NotepadPlus/History/File') | ForEach-Object { $_.filename }) }
function FindPaths { @((Load-Xml $configXml).SelectNodes('/NotepadPlus/FindHistory/Path') | ForEach-Object { $_.name }) }

function Set-Options([int]$Session, [int]$Recent, [int]$Find) {
    New-Item -ItemType Directory -Force $cfgDir | Out-Null
    $text = "[Settings]`r`nSession=$Session`r`nRecentFiles=$Recent`r`nFindFolders=$Find`r`n"
    [IO.File]::WriteAllText($ini, $text, [Text.Encoding]::ASCII)
}

function Reset-Sandbox {
    Get-ChildItem $nppDir -Filter 'session.xml*' -ErrorAction SilentlyContinue | Remove-Item -Force
    Get-ChildItem $nppDir -Filter 'config.xml.*' -ErrorAction SilentlyContinue | Remove-Item -Force
    if (Test-Path (Join-Path $nppDir 'backup')) { Remove-Item -Recurse -Force (Join-Path $nppDir 'backup') }
    if (Test-Path $log) { Remove-Item -Force $log }
    if (Test-Path $nativeLang) { Remove-Item -Force $nativeLang }
    Copy-Item $pristine $configXml -Force
}

function Get-PeArch([string]$exe) {
    $fs = [IO.File]::OpenRead($exe)
    try {
        $br = New-Object IO.BinaryReader($fs)
        $fs.Position = 0x3C; $pe = $br.ReadInt32()
        $fs.Position = $pe + 4; $m = $br.ReadUInt16()
    } finally { $fs.Close() }
    switch ($m) { 0x8664 { 'x64' } 0x14C { 'x86' } default { throw "unsupported machine 0x{0:X}" -f $m } }
}

# ---------------------------------------------------------------- setup
$exe = Join-Path $nppDir 'notepad++.exe'
if (-not (Test-Path $exe)) { throw "no sandbox Notepad++: $nppDir" }
if (-not (Test-Path "${Drive}:\")) { throw "drive ${Drive}: missing - connect it with net use first" }
$arch = Get-PeArch $exe
$ver = (Get-Item $exe).VersionInfo.ProductVersion
Write-Host "Notepad++ $ver $arch  ($nppDir)"
New-Item -ItemType Directory -Force $pluginDir, $localDir | Out-Null
Copy-Item (Join-Path $repo "build\$arch\NoRemoteReopen.dll") $pluginDir -Force

$localA = Join-Path $localDir 'local_a.txt'
$localKo = Join-Path $localDir '한글_로컬.txt'
[IO.File]::WriteAllText($localA, "local file A`r`n")
[IO.File]::WriteAllText($localKo, "한글 로컬 파일`r`n")
[IO.File]::WriteAllText((Join-Path $share 'net_a.txt'), "network file A`r`n")
[IO.File]::WriteAllText((Join-Path $share '한글_네트워크.txt'), "한글 네트워크 파일`r`n")
[IO.File]::WriteAllText((Join-Path $share 'net_b.txt'), "network file B`r`n")
[IO.File]::WriteAllText((Join-Path $share 'net_dirty.txt'), "network dirty`r`n")
$netA = "$shareUnc\net_a.txt"
$netKo = "$shareUnc\한글_네트워크.txt"
$netB = "${Drive}:\net_b.txt"
$netDirty = "${Drive}:\net_dirty.txt"

# Start and close Notepad++ once to get a default config.xml, keep it as the baseline
if (-not (Test-Path $pristine)) {
    Set-Options 0 0 0
    if (Test-Path $nativeLang) { Remove-Item -Force $nativeLang }
    $n = Start-SandboxNpp $nppDir
    [void](Close-SandboxNpp $n)
    Copy-Item $configXml $pristine
}

# ---------------------------------------------------------------- A. enabled: only network files go
if (-not $Only -or $Only -eq 'A') {
    Write-Host "`n[A] enabled - local + network (UNC, drive, Korean names) + unsaved new tab + modified files"
    Reset-Sandbox
    Set-Options 1 0 0
    $n = Start-SandboxNpp $nppDir @($localA, $localKo, $netA, $netKo, $netB, $netDirty)
    Check ((Get-OpenFileCount $n) -eq 6) '6 tabs open'
    Check (Test-NppMenuChecked $n $menu.Session) 'menu (English) checked: session'
    Check (-not (Test-NppMenuChecked $n $menu.Recent)) 'menu not checked: recent files'
    Select-Doc $n 5; Send-Text $n 'DIRTY-NET '
    Select-Doc $n 0; Send-Text $n 'LOCAL-EDIT '
    New-Doc $n; Send-Text $n 'UNSAVED-NEW '
    Start-Sleep -Seconds 9   # wait for the snapshot backup (7 s period)
    $ms = Close-SandboxNpp $n
    Write-Host "  exit took $ms ms"

    $files = Session-Files
    $names = $files.Name
    Check ($names -contains $localA) 'local file stays in session'
    Check ($names -contains $localKo) 'Korean-named local file stays'
    Check (-not ($names -contains $netA)) 'UNC file removed'
    Check (-not ($names -contains $netKo)) 'Korean-named UNC file removed'
    Check (-not ($names -contains $netB)) 'network drive file removed'
    $d = $files | Where-Object { $_.Name -eq $netDirty }
    Check ([bool]($d -and $d.Backup)) 'modified network file kept with its snapshot'
    $la = $files | Where-Object { $_.Name -eq $localA }
    Check ([bool]($la -and $la.Backup -and (Test-Path $la.Backup))) 'snapshot of modified local file kept'
    $nw = $files | Where-Object { -not [IO.Path]::IsPathRooted($_.Name) }
    Check ([bool]($nw -and $nw.Backup -and (Test-Path $nw.Backup))) 'snapshot of unsaved new tab kept'
    $raw = [IO.File]::ReadAllText($sessionXml)
    $koEntity = '&#xD55C;&#xAE00;_&#xB85C;&#xCEEC;.txt'
    Check ($raw.Contains($koEntity) -or $raw.Contains('한글_로컬.txt')) 'Korean path kept as written by Notepad++'
    Check (Test-Path "$sessionXml.nrr-original.bak") 'one original backup created'
    Check (([IO.File]::ReadAllText("$sessionXml.nrr-original.bak")).Contains('net_a.txt')) 'backup holds the pre-cleanup content'
    $hist = History-Files
    Check (($hist -contains $netA) -and ($hist -contains $netB) -and ($hist -contains $netKo)) 'removed files added to recent files'
    Check ((Get-Content $log -Raw -Encoding UTF8) -match 'removed 3 network file') 'log written'

    Write-Host '  restart'
    $n = Start-SandboxNpp $nppDir
    Check ((Get-OpenFileCount $n) -eq 4) '4 tabs reopened (2 local + modified network + new tab)'
    [void](Close-SandboxNpp $n)
    $files2 = Session-Files
    Check ([bool]($files2 | Where-Object { $_.Name -eq $netDirty }).Backup) 'after 2nd exit: modified network file snapshot kept'
    Check ([bool]($files2 | Where-Object { $_.Name -eq $localA }).Backup) 'after 2nd exit: modified local file snapshot kept'
    Check (@($files2).Count -eq 4) 'after 2nd exit: 4 session entries'
    $hist2 = History-Files
    Check (($hist2 -contains $netKo)) 'recent files still readable by Notepad++ (Korean entry survived a round trip)'
}

# ---------------------------------------------------------------- B. disconnected drive
if (-not $Only -or $Only -eq 'B') {
    Write-Host "`n[B] exit while an open network drive is disconnected"
    Reset-Sandbox
    Set-Options 1 0 0
    $n = Start-SandboxNpp $nppDir @($localA, $netB, $netA)
    $target = (net use "${Drive}:" | Select-String '\\\\').ToString() -replace '.*?(\\\\\S+).*', '$1'
    net use "${Drive}:" /delete /y | Out-Null
    $ms = Close-SandboxNpp $n
    Write-Host "  exit took $ms ms"
    Check ($ms -lt 5000) 'exit finishes within 5 s with a disconnected drive'
    $names = (Session-Files).Name
    Check (-not ($names -contains $netA)) 'UNC file removed'
    Check ($names -contains $localA) 'local file kept'
    Write-Host "  (undefined ${Drive}: is classified local -> kept: $($names -contains $netB); the next start fails fast on a missing drive)"
    net use "${Drive}:" $target /persistent:no | Out-Null
    Check (Test-Path "${Drive}:\") "${Drive}: reconnected"
}

# ---------------------------------------------------------------- C. disabled: original behaviour
if (-not $Only -or $Only -eq 'C') {
    Write-Host "`n[C] disabled - original Notepad++ behaviour"
    Reset-Sandbox
    Set-Options 0 0 0
    $n = Start-SandboxNpp $nppDir @($localA, $netA, $netB)
    Check (-not (Test-NppMenuChecked $n $menu.Session)) 'menu not checked: session'
    [void](Close-SandboxNpp $n)
    $names = (Session-Files).Name
    Check (($names -contains $netA) -and ($names -contains $netB) -and ($names -contains $localA)) 'network files stay in session'
    Check (-not (Test-Path "$sessionXml.nrr-original.bak")) 'no backup created'
    Check (-not (Test-Path $log)) 'no log (nothing done)'
    Check (-not ((History-Files) -contains $netA)) 'nothing added to recent files'
}

# ---------------------------------------------------------------- D. recent files + find history
if (-not $Only -or $Only -eq 'D') {
    Write-Host "`n[D] recent files + Find in Files folder history cleanup enabled"
    Reset-Sandbox
    Set-Options 1 1 1
    # Seed network entries into config.xml (Notepad++ reads them and writes them back on exit)
    $x = Load-Xml $configXml
    $root = $x.DocumentElement
    $h = $root.SelectSingleNode('History')
    if (-not $h) { $h = $x.CreateElement('History'); $h.SetAttribute('nbMaxFile', '10'); [void]$root.AppendChild($h) }
    foreach ($f in @($localKo, $netB, "\\192.0.2.1\off\x.txt")) { $e = $x.CreateElement('File'); $e.SetAttribute('filename', $f); [void]$h.AppendChild($e) }
    $fh = $root.SelectSingleNode('FindHistory')
    foreach ($p in @($localDir, $shareUnc, "${Drive}:\")) { $e = $x.CreateElement('Path'); $e.SetAttribute('name', $p); [void]$fh.PrependChild($e) }
    # Save like TinyXml does (no BOM, ASCII + &#x..;) so every Notepad++ version reads it
    $ws = New-Object System.Xml.XmlWriterSettings
    $ws.Encoding = [Text.Encoding]::ASCII
    $ws.Indent = $true
    $ws.IndentChars = '    '
    $w = [System.Xml.XmlWriter]::Create($configXml, $ws)
    $x.Save($w)
    $w.Close()
    # keep the declaration saying UTF-8 (pugixml keeps the declaration and later writes raw UTF-8)
    $seed = [IO.File]::ReadAllText($configXml).Replace('encoding="us-ascii"', 'encoding="UTF-8"')
    [IO.File]::WriteAllText($configXml, $seed, (New-Object Text.UTF8Encoding($false)))

    $n = Start-SandboxNpp $nppDir @($localA, $netA)
    Check (Test-NppMenuChecked $n $menu.Recent) 'menu checked: recent files'
    Check (Test-NppMenuChecked $n $menu.Find) 'menu checked: find history'
    [void](Close-SandboxNpp $n)
    $hist = History-Files
    Check (($hist -contains $localKo) -and -not ($hist -contains $netB) -and -not ($hist -contains "\\192.0.2.1\off\x.txt") -and -not ($hist -contains $netA)) 'recent files: only network entries removed, session files not added'
    $fp = FindPaths
    Check (($fp -contains $localDir) -and -not ($fp -contains $shareUnc) -and -not ($fp -contains "${Drive}:\")) 'find folder history: only network entries removed'
    Check (Test-Path "$configXml.nrr-original.bak") 'config.xml original backup'
    Check (-not ((Session-Files).Name -contains $netA)) 'removed from session too'
}

# ---------------------------------------------------------------- E. close now
if (-not $Only -or $Only -eq 'E') {
    Write-Host "`n[E] 'Close network files now'"
    Reset-Sandbox
    Set-Options 1 0 0
    $n = Start-SandboxNpp $nppDir @($localA, $netA, $netB, $netDirty)
    Select-Doc $n 3; Send-Text $n 'DIRTY '
    Invoke-NppMenu $n $menu.Close
    $msg = Close-NppDialog $n
    Write-Host ("  dialog: " + ($msg -replace "`n", ' / '))
    Check ($msg -match 'Closed 2 network file') '2 network files closed'
    Check ($msg -match 'net_dirty') 'modified file reported as not closed'
    Check ((Get-OpenFileCount $n) -eq 2) '2 tabs left (local + modified)'
    Start-Sleep -Seconds 8
    [void](Close-SandboxNpp $n)
    $names = (Session-Files).Name
    Check (($names -contains $localA) -and ($names -contains $netDirty) -and @($names).Count -eq 2) 'session: local + modified network file'
}

# ---------------------------------------------------------------- K. Korean UI
if (-not $Only -or $Only -eq 'K') {
    Write-Host "`n[K] Korean UI (nativeLang.xml = korean.xml) -> Korean menu"
    Reset-Sandbox
    Set-Options 1 0 0
    Copy-Item (Join-Path $nppDir 'localization\korean.xml') $nativeLang -Force
    $n = Start-SandboxNpp $nppDir @($localA, $netA)
    Check (Test-NppMenuChecked $n '끌 때 세션에서 네트워크 파일 빼기') 'Korean menu item present and checked'
    Invoke-NppMenu $n '열린 네트워크 파일 지금 닫기'
    $msg = Close-NppDialog $n
    Write-Host ("  dialog: " + ($msg -replace "`n", ' / '))
    Check ($msg -match '1개를 닫았습니다') 'Korean dialog text'
    [void](Close-SandboxNpp $n)
    Remove-Item -Force $nativeLang
    $n = Start-SandboxNpp $nppDir
    Check (Test-NppMenuChecked $n $menu.Session) 'back to English without nativeLang.xml'
    [void](Close-SandboxNpp $n)
}

Write-Host "`npassed $script:pass, failed $script:fail"
if ($script:fail -gt 0) { exit 1 }
