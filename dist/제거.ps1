<#
  Uninstall the Notepad++ plugin "No Remote Reopen" (NoRemoteReopen).

  - Needs administrator rights (re-launches itself through UAC when needed).
  - Removes <Notepad++>\plugins\NoRemoteReopen, and the earlier private name
    plugins\NppLocalSession if it is still there, from every installation found
    (-NppDir, registry 64/32-bit views, Program Files, Program Files (x86)).
  - If Notepad++ is running it asks to close it (or, with -CloseNpp, sends a normal close
    request) and waits. It never kills Notepad++.
  - Keeps the settings/log (%APPDATA%\Notepad++\plugins\Config\NoRemoteReopen.ini/.log) and the
    first-run backups (session.xml.nrr-original.bak, config.xml.nrr-original.bak).

  Switches: -NppDir <folder>, -CloseNpp, -TimeoutSec <n>, -NoPause (same meaning as in 설치.ps1)
  Exit code: 0 ok, 1 error, 2 Notepad++ still running after -TimeoutSec.
#>
param(
    [string]$NppDir = '',
    [switch]$CloseNpp,
    [int]$TimeoutSec = 0,
    [switch]$NoPause,
    [switch]$Elevated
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

$principal = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    $argList = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$PSCommandPath`"", '-Elevated')
    if ($NppDir) { $argList += @('-NppDir', "`"$NppDir`"") }
    if ($CloseNpp) { $argList += '-CloseNpp' }
    if ($TimeoutSec) { $argList += @('-TimeoutSec', "$TimeoutSec") }
    if ($NoPause) { $argList += '-NoPause' }
    try {
        $p = Start-Process -FilePath 'powershell.exe' -Verb RunAs -ArgumentList $argList -PassThru -Wait
        exit $p.ExitCode
    } catch {
        Write-Host (Msg '관리자 권한을 얻지 못해 제거하지 않았습니다.' 'Administrator rights were not granted; nothing removed.') -ForegroundColor Red
        Finish 1
    }
}

function Find-NppDirs {
    if ($NppDir) {
        if (Test-Path $NppDir) { return @((Resolve-Path $NppDir).Path.TrimEnd('')) }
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
        if (-not (Test-Path (Join-Path $d 'plugins\NoRemoteReopen')) -and -not (Test-Path (Join-Path $d 'plugins\NppLocalSession'))) { continue }
        $full = (Resolve-Path $d).Path.TrimEnd('\')
        if (-not $seen.ContainsKey($full.ToLowerInvariant())) { $seen[$full.ToLowerInvariant()] = $true; $full }
    }
}

function Get-Running([string]$dir) {
    $prefix = $dir.TrimEnd('\') + '\'
    @(Get-Process -Name 'notepad++' -ErrorAction SilentlyContinue | Where-Object {
            try { $_.Path -and $_.Path.StartsWith($prefix, [StringComparison]::OrdinalIgnoreCase) } catch { $false } })
}

function Wait-NppClosed([string]$dir) {
    $running = Get-Running $dir
    if ($running.Count -eq 0) { return $true }
    Write-Host (Msg "Notepad++ 가 실행 중입니다($dir). 제거하려면 닫아야 합니다." "Notepad++ is running ($dir). It must be closed first.") -ForegroundColor Yellow
    $ask = $CloseNpp
    if (-not $CloseNpp -and -not $NoPause) {
        $ans = Read-Host (Msg 'Notepad++ 에 닫기를 요청할까요? (Y = 닫기 요청, 그 밖 = 직접 닫을 때까지 기다림)' 'Ask Notepad++ to close? (Y = send close request, anything else = wait until you close it)')
        $ask = $ans -match '^[Yy]'
    }
    if ($ask) { foreach ($p in $running) { [void]$p.CloseMainWindow() } }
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
        Write-Host (Msg '설치돼 있지 않습니다.' 'The plugin is not installed.')
        Finish 0
    }
    foreach ($dir in $dirs) {
        $targets = @('plugins\NoRemoteReopen', 'plugins\NppLocalSession') |
            ForEach-Object { Join-Path $dir $_ } | Where-Object { Test-Path $_ }
        if (@($targets).Count -eq 0) { Write-Host ((Msg '설치돼 있지 않습니다: ' 'Not installed: ') + $dir); continue }
        if (-not (Wait-NppClosed $dir)) {
            Write-Host (Msg 'Notepad++ 가 아직 실행 중이라 제거하지 않았습니다.' 'Notepad++ is still running; not removed.') -ForegroundColor Red
            $code = 2
            continue
        }
        foreach ($t in $targets) {
            Remove-Item -Recurse -Force $t
            Write-Host ((Msg '제거했습니다: ' 'Removed: ') + $t) -ForegroundColor Green
        }
    }
    Write-Host (Msg '설정·기록 파일과 원본 백업은 남겨 두었습니다(설치_방법.txt 참고).' 'Settings, log and the original backups were kept (see INSTALL.txt).')
} catch {
    Write-Host ((Msg '제거하지 못했습니다: ' 'Uninstall failed: ') + $_.Exception.Message) -ForegroundColor Red
    $code = 1
}
Finish $code
