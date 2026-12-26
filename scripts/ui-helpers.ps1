# Shared functions of the UI Automation tests (loaded by dot-sourcing from ui-smoke.ps1 and the check of the portable package).
# The caller must define first: $exe (the LycanZip.exe to test), $shots (the folder for screenshots), $failures = 0.
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, System.Windows.Forms, System.Drawing
$env:LYCAN_NO_WELCOME = "1"   # the welcome window is for a first start; the tests that look at it clear this (LYCAN_FORCE_WELCOME)
$env:LYCAN_NO_DIALOGS = "1"   # the App under test fails at once on an error, with no CRT / WER dialog (it would block the test)
$AE = [Windows.Automation.AutomationElement]
$TS = [Windows.Automation.TreeScope]
$failures = 0
function Check($cond, $msg) { if ($cond) { Write-Host "ok  : $msg" } else { Write-Host "FAIL: $msg" -ForegroundColor Red; $script:failures++ } }

# Every mouse button and key of the tests goes through this: it stops the run when the window that would get it is not one of the tests (somebody uses the PC, a
# window was left open). On 2026-12-26 the tests clicked in the Downloads folder of the user and started a program there.
Add-Type -ReferencedAssemblies System.Windows.Forms -TypeDefinition @"
using System; using System.Runtime.InteropServices; using System.Text; using System.Threading;
public static class SafeInput {
    [DllImport("user32.dll", EntryPoint = "mouse_event")] static extern void Send(uint f, uint x, uint y, uint d, UIntPtr e);
    [DllImport("user32.dll")] static extern void keybd_event(byte k, byte s, uint f, UIntPtr e);
    [DllImport("user32.dll")] static extern bool GetCursorPos(out long pt);
    [DllImport("user32.dll")] static extern IntPtr WindowFromPoint(long pt);
    [DllImport("user32.dll")] static extern IntPtr GetAncestor(IntPtr h, uint f);
    [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
    public static Func<IntPtr, bool> Ours;   // set below
    static IntPtr Under() { long pt; GetCursorPos(out pt); return GetAncestor(WindowFromPoint(pt), 2); }
    static Exception Refused(string what, IntPtr h) { var s = new StringBuilder(200); GetWindowText(h, s, 200); return new InvalidOperationException(what + " refused: the window '" + s + "' is not one of the tests"); }
    public static void mouse_event(uint f, uint x, uint y, uint d, UIntPtr e) {
        if ((f & 0x2A) != 0) {
            var h = Under();
            for (int i = 0; i < 30 && !Ours(h); i++) { Thread.Sleep(100); h = Under(); }   // the console of a program that a test started goes away by itself
            if (!Ours(h)) throw Refused("mouse press", h);
        }
        if ((f & 0x54) != 0) {
            var h = Under();
            if (!Ours(h)) { keybd_event(0x1B, 0, 0, UIntPtr.Zero); keybd_event(0x1B, 0, 2, UIntPtr.Zero); Thread.Sleep(200); Send(f, x, y, d, e); throw Refused("drop", h); }   // Esc: nothing is dropped there
        }
        Send(f, x, y, d, e);
    }
    public static void SendWait(string keys) {
        IntPtr h = IntPtr.Zero;
        for (int i = 0; i < 20; i++) { h = GetForegroundWindow(); if (h != IntPtr.Zero && Ours(h)) { System.Windows.Forms.SendKeys.SendWait(keys); return; } Thread.Sleep(100); }
        throw Refused("keys", h);
    }
}
"@
Add-Type -Namespace SafeInputW -Name P -MemberDefinition '[DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint p);'
# Explorer windows that show a folder of this run ($t)
function Get-TestFolders { if ($t) { @((New-Object -ComObject Shell.Application).Windows()) | Where-Object { try { "$($_.Document.Folder.Self.Path)\".StartsWith("$t\", "OrdinalIgnoreCase") } catch { $false } } } }
[SafeInput]::Ours = {
    param($h)
    $id = [uint32]0; [SafeInputW.P]::GetWindowThreadProcessId($h, [ref]$id) | Out-Null
    $proc = Get-Process -Id $id -ErrorAction SilentlyContinue
    if ($proc.Path -and ($proc.Path -eq $exe -or ($t -and $proc.Path.StartsWith("$t\", "OrdinalIgnoreCase")))) { return $true }
    return ($proc.Name -eq "explorer") -and [bool](Get-TestFolders | Where-Object { [int64]$_.HWND -eq [int64]$h })
}
# The running processes of the copy under test (next to $exe) only: the user may have an installed LycanZip open, with work in it
function Get-Tested($name) { $path = Join-Path (Split-Path $exe) "$name.exe"; Get-Process $name -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $path } }
# Ends processes and waits until they are really gone: while the old LycanZip still holds the mutex of the single instance, a new one takes itself for the
# second, hands its file over and exits with code 0 ("Window not found")
function Stop-AndWait($procs) {
    foreach ($x in @($procs)) { if ($x) { Stop-Process -Id $x.Id -Force -ErrorAction SilentlyContinue; $x.WaitForExit(5000) | Out-Null } }
}
# Runs a PowerShell command on a hidden desktop of its own and returns its exit code (its output goes to this console). Windows made there never show
# up on the desktop of the user, and Windows refuses keys and mouse events sent from there, so nothing can end up in the windows of the user.
function Invoke-OnHiddenDesktop([string]$command) {   # (no double quotes in the command)
    Add-Type -TypeDefinition @"
using System; using System.Runtime.InteropServices; using System.Text;
public static class HiddenDesktop {
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)] struct STARTUPINFO { public int cb; public string reserved, desktop, title; public int x, y, w, h, cw, ch, fill, flags; public short show, cb2; public IntPtr r2, hIn, hOut, hErr; }
    [StructLayout(LayoutKind.Sequential)] struct PROCESS_INFORMATION { public IntPtr process, thread; public int pid, tid; }
    [DllImport("user32.dll", SetLastError = true, CharSet = CharSet.Unicode)] static extern IntPtr CreateDesktopW(string name, IntPtr device, IntPtr mode, uint flags, uint access, IntPtr sa);
    [DllImport("user32.dll")] static extern bool CloseDesktop(IntPtr desktop);
    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)] static extern bool CreateProcessW(string app, StringBuilder cmd, IntPtr pa, IntPtr ta, bool inherit, uint flags, IntPtr env, string dir, ref STARTUPINFO si, out PROCESS_INFORMATION pi);
    [DllImport("kernel32.dll")] static extern uint WaitForSingleObject(IntPtr h, uint ms);
    [DllImport("kernel32.dll")] static extern bool GetExitCodeProcess(IntPtr h, out int code);
    [DllImport("kernel32.dll")] static extern bool TerminateProcess(IntPtr h, uint code);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr h);
    static IntPtr desktop, process;
    public static void Start(string cmd) {
        string name = "LycanZipTest" + System.Diagnostics.Process.GetCurrentProcess().Id;
        desktop = CreateDesktopW(name, IntPtr.Zero, IntPtr.Zero, 0, 0x10000000, IntPtr.Zero);   // GENERIC_ALL
        if (desktop == IntPtr.Zero) throw new System.ComponentModel.Win32Exception();
        var si = new STARTUPINFO(); si.cb = Marshal.SizeOf(si); si.desktop = "winsta0\\" + name;
        PROCESS_INFORMATION pi;
        if (!CreateProcessW(null, new StringBuilder(cmd), IntPtr.Zero, IntPtr.Zero, true, 0, IntPtr.Zero, null, ref si, out pi)) throw new System.ComponentModel.Win32Exception();
        CloseHandle(pi.thread); process = pi.process;
    }
    public static bool Wait(uint ms) { return WaitForSingleObject(process, ms) == 0; }
    public static int ExitCode() { int c; GetExitCodeProcess(process, out c); return c; }
    public static void Close() {   // still running = the user pressed Ctrl+C
        if (process != IntPtr.Zero) { if (!Wait(0)) TerminateProcess(process, 1); CloseHandle(process); process = IntPtr.Zero; }
        if (desktop != IntPtr.Zero) { CloseDesktop(desktop); desktop = IntPtr.Zero; }
    }
}
"@
    $shell = (Get-Process -Id $PID).Path
    try {
        [HiddenDesktop]::Start("`"$shell`" -NoProfile -ExecutionPolicy Bypass -Command `"$command`"")
        while (-not [HiddenDesktop]::Wait(200)) { }   # short waits, so that Ctrl+C gets through
        return [HiddenDesktop]::ExitCode()
    } finally { [HiddenDesktop]::Close() }
}

function ByName($name) { New-Object Windows.Automation.PropertyCondition($AE::NameProperty, $name) }
# The first element of this name that is not (a part of) a tool tip: the buttons of a narrow window have no text, only a tip that says the same
# thing as the name of the button (the tip is a window of the process too, so it would be found first when the pointer is over the button).
function Find($win, $name) {
    $first = $win.FindFirst($TS::Descendants, (ByName $name))
    if (-not $first) { return $null }
    $walker = [Windows.Automation.TreeWalker]::ControlViewWalker
    $tipType = [Windows.Automation.ControlType]::ToolTip
    $inTip = {
        param($e)
        $x = $e
        # (the element can go away while it is looked at, a closing window: then it is no tip either)
        try { for ($i = 0; $i -lt 3 -and $x; $i++) { if ($x.Current.ControlType -eq $tipType) { return $true }; $x = $walker.GetParent($x) } } catch { }
        return $false
    }
    if (-not (& $inTip $first)) { return $first }
    foreach ($e in $win.FindAll($TS::Descendants, (ByName $name))) { if (-not (& $inTip $e)) { return $e } }
    return $first
}
function Wait-Find($win, $name, [int]$sec = 10) {
    $end = (Get-Date).AddSeconds($sec)
    do { $e = Find $win $name; if ($e) { return $e }; Start-Sleep -Milliseconds 150 } while ((Get-Date) -lt $end)
    return $null
}
function Click($el) {
    $w = [Windows.Automation.TreeWalker]::ControlViewWalker; $x = $el
    while ($x) {
        $p = $null
        if ($x.TryGetCurrentPattern([Windows.Automation.InvokePattern]::Pattern, [ref]$p)) { $p.Invoke(); return }
        if ($x.TryGetCurrentPattern([Windows.Automation.TogglePattern]::Pattern, [ref]$p)) { $p.Toggle(); return }
        $x = $w.GetParent($x)
    }
    throw "No clickable element found: $($el.Current.Name)"
}
function Open-SettingsTab($win, $name) {   # the settings page shows one tab at a time: the names are the Chinese UI texts (Basic / Compress / View / Explorer / Shortcuts / About)
    $bar = Wait-Find $win "設定分頁" 8
    if (-not $bar) { throw "The settings tab bar was not found" }
    $e = $bar.FindFirst($TS::Descendants, (ByName $name))
    if (-not $e) { throw "Settings tab not found: $name" }
    $sp = $null
    if ($e.TryGetCurrentPattern([Windows.Automation.SelectionItemPattern]::Pattern, [ref]$sp)) { $sp.Select() } else { Click $e }
    Start-Sleep -Milliseconds 500
}
function Find-Combo($win, $name) {
    # The label text of the settings page has the same name as the drop-down, so restrict to the ComboBox type
    $cond = New-Object Windows.Automation.AndCondition((ByName $name), (New-Object Windows.Automation.PropertyCondition($AE::ControlTypeProperty, [Windows.Automation.ControlType]::ComboBox)))
    $win.FindFirst($TS::Descendants, $cond)
}
function Combo-Selected($combo) {
    $s = $combo.GetCurrentPattern([Windows.Automation.SelectionPattern]::Pattern).Current.GetSelection()
    if ($s.Count) { $s[0].Current.Name } else { "" }
}
function Select-Combo($win, $comboName, $itemName) {
    $c = $null; $end = (Get-Date).AddSeconds(8)
    do { $c = Find-Combo $win $comboName; if (-not $c) { Start-Sleep -Milliseconds 250 } } while (-not $c -and (Get-Date) -lt $end)   # right after the page switch the control may not be in the UIA tree yet
    if (-not $c) { throw "Drop-down not found: $comboName" }
    $c.GetCurrentPattern([Windows.Automation.ExpandCollapsePattern]::Pattern).Expand(); Start-Sleep -Milliseconds 400
    # Only ListItem: the name of an option may equal that of another control (for example "Close" is also the close button of the title bar)
    $itemCond = New-Object Windows.Automation.AndCondition((ByName $itemName), (New-Object Windows.Automation.PropertyCondition($AE::ControlTypeProperty, [Windows.Automation.ControlType]::ListItem)))
    $i = $null; $end2 = (Get-Date).AddSeconds(3)
    do { $i = $win.FindFirst($TS::Descendants, $itemCond); if (-not $i) { Start-Sleep -Milliseconds 150 } } while (-not $i -and (Get-Date) -lt $end2)
    if (-not $i) { $c.GetCurrentPattern([Windows.Automation.ExpandCollapsePattern]::Pattern).Collapse(); throw "Item not found in the drop-down: $itemName" }
    $i.GetCurrentPattern([Windows.Automation.SelectionItemPattern]::Pattern).Select(); Start-Sleep -Milliseconds 300
}
# Typing into the windows of the tests must always happen with the English keyboard: with a Chinese input method (Bopomofo, Pinyin) the keys are
# eaten by the IME (the "save as" test lost the path it typed, single-key shortcuts such as P or T turn into Zhuyin). A new window starts with the
# layout of the window that was active when it was made, so every window that Get-Win returns is switched to the US layout (the layout belongs to the
# thread of the program, so the dialogs it opens follow). If it cannot be switched a warning is printed once: then the results of tests that type are
# not to be trusted (switch to English in the taskbar and run again).
Add-Type -Namespace Ime -Name K -MemberDefinition '[DllImport("user32.dll")] public static extern IntPtr LoadKeyboardLayout(string pwszKLID, uint Flags); [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr hWnd, uint Msg, IntPtr wParam, IntPtr lParam); [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid); [DllImport("user32.dll")] public static extern IntPtr GetKeyboardLayout(uint tid);' -ErrorAction SilentlyContinue
$script:imeWarned = $false
function Use-EnglishInput($hwnd) {
    try {
        $hkl = [Ime.K]::LoadKeyboardLayout("00000409", 1)
        $tp = 0; $tid = [Ime.K]::GetWindowThreadProcessId([IntPtr]$hwnd, [ref]$tp)
        $now = [Ime.K]::GetKeyboardLayout($tid).ToInt64() -band 0xFFFF
        if ($now -eq 0x409) { return }
        [Ime.K]::SendMessage([IntPtr]$hwnd, 0x0050, [IntPtr]::Zero, $hkl) | Out-Null   # WM_INPUTLANGCHANGEREQUEST
        Start-Sleep -Milliseconds 400
        $now = [Ime.K]::GetKeyboardLayout($tid).ToInt64() -band 0xFFFF
        if ($now -ne 0x409 -and -not $script:imeWarned) { $script:imeWarned = $true; Write-Host ("WARNING: the keyboard of the program is 0x{0:X}, not English (0x409): typed keys may be eaten by the input method" -f $now) -ForegroundColor Yellow }
    } catch { }
}
function Get-Win($proc) {
    $end = (Get-Date).AddSeconds(15)
    do {
        # the first top-level element of the process that is a real window (not a transient popup or tooltip)
        $all = $AE::RootElement.FindAll($TS::Children, (New-Object Windows.Automation.PropertyCondition($AE::ProcessIdProperty, $proc.Id)))
        foreach ($w in $all) { try { if ($w.GetCurrentPropertyValue($AE::IsWindowPatternAvailableProperty)) { Use-EnglishInput $w.Current.NativeWindowHandle; Start-Sleep -Milliseconds 150; return $w } } catch { } }
        Start-Sleep -Milliseconds 200
    }while ((Get-Date) -lt $end)
    throw "Window not found ($(if ($proc.HasExited) { "the process ended with exit code $($proc.ExitCode)" } else { "the process is still running" }))"
}
function Ensure-NativeW {
    Add-Type -Namespace Native -Name W -MemberDefinition '[DllImport("user32.dll")] public static extern bool SetProcessDPIAware(); [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r); [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint f); [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L,T,R,B; }' -ErrorAction SilentlyContinue
    [Native.W]::SetProcessDPIAware() | Out-Null
}
function Grab-Handle([IntPtr]$h) {
    Ensure-NativeW
    $r = New-Object Native.W+RECT; [Native.W]::GetWindowRect($h, [ref]$r) | Out-Null
    $w = [Math]::Max(1, $r.R - $r.L); $ht = [Math]::Max(1, $r.B - $r.T)
    $bmp = New-Object System.Drawing.Bitmap $w, $ht; $g = [System.Drawing.Graphics]::FromImage($bmp); $dc = $g.GetHdc()
    [Native.W]::PrintWindow($h, $dc, 2) | Out-Null; $g.ReleaseHdc($dc); $g.Dispose()
    return $bmp
}
function Grab-Window($win) { return (Grab-Handle ([IntPtr]$win.Current.NativeWindowHandle)) }
function Grab-Pixel($win, [double]$fracX, [double]$fracY, [int]$offX = 0, [int]$offY = 0) {
    $bmp = Grab-Window $win
    try {
        $x = [Math]::Min($bmp.Width - 1, [Math]::Max(0, [int]($bmp.Width * $fracX) + $offX))
        $y = [Math]::Min($bmp.Height - 1, [Math]::Max(0, [int]($bmp.Height * $fracY) + $offY))
        return $bmp.GetPixel($x, $y)
    } finally { $bmp.Dispose() }
}
function Shot($proc, $name) {
    $proc.Refresh(); $bmp = Grab-Handle $proc.MainWindowHandle
    $bmp.Save((Join-Path $shots "$name.png")); $bmp.Dispose()
}
function Start-App($archive) {
    Stop-AndWait (Get-Tested LycanZip); Start-Sleep -Milliseconds 500
    if ($archive) { Start-Process $exe -ArgumentList "`"$archive`"" -PassThru } else { Start-Process $exe -PassThru }
}
function Type-Into($el, $text) {
    # Prefer setting the text directly with the ValuePattern of UIA: SendKeys goes through the input method, and when the IME of the user is in Chinese mode "b.b" turns into phonetic symbols (this caused a wrong verdict once)
    $vp = $null
    if ($el.TryGetCurrentPattern([Windows.Automation.ValuePattern]::Pattern, [ref]$vp) -and -not $vp.Current.IsReadOnly -and -not $el.Current.IsPassword) {
        try { $vp.SetValue($text); Start-Sleep -Milliseconds 300; return } catch { }
    }
    $el.SetFocus(); Start-Sleep -Milliseconds 500   # SendKeys loses characters when the focus is not ready yet (this caused sporadic failures)
    $escaped = $text -replace '([+^%~(){}\[\]])', '{$1}'
    [SafeInput]::SendWait($escaped)
    Start-Sleep -Milliseconds 200
}
function All-Elements($win) {
    # While animation / layout is updating, walking the whole UIA tree sometimes throws ElementNotAvailable; retry a few times
    for ($i = 0; $i -lt 6; $i++) {
        try { return $win.FindAll($TS::Descendants, [Windows.Automation.Condition]::TrueCondition) } catch { Start-Sleep -Milliseconds 250 }
    }
    return @()
}
function Wait-Task($win, $pattern, [int]$sec = 15) {
    $end = (Get-Date).AddSeconds($sec)
    do {
        $hit = (All-Elements $win) | Where-Object { $_.Current.Name -match $pattern } | Select-Object -First 1
        if ($hit) { return $hit.Current.Name }; Start-Sleep -Milliseconds 200
    } while ((Get-Date) -lt $end)
    return $null
}
