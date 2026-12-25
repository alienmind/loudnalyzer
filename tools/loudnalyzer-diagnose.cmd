@echo off
rem Loudnalyzer diagnostics for Windows 7 and later. Double click it, or drop a Loudnalyzer.vst3 or .dll on it.
rem It changes nothing and sends nothing. It writes one text file to the desktop: read it, then send it.
setlocal
set "LN_SELF=%~f0"
set "LN_EXTRA=%~1"
set "LN_FILE="
set "LN_PS=%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe"
if exist "%SystemRoot%\Sysnative\WindowsPowerShell\v1.0\powershell.exe" set "LN_PS=%SystemRoot%\Sysnative\WindowsPowerShell\v1.0\powershell.exe"
echo Loudnalyzer diagnostics. This takes about a minute...
"%LN_PS%" -NoProfile -ExecutionPolicy Bypass -Command "$t=[IO.File]::ReadAllText($env:LN_SELF); Invoke-Expression $t.Substring($t.IndexOf('#PS'+'-BEGIN'))"
pause
exit /b
#PS-BEGIN
# Written for PowerShell 2.0 and .NET 2.0, which is what Windows 7 comes with.
Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.RegularExpressions;

public class Ln
{
    [DllImport("kernel32", CharSet = CharSet.Unicode, SetLastError = true)] static extern IntPtr LoadLibraryExW(string n, IntPtr z, uint f);
    [DllImport("kernel32", CharSet = CharSet.Ansi)] static extern IntPtr GetProcAddress(IntPtr h, string n);
    [DllImport("kernel32")] static extern uint SetErrorMode(uint m);

    byte[] b;
    int sections, count;
    public string Bits = "unknown", Juce = "no JUCE";

    int U16(int o) { return BitConverter.ToUInt16(b, o); }
    int I32(int o) { return BitConverter.ToInt32(b, o); }
    string Text(int o) { int e = o; while (b[e] != 0) ++e; return Encoding.ASCII.GetString(b, o, e - o); }

    int Offset(int rva)
    {
        for (int s = sections; s < sections + count * 40; s += 40)
            if (rva >= I32(s + 12) && rva < I32(s + 12) + Math.Max(I32(s + 8), I32(s + 16))) return rva - I32(s + 12) + I32(s + 20);
        throw new Exception("damaged file");
    }

    public Ln(string path)
    {
        using (FileStream f = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite))
        {
            b = new byte[f.Length];
            for (int got = 0, n; got < b.Length && (n = f.Read(b, got, b.Length - got)) > 0;) got += n;
        }
        int pe = I32(60);
        Bits = U16(pe + 4) == 0x8664 ? "64 bit" : U16(pe + 4) == 0x14c ? "32 bit" : "unknown";
        count = U16(pe + 6);
        sections = pe + 24 + U16(pe + 20);
        Match m = Regex.Match(Encoding.ASCII.GetString(b), "JUCE v[0-9.]+");
        if (m.Success) Juce = m.Value;
    }

    // Runs in its own process. Every line is written at once, so a crash still shows how far it got.
    public static void Probe(string file, string log)
    {
        using (StreamWriter w = new StreamWriter(log))
        {
            w.AutoFlush = true;
            SetErrorMode(0x8007);
            Ln p = new Ln(file);
            bool wide = p.Bits == "64 bit";
            for (int d = p.Offset(p.I32(p.I32(60) + 24 + (wide ? 120 : 104))); p.I32(d + 12) != 0; d += 20)
            {
                string dll = p.Text(p.Offset(p.I32(d + 12)));
                IntPtr h = LoadLibraryExW(dll, IntPtr.Zero, 0);
                if (h == IntPtr.Zero) { w.WriteLine("MISSING DLL " + dll); continue; }
                for (int t = p.Offset(p.I32(d) != 0 ? p.I32(d) : p.I32(d + 16)); p.I32(t) != 0; t += wide ? 8 : 4)
                {
                    // Skips functions imported by number, and comctl32: the manifest of the plugin picks another version of it.
                    if (p.I32(t + (wide ? 4 : 0)) < 0 || dll.ToLower() == "comctl32.dll") continue;
                    string name = p.Text(p.Offset(p.I32(t)) + 2);
                    if (GetProcAddress(h, name) == IntPtr.Zero) w.WriteLine("MISSING FUNCTION " + dll + " " + name);
                }
            }
            IntPtr lib = LoadLibraryExW(file, IntPtr.Zero, 8);
            int error = Marshal.GetLastWin32Error();
            if (lib == IntPtr.Zero) w.WriteLine("LOAD FAILED " + error + " " + new Win32Exception(error).Message);
            else if (GetProcAddress(lib, "VSTPluginMain") != IntPtr.Zero) w.WriteLine("LOADS, a VST2");
            else w.WriteLine(GetProcAddress(lib, "GetPluginFactory") != IntPtr.Zero ? "LOADS, a VST3" : "LOADS, but is no plugin");
        }
    }
}
'@
if ($env:LN_FILE) { [Ln]::Probe($env:LN_FILE, $env:LN_LOG); exit }

$script:out = @("Loudnalyzer diagnostics 2, $(Get-Date -Format 'yyyy-MM-dd HH:mm')")
function Add-Line([string] $s) { $script:out += $s; Write-Host $s }
# A folder that cannot be read must not stop the report.
function Get-Items([string] $path) { if ($path -and (Test-Path -LiteralPath $path)) { Get-ChildItem -LiteralPath $path -Force -ErrorAction SilentlyContinue } }

$is64 = [IntPtr]::Size -eq 8
$windows = Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion'
$old = [Environment]::OSVersion.Version.Major -lt 10
$programs = @($env:ProgramFiles, ${env:ProgramFiles(x86)}) | Where-Object { $_ }
Add-Line "$($windows.ProductName) $($windows.CSDVersion), $([Environment]::OSVersion.Version), $(if ($is64) { '64 bit' } else { '32 bit' })"

Add-Line "`r`n== FL Studio =="
# PowerShell 2 runs a foreach over nothing once, so the @.
foreach ($exe in @($programs | ForEach-Object { Get-Items "$_\Image-Line" } | ForEach-Object { "$($_.FullName)\FL64.exe", "$($_.FullName)\FL.exe" })) {
    if (Test-Path -LiteralPath $exe) { Add-Line "$exe, version $((Get-Item -LiteralPath $exe).VersionInfo.FileVersion)" }
}
$database = "$([Environment]::GetFolderPath('MyDocuments'))\Image-Line\FL Studio\Presets\Plugin database\Installed"
if (Test-Path -LiteralPath $database) {
    $known = @(Get-ChildItem -LiteralPath $database -Recurse -ErrorAction SilentlyContinue | Where-Object { $_.Name -like '*Loudnalyzer*' })
    Add-Line "Entries for Loudnalyzer in its plugin list: $($known.Count)"
    $known | ForEach-Object { Add-Line "  $($_.FullName)" }
} else { Add-Line 'No plugin list in the usual folder' }

# VST2 has no fixed folder: these are the usual ones, and the ones Windows has written down.
$folders = @("$env:LOCALAPPDATA\Programs\Common\VST3")
foreach ($p in $programs) { $folders += "$p\Common Files\VST3", "$p\VstPlugins", "$p\Steinberg", "$p\Common Files\VST2", "$p\Common Files\Steinberg", "$p\Image-Line" }
foreach ($key in 'HKLM:\SOFTWARE\VST', 'HKLM:\SOFTWARE\Wow6432Node\VST', 'HKCU:\Software\VST') { if (Test-Path $key) { $folders += (Get-ItemProperty $key).VSTPluginsPath } }
$folders += "$env:USERPROFILE\Downloads", [Environment]::GetFolderPath('Desktop'), $env:LN_EXTRA
# The program file sits up to 3 folders deep in a VST3.
function Find-Plugin([string] $folder, [int] $depth) {
    foreach ($i in (Get-Items $folder)) {
        if ($i.PSIsContainer) { if ($depth -gt 0) { Find-Plugin $i.FullName ($depth - 1) } }
        elseif ($i.Name -like '*Loudnalyzer*.vst3' -or $i.Name -like '*Loudnalyzer*.dll') { $i.FullName }
    }
}
Add-Line "`r`n== Loudnalyzer =="
$files = @($folders | ForEach-Object { Find-Plugin $_ 5 } | Select-Object -Unique)
if ($files.Count -eq 0) { Add-Line 'NOT FOUND in any usual plugin folder, the desktop or Downloads' }
foreach ($file in $files) {
    Add-Line $file
    try { $plugin = New-Object Ln $file } catch { Add-Line '  DAMAGED or unreadable'; continue }
    Add-Line "  $($plugin.Bits), $($plugin.Juce)"
    if ($old -and $plugin.Juce -like 'JUCE v8*') { Add-Line '  WRONG VERSION: this Windows needs the ZIP with windows7 in its name' }
    if (-not $is64 -and $plugin.Bits -eq '64 bit') { Add-Line '  WRONG VERSION: this Windows is 32 bit'; continue }
    # The real test: load it, in a process of its own and of the same kind.
    $env:LN_FILE = $file
    $env:LN_LOG = [IO.Path]::GetTempFileName()
    $ps = "$env:SystemRoot\$(if ($is64 -and $plugin.Bits -eq '32 bit') { 'SysWOW64' } else { 'System32' })\WindowsPowerShell\v1.0\powershell.exe"
    $run = Start-Process $ps "-NoProfile -ExecutionPolicy Bypass -Command `"`$t=[IO.File]::ReadAllText(`$env:LN_SELF); Invoke-Expression `$t.Substring(`$t.IndexOf('#PS'+'-BEGIN'))`"" -WindowStyle Hidden -PassThru
    if (-not $run.WaitForExit(60000)) { $run.Kill(); $run.WaitForExit(); Add-Line '  STOPPED after 60 s' }
    $lines = @(Get-Content -LiteralPath $env:LN_LOG)
    $lines | ForEach-Object { Add-Line "  $_" }
    if (-not ($lines -like 'LOADS*') -and -not ($lines -like 'LOAD FAILED*')) { Add-Line '  DAMAGED, or crashed while loading' }
    Remove-Item -LiteralPath $env:LN_LOG
}

Add-Line "`r`n== Crashes that name FL Studio or Loudnalyzer =="
Get-EventLog -LogName Application -EntryType Error -Newest 1000 -ErrorAction SilentlyContinue |
    Where-Object { $_.Message -match 'FL64|\bFL\.exe|Loudnalyzer|ilbridge' } | Select-Object -First 5 |
    ForEach-Object { Add-Line "$($_.TimeGenerated) $($_.Source): $($_.Message -replace '\s+', ' ')" }

# No user or computer name in the report.
$text = $script:out -join "`r`n"
$text = [Regex]::Replace($text, [Regex]::Escape($env:USERPROFILE), '%USERPROFILE%', 'IgnoreCase')
foreach ($n in $env:USERNAME, $env:COMPUTERNAME) { if ($n.Length -gt 2) { $text = [Regex]::Replace($text, '(?<!\w)' + [Regex]::Escape($n) + '(?!\w)', '(removed)', 'IgnoreCase') } }
$target = "$([Environment]::GetFolderPath('Desktop'))\Loudnalyzer-report.txt"
if ($env:LN_OUT) { $target = $env:LN_OUT }
[IO.File]::WriteAllText($target, $text)
Write-Host "`r`nReport: $target`r`nRead it, then send it. Nothing was sent or changed."
if (-not $env:LN_OUT) { Start-Process notepad.exe "`"$target`"" }
