# Test helper: starts and drives a portable Notepad++ from sandbox\.
# Windows are always found by the process ID we started (never FindWindow), so no other
# Notepad++ is ever touched. Run the tests through Invoke-HiddenDesktop.ps1 so the windows live
# on a separate desktop and never show up on the user's screen.

Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;

public static class NlsWin
{
    public delegate bool EnumProc(IntPtr h, IntPtr l);
    [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc f, IntPtr l);
    [DllImport("user32.dll")] public static extern bool EnumChildWindows(IntPtr p, EnumProc f, IntPtr l);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] public static extern bool IsWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern IntPtr SendMessageTimeout(IntPtr h, uint m, IntPtr w, IntPtr l, uint flags, uint timeout, out IntPtr result);
    [DllImport("user32.dll")] public static extern IntPtr GetMenu(IntPtr h);
    [DllImport("user32.dll")] public static extern int GetMenuItemCount(IntPtr m);
    [DllImport("user32.dll")] public static extern IntPtr GetSubMenu(IntPtr m, int pos);
    [DllImport("user32.dll")] public static extern uint GetMenuItemID(IntPtr m, int pos);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int GetMenuString(IntPtr m, uint id, StringBuilder s, int n, uint flags);
    [DllImport("user32.dll")] public static extern uint GetMenuState(IntPtr m, uint id, uint flags);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);

    public static string ClassOf(IntPtr h) { var s = new StringBuilder(256); GetClassName(h, s, 256); return s.ToString(); }
    public static string TextOf(IntPtr h) { var s = new StringBuilder(1024); GetWindowText(h, s, 1024); return s.ToString(); }

    public static List<IntPtr> TopWindows(uint pid)
    {
        var r = new List<IntPtr>();
        EnumWindows((h, l) => { uint p; GetWindowThreadProcessId(h, out p); if (p == pid) r.Add(h); return true; }, IntPtr.Zero);
        return r;
    }
    public static List<IntPtr> Children(IntPtr parent)
    {
        var r = new List<IntPtr>();
        EnumChildWindows(parent, (h, l) => { r.Add(h); return true; }, IntPtr.Zero);
        return r;
    }
    public static long Send(IntPtr h, uint m, long w, long l)
    {
        IntPtr res;
        IntPtr ok = SendMessageTimeout(h, m, new IntPtr(w), new IntPtr(l), 0x0002 /*ABORTIFHUNG*/, 5000, out res);
        if (ok == IntPtr.Zero) throw new Exception("SendMessageTimeout failed");
        return res.ToInt64();
    }
    // find a menu item ID by its text (submenus included)
    public static int FindMenuId(IntPtr menu, string text)
    {
        int n = GetMenuItemCount(menu);
        for (int i = 0; i < n; i++)
        {
            IntPtr sub = GetSubMenu(menu, i);
            if (sub != IntPtr.Zero) { int id = FindMenuId(sub, text); if (id != -1) return id; continue; }
            var s = new StringBuilder(256);
            GetMenuString(menu, (uint)i, s, 256, 0x400 /*MF_BYPOSITION*/);
            if (s.ToString().Replace("&", "") == text) return (int)GetMenuItemID(menu, i);
        }
        return -1;
    }
    // same, but only inside the submenu named parent (e.g. the plugin's own submenu)
    public static int FindMenuIdIn(IntPtr menu, string parent, string text)
    {
        int n = GetMenuItemCount(menu);
        for (int i = 0; i < n; i++)
        {
            IntPtr sub = GetSubMenu(menu, i);
            if (sub == IntPtr.Zero) continue;
            var s = new StringBuilder(256);
            GetMenuString(menu, (uint)i, s, 256, 0x400 /*MF_BYPOSITION*/);
            if (s.ToString().Replace("&", "") == parent) return FindMenuId(sub, text);
            int id = FindMenuIdIn(sub, parent, text);
            if (id != -1) return id;
        }
        return -1;
    }
}
'@

$NPPMSG = 0x400 + 1000
$script:NPPM_GETNBOPENFILES = $NPPMSG + 7
$script:NPPM_ACTIVATEDOC = $NPPMSG + 28
$script:WM_CLOSE = 0x0010
$script:WM_COMMAND = 0x0111
$script:WM_CHAR = 0x0102
$script:IDM_FILE_NEW = 41001

function Get-NppMainWindow([System.Diagnostics.Process]$p) {
    foreach ($h in [NlsWin]::TopWindows([uint32]$p.Id)) {
        if ([NlsWin]::ClassOf($h) -eq 'Notepad++' -and [NlsWin]::IsWindowVisible($h)) { return $h }
    }
    return [IntPtr]::Zero
}

# -DialogButton: while waiting for the main window, press this button (text without '&') in any
# dialog of the process, e.g. 'Always load network paths' for the "Network Path Warning" that
# Notepad++ 8.9.9 shows when the session has network files. The dialog texts are in $script:StartDialogs.
function Start-SandboxNpp([string]$NppDir, [string[]]$Files = @(), [int]$TimeoutSec = 20, [string]$DialogButton = '') {
    $exe = Join-Path $NppDir 'notepad++.exe'
    # -multiInst: never attach to an already running Notepad++ (no FindWindow, no messages to it).
    # No -nosession: session saving is what we test.
    # CreateProcess without ShellExecute so the child inherits this process's desktop
    # (the hidden desktop when started by Invoke-HiddenDesktop.ps1).
    $argList = @('-multiInst') + ($Files | ForEach-Object { '"' + $_ + '"' })
    $si = New-Object Diagnostics.ProcessStartInfo($exe, ($argList -join ' '))
    $si.UseShellExecute = $false
    $si.WorkingDirectory = $NppDir
    $p = [Diagnostics.Process]::Start($si)
    $deadline = (Get-Date).AddSeconds($TimeoutSec)
    $script:StartDialogs = @()
    $pressed = @{}
    while ((Get-Date) -lt $deadline) {
        Start-Sleep -Milliseconds 300
        if ($DialogButton) {
            foreach ($d in [NlsWin]::TopWindows([uint32]$p.Id)) {
                if ([NlsWin]::ClassOf($d) -ne '#32770' -or -not [NlsWin]::IsWindowVisible($d) -or $pressed[$d]) { continue }
                $kids = [NlsWin]::Children($d)
                $btn = $kids | Where-Object { [NlsWin]::ClassOf($_) -eq 'Button' -and ([NlsWin]::TextOf($_) -replace '&', '') -eq $DialogButton } | Select-Object -First 1
                if ($btn) {
                    $text = @($kids | Where-Object { [NlsWin]::ClassOf($_) -eq 'Static' } | ForEach-Object { [NlsWin]::TextOf($_) } | Where-Object { $_ }) -join ' '
                    $script:StartDialogs += "[$([NlsWin]::TextOf($d))] $text"
                    [void][NlsWin]::PostMessage($btn, 0x00F5, [IntPtr]::Zero, [IntPtr]::Zero)   # BM_CLICK
                    $pressed[$d] = $true
                }
            }
        }
        $h = Get-NppMainWindow $p
        if ($h -ne [IntPtr]::Zero) { Start-Sleep -Seconds 2; return @{ Process = $p; Hwnd = $h } }
    }
    # what is there instead (a dialog?): class, visibility, text of the process's windows and their static texts
    $info = @()
    if ($p.HasExited) { $info += "process exited, code $($p.ExitCode)" }
    else {
        foreach ($w in [NlsWin]::TopWindows([uint32]$p.Id)) {
            $t = @([NlsWin]::Children($w) | Where-Object { [NlsWin]::ClassOf($_) -in 'Static', 'Button' } | ForEach-Object { [NlsWin]::TextOf($_) } | Where-Object { $_ })
            $info += "[$([NlsWin]::ClassOf($w)) visible=$([NlsWin]::IsWindowVisible($w))] '$([NlsWin]::TextOf($w))' $($t -join ' / ')"
        }
    }
    $script:LastStartFailure = @{ Process = $p; Info = $info }
    throw ("sandbox Notepad++ window did not appear`n  " + ($info -join "`n  "))
}

function Close-SandboxNpp($npp, [int]$TimeoutSec = 30) {
    $sw = [Diagnostics.Stopwatch]::StartNew()
    [void][NlsWin]::PostMessage($npp.Hwnd, $script:WM_CLOSE, [IntPtr]::Zero, [IntPtr]::Zero)
    if (-not $npp.Process.WaitForExit($TimeoutSec * 1000)) { throw "sandbox Notepad++ did not exit within $TimeoutSec s" }
    return $sw.ElapsedMilliseconds
}

function Get-OpenFileCount($npp, [int]$View = 1) {   # 1 = main view, 2 = sub view
    return [NlsWin]::Send($npp.Hwnd, $script:NPPM_GETNBOPENFILES, 0, $View)
}

function Select-Doc($npp, [int]$Index, [int]$View = 0) {
    [void][NlsWin]::Send($npp.Hwnd, $script:NPPM_ACTIVATEDOC, $View, $Index)
    Start-Sleep -Milliseconds 300
}

function New-Doc($npp) {
    [void][NlsWin]::PostMessage($npp.Hwnd, $script:WM_COMMAND, [IntPtr]$script:IDM_FILE_NEW, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 500
}

function Send-Text($npp, [string]$Text) {
    $sci = [NlsWin]::Children($npp.Hwnd) | Where-Object { [NlsWin]::ClassOf($_) -eq 'Scintilla' -and [NlsWin]::IsWindowVisible($_) } | Select-Object -First 1
    if (-not $sci) { throw 'Scintilla window not found' }
    foreach ($ch in $Text.ToCharArray()) {
        [void][NlsWin]::PostMessage($sci, $script:WM_CHAR, [IntPtr][int]$ch, [IntPtr]::Zero)
    }
    Start-Sleep -Milliseconds 500
}

# -Parent: look only in a submenu with one of these names (other plugins have items with the
# same text, e.g. "About")
function Invoke-NppMenu($npp, [string]$Text, [string[]]$Parent = @()) {
    $m = [NlsWin]::GetMenu($npp.Hwnd)
    $id = -1
    if ($Parent) { foreach ($p in $Parent) { if ($id -lt 0) { $id = [NlsWin]::FindMenuIdIn($m, $p, $Text) } } }
    else { $id = [NlsWin]::FindMenuId($m, $Text) }
    if ($id -lt 0) { throw "menu item not found: $Parent > $Text" }
    [void][NlsWin]::PostMessage($npp.Hwnd, $script:WM_COMMAND, [IntPtr]$id, [IntPtr]::Zero)
}

function Test-NppMenuChecked($npp, [string]$Text) {
    $menu = [NlsWin]::GetMenu($npp.Hwnd)
    $id = [NlsWin]::FindMenuId($menu, $Text)
    if ($id -lt 0) { throw "menu item not found: $Text" }
    return (([NlsWin]::GetMenuState($menu, [uint32]$id, 0) -band 0x8) -ne 0)   # MF_CHECKED
}

# Finds the process's dialog (#32770), reads its text, runs $BeforeClose (e.g. a screenshot) and presses OK.
function Close-NppDialog($npp, [scriptblock]$BeforeClose = $null, [int]$WaitSec = 10) {
    $deadline = (Get-Date).AddSeconds($WaitSec)
    while ((Get-Date) -lt $deadline) {
        foreach ($h in [NlsWin]::TopWindows([uint32]$npp.Process.Id)) {
            if ([NlsWin]::ClassOf($h) -eq '#32770' -and [NlsWin]::IsWindowVisible($h)) {
                $texts = [NlsWin]::Children($h) | Where-Object { [NlsWin]::ClassOf($_) -eq 'Static' } | ForEach-Object { [NlsWin]::TextOf($_) }
                if ($BeforeClose) { & $BeforeClose }
                # press its (first) button, as a user would; IDOK as fallback
                $btn = [NlsWin]::Children($h) | Where-Object { [NlsWin]::ClassOf($_) -eq 'Button' } | Select-Object -First 1
                if ($btn) { [void][NlsWin]::PostMessage($btn, 0x00F5, [IntPtr]::Zero, [IntPtr]::Zero) }   # BM_CLICK
                else { [void][NlsWin]::PostMessage($h, $script:WM_COMMAND, [IntPtr]1, [IntPtr]::Zero) }   # IDOK
                # wait until it is gone, so the next Close-NppDialog does not read this one again
                $gone = (Get-Date).AddSeconds(5)
                while ([NlsWin]::IsWindow($h) -and [NlsWin]::IsWindowVisible($h) -and (Get-Date) -lt $gone) { Start-Sleep -Milliseconds 100 }
                if ([NlsWin]::IsWindow($h) -and [NlsWin]::IsWindowVisible($h)) { throw 'dialog did not close' }
                Start-Sleep -Milliseconds 300
                return (($texts | Where-Object { $_ }) -join "`n")
            }
        }
        Start-Sleep -Milliseconds 200
    }
    throw 'no dialog appeared'
}

function Get-StartDialogs { return @($script:StartDialogs) }

# Puts the main window on top (for screenshots): topmost and back, then foreground.
function Show-NppOnTop($npp) {
    $flags = 0x0001 -bor 0x0002 -bor 0x0040   # SWP_NOSIZE | SWP_NOMOVE | SWP_SHOWWINDOW
    [void][NlsWin]::SetWindowPos($npp.Hwnd, [IntPtr](-1), 0, 0, 0, 0, $flags)   # HWND_TOPMOST
    [void][NlsWin]::SetWindowPos($npp.Hwnd, [IntPtr](-2), 0, 0, 0, 0, $flags)   # HWND_NOTOPMOST
    [void][NlsWin]::SetForegroundWindow($npp.Hwnd)
}

Export-ModuleMember -Function *
