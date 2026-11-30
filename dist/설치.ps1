<#
  Install the Notepad++ plugin "No Remote Reopen" (NoRemoteReopen).

  - Needs administrator rights (re-launches itself through UAC when needed).
  - Finds Notepad++ via -NppDir, the registry (64-bit and 32-bit views) and
    Program Files / Program Files (x86). Installs into every installation found.
  - Picks the DLL that matches notepad++.exe (x64\ or x86\ next to this script).
  - Removes the plugin's earlier private name (plugins\NppLocalSession) so the two never run
    together, and moves an old NppLocalSession.ini/.log to NoRemoteReopen.ini/.log.
  - If Notepad++ is running it asks to close it (or, with -CloseNpp, sends a normal close
    request like clicking X) and waits. It never kills Notepad++.

  Switches (for unattended use):
    -NppDir <folder>   install only into this Notepad++ folder
    -CloseNpp          send a close request to running Notepad++ without asking
    -TimeoutSec <n>    give up if Notepad++ is still running after n seconds (0 = wait forever)
    -NoPause           do not wait for Enter at the end
  Exit code: 0 ok, 1 error, 2 Notepad++ still running after -TimeoutSec, 3 nothing to install into.
#>
param(
    [string]$NppDir = '',
    [switch]$CloseNpp,
    [int]$TimeoutSec = 0,
    [switch]$NoPause,
    [switch]$Elevated,
    [string]$UserAppData = $env:APPDATA   # the invoking user's %APPDATA%, kept across elevation
)
$ErrorActionPreference = 'Stop'
$ko = ((Get-UICulture).Name -like 'ko*') -or ((Get-Culture).Name -like 'ko*')
function Msg([string]$k, [string]$e) { if ($ko) { $k } else { $e } }

function Finish([int]$code) {
    if (-not $NoPause) {
        Write-Host ''
        [void](Read-Host (Msg 'Enter 를 누르면 창을 닫습니다' 'Press Enter to close'))
    }
    exit $code
}

# ---- administrator rights
$principal = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    $argList = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$PSCommandPath`"", '-Elevated')
    if ($NppDir) { $argList += @('-NppDir', "`"$NppDir`"") }
    if ($CloseNpp) { $argList += '-CloseNpp' }
    if ($TimeoutSec) { $argList += @('-TimeoutSec', "$TimeoutSec") }
    if ($NoPause) { $argList += '-NoPause' }
    if ($UserAppData) { $argList += @('-UserAppData', "`"$UserAppData`"") }
    try {
        $p = Start-Process -FilePath 'powershell.exe' -Verb RunAs -ArgumentList $argList -PassThru -Wait
        exit $p.ExitCode
    } catch {
        Write-Host (Msg '관리자 권한을 얻지 못해 설치하지 않았습니다.' 'Administrator rights were not granted; nothing installed.') -ForegroundColor Red
        Finish 1
    }
}

function Get-PeArch([string]$exe) {
    $fs = [IO.File]::OpenRead($exe)
    try {
        $br = New-Object IO.BinaryReader($fs)
        $fs.Position = 0x3C; $pe = $br.ReadInt32()
        $fs.Position = $pe + 4; $m = $br.ReadUInt16()
    } finally { $fs.Close() }
    switch ($m) { 0x8664 { 'x64' } 0x14C { 'x86' } 0xAA64 { 'arm64' } default { 'unknown' } }
}

function Find-NppDirs {
    if ($NppDir) {
        if (Test-Path (Join-Path $NppDir 'notepad++.exe')) { return @((Resolve-Path $NppDir).Path.TrimEnd('')) }
        return @()
    }
    $c = New-Object System.Collections.Generic.List[string]
    foreach ($key in 'HKLM:\SOFTWARE\Notepad++', 'HKLM:\SOFTWARE\WOW6432Node\Notepad++') {
        try { $v = (Get-ItemProperty -Path $key -ErrorAction Stop).'(default)'; if ($v) { $c.Add($v) } } catch {}
    }
    $c.Add((Join-Path $env:ProgramFiles 'Notepad++'))
    if (${env:ProgramFiles(x86)}) { $c.Add((Join-Path ${env:ProgramFiles(x86)} 'Notepad++')) }
    $seen = @{}
    foreach ($d in $c) {
        if (-not (Test-Path (Join-Path $d 'notepad++.exe'))) { continue }
        $full = (Resolve-Path $d).Path.TrimEnd('\')
        if (-not $seen.ContainsKey($full.ToLowerInvariant())) { $seen[$full.ToLowerInvariant()] = $true; $full }
    }
}

function Get-Running([string]$dir) {
    $prefix = $dir.TrimEnd('\') + '\'
    @(Get-Process -Name 'notepad++' -ErrorAction SilentlyContinue | Where-Object {
            try { $_.Path -and $_.Path.StartsWith($prefix, [StringComparison]::OrdinalIgnoreCase) } catch { $false } })
}

# Waits until no Notepad++ from $dir runs. Returns $false on timeout.
function Wait-NppClosed([string]$dir) {
    $running = Get-Running $dir
    if ($running.Count -eq 0) { return $true }
    Write-Host ''
    Write-Host (Msg "Notepad++ 가 실행 중입니다($dir). 설치하려면 닫아야 합니다." "Notepad++ is running ($dir). It must be closed first.") -ForegroundColor Yellow
    $ask = $CloseNpp
    if (-not $CloseNpp -and -not $NoPause) {
        $ans = Read-Host (Msg 'Notepad++ 에 닫기를 요청할까요? (Y = 닫기 요청, 그 밖 = 직접 닫을 때까지 기다림)' 'Ask Notepad++ to close? (Y = send close request, anything else = wait until you close it)')
        $ask = $ans -match '^[Yy]'
    }
    if ($ask) {
        # Same as clicking X: Notepad++ may still ask about unsaved files.
        foreach ($p in $running) { [void]$p.CloseMainWindow() }
    }
    Write-Host (Msg 'Notepad++ 가 닫히기를 기다리는 중... (그만두려면 Ctrl+C)' 'Waiting for Notepad++ to close... (Ctrl+C to stop)')
    $sw = [Diagnostics.Stopwatch]::StartNew()
    while ((Get-Running $dir).Count -gt 0) {
        if ($TimeoutSec -gt 0 -and $sw.Elapsed.TotalSeconds -ge $TimeoutSec) { return $false }
        Start-Sleep -Seconds 1
    }
    return $true
}

$code = 0
try {
    $dirs = @(Find-NppDirs)
    if ($dirs.Count -eq 0) {
        Write-Host (Msg 'Notepad++ 를 찾지 못했습니다. -NppDir 로 폴더를 지정하세요.' 'Notepad++ not found. Use -NppDir to point to its folder.') -ForegroundColor Red
        Finish 3
    }
    foreach ($dir in $dirs) {
        $exe = Join-Path $dir 'notepad++.exe'
        $arch = Get-PeArch $exe
        $ver = (Get-Item $exe).VersionInfo.ProductVersion
        Write-Host ''
        Write-Host "Notepad++ $ver ($arch): $dir"
        $src = Join-Path $PSScriptRoot "$arch\NoRemoteReopen.dll"
        if (-not (Test-Path $src)) {
            Write-Host (Msg "  이 아키텍처($arch)용 DLL 이 없어 건너뜁니다." "  No DLL for this architecture ($arch); skipped.") -ForegroundColor Yellow
            $code = 1
            continue
        }
        if (-not (Wait-NppClosed $dir)) {
            Write-Host (Msg '  Notepad++ 가 아직 실행 중이라 설치하지 않았습니다.' '  Notepad++ is still running; not installed.') -ForegroundColor Red
            $code = 2
            continue
        }

        # copy under a temporary name -> verify -> rename
        $dstDir = Join-Path $dir 'plugins\NoRemoteReopen'
        New-Item -ItemType Directory -Force $dstDir | Out-Null
        $dst = Join-Path $dstDir 'NoRemoteReopen.dll'
        $tmp = "$dst.new"
        Copy-Item $src $tmp -Force
        Unblock-File $tmp -ErrorAction SilentlyContinue
        $h1 = (Get-FileHash $src -Algorithm SHA256).Hash
        if ($h1 -ne (Get-FileHash $tmp -Algorithm SHA256).Hash) {
            Remove-Item $tmp -Force
            throw (Msg '복사한 파일이 원본과 다릅니다.' 'The copied file differs from the source.')
        }
        Move-Item $tmp $dst -Force
        Write-Host ((Msg '  설치했습니다: ' '  Installed: ') + $dst) -ForegroundColor Green
        Write-Host "  SHA256 $h1"

        # earlier private name (NppLocalSession 1.0.x): remove its folder, move settings and log
        $oldDir = Join-Path $dir 'plugins\NppLocalSession'
        if (Test-Path $oldDir) {
            Remove-Item -Recurse -Force $oldDir
            Write-Host ((Msg '  옛 플러그인을 지웠습니다: ' '  Removed the old plugin: ') + $oldDir)
        }
        $cfgDirs = @((Join-Path $dir 'plugins\Config'))
        if ($UserAppData) { $cfgDirs += (Join-Path $UserAppData 'Notepad++\plugins\Config') }
        foreach ($cfg in $cfgDirs) {
            foreach ($ext in 'ini', 'log') {
                $old = Join-Path $cfg "NppLocalSession.$ext"
                $new = Join-Path $cfg "NoRemoteReopen.$ext"
                if ((Test-Path $old) -and -not (Test-Path $new)) {
                    Move-Item $old $new
                    Write-Host ((Msg '  옛 설정을 옮겼습니다: ' '  Moved old settings: ') + "$old -> $new")
                }
            }
        }
    }
    if ($code -eq 0) {
        Write-Host ''
        Write-Host (Msg 'Notepad++ 를 다시 켜면 [플러그인] 메뉴에 "원격 파일 다시 안 열기"가 보입니다.' 'Start Notepad++; the plugin appears as Plugins > No Remote Reopen.')
    }
} catch {
    Write-Host ''
    Write-Host ((Msg '설치하지 못했습니다: ' 'Installation failed: ') + $_.Exception.Message) -ForegroundColor Red
    $code = 1
}
Finish $code
