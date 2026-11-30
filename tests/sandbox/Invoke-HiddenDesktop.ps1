<#
  Runs the sandbox integration tests on a separate, never-shown desktop so no Notepad++ window
  appears on the user's screen.

  How it works
    - CreateDesktop("NlsTest_<pid>") in the current window station. It is never switched to
      (no SwitchDesktop), so nothing on it is visible, in the taskbar or in Alt+Tab.
    - Starts powershell.exe on that desktop (STARTUPINFO.lpDesktop, CREATE_NO_WINDOW) running
      Run-SandboxTests.ps1. Its children (Notepad++) inherit that desktop. The driver finds
      windows with EnumWindows, which only lists windows of the caller's desktop.
    - Probe first: before any test, two windowless child levels report the desktop they were
      given (GetThreadDesktop + GetUserObjectInformation). If that is not the hidden desktop,
      nothing is run.
    - Watchdog: while the tests run, every 100 ms the visible desktop is checked for top-level
      windows owned by the test powershell or by any notepad++.exe under sandbox\. If one is
      found, the test processes are terminated at once (sandbox processes only) and the run fails.
    Note: message boxes (scenarios E and K) may still play the system sound.

  Usage
    powershell -ExecutionPolicy Bypass -File tests\sandbox\Invoke-HiddenDesktop.ps1 -Npp npp896x86 -Drive Y [-Only C]
    -ProbeOnly   only run the desktop probe (starts no Notepad++)
  Exit code: test exit code; 10 probe failed; 11 watchdog stopped the run; 12 timeout.
#>
param(
    [string]$Npp = 'npp87',
    [string]$Drive = 'Y',
    [string]$Only = '',
    [int]$TimeoutSec = 900,
    [switch]$ProbeOnly
)
$ErrorActionPreference = 'Stop'

Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;

public static class NlsDesk
{
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    public struct STARTUPINFO
    {
        public int cb; public string lpReserved; public string lpDesktop; public string lpTitle;
        public int dwX, dwY, dwXSize, dwYSize, dwXCountChars, dwYCountChars, dwFillAttribute, dwFlags;
        public short wShowWindow, cbReserved2; public IntPtr lpReserved2, hStdInput, hStdOutput, hStdError;
    }
    [StructLayout(LayoutKind.Sequential)]
    public struct PROCESS_INFORMATION { public IntPtr hProcess, hThread; public int dwProcessId, dwThreadId; }

    [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    public static extern IntPtr CreateDesktop(string name, IntPtr dev, IntPtr devmode, int flags, uint access, IntPtr sa);
    [DllImport("user32.dll", SetLastError = true)] public static extern bool CloseDesktop(IntPtr h);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    public static extern bool CreateProcess(string app, StringBuilder cmd, IntPtr pa, IntPtr ta, bool inherit,
        uint flags, IntPtr env, string dir, ref STARTUPINFO si, out PROCESS_INFORMATION pi);
    [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr h);
    [DllImport("kernel32.dll")] public static extern uint WaitForSingleObject(IntPtr h, uint ms);
    [DllImport("kernel32.dll")] public static extern bool GetExitCodeProcess(IntPtr h, out uint code);
    [DllImport("kernel32.dll")] public static extern bool TerminateProcess(IntPtr h, uint code);

    public delegate bool EnumProc(IntPtr h, IntPtr l);
    [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc f, IntPtr l);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);

    // Visible top-level windows on THIS (the user's) desktop owned by one of pids.
    public static int VisibleWindowsOf(HashSet<int> pids)
    {
        int n = 0;
        EnumWindows((h, l) => { uint p; GetWindowThreadProcessId(h, out p); if (pids.Contains((int)p) && IsWindowVisible(h)) n++; return true; }, IntPtr.Zero);
        return n;
    }

    // Starts cmd on the given desktop without a console window. Returns the process handle.
    public static IntPtr Start(string cmd, string desktop, string dir, out int pid)
    {
        var si = new STARTUPINFO();
        si.cb = Marshal.SizeOf(typeof(STARTUPINFO));
        si.lpDesktop = desktop;
        PROCESS_INFORMATION pi;
        const uint CREATE_NO_WINDOW = 0x08000000;
        if (!CreateProcess(null, new StringBuilder(cmd), IntPtr.Zero, IntPtr.Zero, false, CREATE_NO_WINDOW, IntPtr.Zero, dir, ref si, out pi))
            throw new System.ComponentModel.Win32Exception();
        CloseHandle(pi.hThread);
        pid = pi.dwProcessId;
        return pi.hProcess;
    }
}
'@

$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$sandbox = Join-Path $repo 'sandbox'
$outDir = Join-Path $repo 'build\sandbox-logs'
New-Item -ItemType Directory -Force $outDir | Out-Null
$ps = Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe'
$deskName = "NlsTest_$PID"
$deskPath = "WinSta0\$deskName"

function Run-OnDesktop([string]$command, [string]$log, [int]$timeoutSec, [switch]$Watch) {
    $cmdLine = "`"$ps`" -NoProfile -ExecutionPolicy Bypass -Command `"$command *> '$log'; exit `$LASTEXITCODE`""
    $childPid = 0
    $h = [NlsDesk]::Start($cmdLine, $deskPath, $repo, [ref]$childPid)
    $sw = [Diagnostics.Stopwatch]::StartNew()
    try {
        while ($true) {
            if ([NlsDesk]::WaitForSingleObject($h, 100) -eq 0) { break }
            if ($Watch) {
                $pids = New-Object 'System.Collections.Generic.HashSet[int]'
                [void]$pids.Add($childPid)
                Get-Process -Name 'notepad++' -ErrorAction SilentlyContinue | Where-Object {
                    try { $_.Path -and $_.Path.StartsWith($sandbox + '\', [StringComparison]::OrdinalIgnoreCase) } catch { $false }
                } | ForEach-Object { [void]$pids.Add($_.Id) }
                if ([NlsDesk]::VisibleWindowsOf($pids) -gt 0) {
                    Stop-TestProcesses $h
                    Write-Host 'WATCHDOG: a test window appeared on the visible desktop - run stopped' -ForegroundColor Red
                    return 11
                }
            }
            if ($sw.Elapsed.TotalSeconds -ge $timeoutSec) {
                Stop-TestProcesses $h
                Write-Host 'timeout - run stopped' -ForegroundColor Red
                return 12
            }
        }
        $code = 0
        [void][NlsDesk]::GetExitCodeProcess($h, [ref]$code)
        return [int]$code
    } finally { [void][NlsDesk]::CloseHandle($h) }
}

# Terminates only the test powershell and notepad++.exe processes under sandbox\.
function Stop-TestProcesses([IntPtr]$h) {
    [void][NlsDesk]::TerminateProcess($h, 99)
    Get-Process -Name 'notepad++' -ErrorAction SilentlyContinue | Where-Object {
        try { $_.Path -and $_.Path.StartsWith($sandbox + '\', [StringComparison]::OrdinalIgnoreCase) } catch { $false }
    } | ForEach-Object { $_.Kill() }
}

$desk = [NlsDesk]::CreateDesktop($deskName, [IntPtr]::Zero, [IntPtr]::Zero, 0, 0x10000000, [IntPtr]::Zero)
if ($desk -eq [IntPtr]::Zero) { throw "CreateDesktop failed ($([Runtime.InteropServices.Marshal]::GetLastWin32Error()))" }
try {
    # ---- probe: which desktop do the child and its child (started like Notepad++) get?
    $probe = Join-Path $outDir 'probe.txt'
    $probeScript = Join-Path $outDir 'probe.ps1'
    @'
Add-Type -TypeDefinition @"
using System; using System.Runtime.InteropServices; using System.Text;
public static class P {
  [DllImport("user32.dll")] static extern IntPtr GetThreadDesktop(uint id);
  [DllImport("kernel32.dll")] static extern uint GetCurrentThreadId();
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern bool GetUserObjectInformation(IntPtr h, int i, StringBuilder b, int n, out int need);
  public static string Desk() { var b = new StringBuilder(256); int n; GetUserObjectInformation(GetThreadDesktop(GetCurrentThreadId()), 2, b, 512, out n); return b.ToString(); }
}
"@
"level1=" + [P]::Desk()
$si = New-Object Diagnostics.ProcessStartInfo((Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe'), ('-NoProfile -ExecutionPolicy Bypass -File "' + $PSCommandPath + '" -Level2'))
$si.UseShellExecute = $false; $si.CreateNoWindow = $true; $si.RedirectStandardOutput = $true
if ($args -contains '-Level2') { return }
$p = [Diagnostics.Process]::Start($si); $o = $p.StandardOutput.ReadToEnd(); $p.WaitForExit()
"level2=" + (($o -split "`n" | Where-Object { $_ -like 'level1=*' }) -replace 'level1=', '').Trim()
'@ | Set-Content -Path $probeScript -Encoding UTF8
    $code = Run-OnDesktop "& '$probeScript'" $probe 60 -Watch
    $lines = Get-Content $probe
    $l1 = ($lines | Where-Object { $_ -like 'level1=*' }) -replace 'level1=', ''
    $l2 = ($lines | Where-Object { $_ -like 'level2=*' }) -replace 'level2=', ''
    Write-Host "probe: child desktop '$l1', grandchild desktop '$l2' (expected '$deskName')"
    if ($code -ne 0 -or $l1 -ne $deskName -or $l2 -ne $deskName) {
        Write-Host 'probe failed - tests not started' -ForegroundColor Red
        exit 10
    }
    if ($ProbeOnly) { exit 0 }

    # ---- the tests
    $log = Join-Path $outDir "$Npp.log"
    $args2 = "-Npp '$Npp' -Drive '$Drive'"
    if ($Only) { $args2 += " -Only '$Only'" }
    $test = Join-Path $PSScriptRoot 'Run-SandboxTests.ps1'
    $code = Run-OnDesktop "& '$test' $args2" $log $TimeoutSec -Watch
    Get-Content $log | ForEach-Object { Write-Host $_ }
    Write-Host "exit code $code"
    exit $code
} finally {
    [void][NlsDesk]::CloseDesktop($desk)
}
