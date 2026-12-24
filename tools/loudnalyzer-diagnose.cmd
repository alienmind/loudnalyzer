@echo off
rem Loudnalyzer diagnostics for Windows 7 and later. Double click it, or drop a Loudnalyzer.vst3 on it.
rem It changes nothing and sends nothing. It writes one text file to the desktop: read it, then send it.
setlocal
set "LN_SELF=%~f0"
set "LN_EXTRA=%~1"
set "LN_MODE=main"
set "LN_PS=%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe"
if exist "%SystemRoot%\Sysnative\WindowsPowerShell\v1.0\powershell.exe" set "LN_PS=%SystemRoot%\Sysnative\WindowsPowerShell\v1.0\powershell.exe"
echo Loudnalyzer diagnostics. This takes about a minute...
"%LN_PS%" -NoProfile -ExecutionPolicy Bypass -Command "$t=[IO.File]::ReadAllText($env:LN_SELF); Invoke-Expression $t.Substring($t.IndexOf('#PS'+'-BEGIN'))"
echo.
pause
exit /b
#PS-BEGIN
# Written for PowerShell 2.0 and .NET 2.0, which is what Windows 7 comes with.
$ErrorActionPreference = 'Continue'

$code = @'
using System;
using System.Collections.Generic;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;

public class LnImport { public string Dll; public string Name; public int Ordinal; }

public class LnPe
{
    public string Error = "";
    public int Machine;
    public string Subsystem = "?";
    public string Juce = "none";
    public List<LnImport> Imports = new List<LnImport>();
    byte[] b;
    int sections, count;

    public string Bits { get { return Machine == 0x8664 ? "64 bit" : Machine == 0x14c ? "32 bit" : Machine == 0xaa64 ? "ARM64" : "unknown"; } }

    int U16(int o) { return BitConverter.ToUInt16(b, o); }
    int I32(int o) { return BitConverter.ToInt32(b, o); }

    int Offset(int rva)
    {
        for (int i = 0; i < count; ++i)
        {
            int s = sections + i * 40, size = Math.Max(I32(s + 8), I32(s + 16)), at = I32(s + 12);
            if (rva >= at && rva < at + size) return rva - at + I32(s + 20);
        }
        throw new Exception("bad address in the file");
    }

    string Text(int o)
    {
        int e = o;
        while (b[e] != 0) ++e;
        return Encoding.ASCII.GetString(b, o, e - o);
    }

    // Other plugins only need the header: deep = false.
    public static LnPe Read(string path, bool deep)
    {
        LnPe p = new LnPe();
        try
        {
            using (FileStream f = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite))
            {
                p.b = new byte[deep ? (int) f.Length : (int) Math.Min(f.Length, 4096)];
                int got = 0, n;
                while (got < p.b.Length && (n = f.Read(p.b, got, p.b.Length - got)) > 0) got += n;
            }
            if (p.b.Length < 64 || p.b[0] != 'M' || p.b[1] != 'Z') throw new Exception("not a Windows program file");
            int pe = p.I32(60), opt = pe + 24;
            p.Machine = p.U16(pe + 4);
            p.count = p.U16(pe + 6);
            p.sections = opt + p.U16(pe + 20);
            p.Subsystem = p.U16(opt + 48) + "." + p.U16(opt + 50);
            if (! deep) return p;

            Match m = Regex.Match(Encoding.ASCII.GetString(p.b), "JUCE v[0-9]+\\.[0-9]+\\.[0-9]+");
            if (m.Success) p.Juce = m.Value;

            bool wide = p.U16(opt) == 0x20b;
            int table = p.I32(opt + (wide ? 120 : 104));
            if (table == 0) return p;
            for (int d = p.Offset(table); p.I32(d + 12) != 0; d += 20)
            {
                string dll = p.Text(p.Offset(p.I32(d + 12)));
                int names = p.I32(d) != 0 ? p.I32(d) : p.I32(d + 16);
                for (int t = p.Offset(names); ; t += wide ? 8 : 4)
                {
                    long v = wide ? BitConverter.ToInt64(p.b, t) : (long) p.I32(t);
                    if (v == 0) break;
                    LnImport im = new LnImport();
                    im.Dll = dll;
                    if (v < 0) { im.Ordinal = (int) (v & 0xffff); im.Name = "#" + im.Ordinal; }
                    else im.Name = p.Text(p.Offset((int) v) + 2);
                    p.Imports.Add(im);
                }
            }
        }
        catch (Exception e) { p.Error = e.Message; }
        return p;
    }
}

public static class Ln
{
    [DllImport("kernel32", CharSet = CharSet.Unicode, SetLastError = true)] static extern IntPtr LoadLibraryExW(string n, IntPtr z, uint f);
    [DllImport("kernel32", CharSet = CharSet.Ansi, SetLastError = true)] static extern IntPtr GetProcAddress(IntPtr h, string n);
    [DllImport("kernel32", EntryPoint = "GetProcAddress", SetLastError = true)] static extern IntPtr GetProcAddressByOrdinal(IntPtr h, IntPtr n);
    [DllImport("kernel32")] static extern uint SetErrorMode(uint m);
    [DllImport("kernel32", CharSet = CharSet.Unicode, SetLastError = true)] static extern IntPtr CreateFileW(string n, uint a, uint s, IntPtr p, uint c, uint f, IntPtr t);
    [DllImport("kernel32")] static extern bool CloseHandle(IntPtr h);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] [return: MarshalAs(UnmanagedType.I1)] delegate bool InitDll();
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate IntPtr GetFactory();
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int CountClasses(IntPtr self);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] delegate int GetClassInfo(IntPtr self, int index, IntPtr info);

    public static string Hash(string path)
    {
        try
        {
            using (FileStream f = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite))
                return BitConverter.ToString(new SHA256Managed().ComputeHash(f)).Replace("-", "").ToLower();
        }
        catch (Exception e) { return "unreadable: " + e.Message; }
    }

    // Windows marks files that came from the internet with this hidden stream.
    public static bool Blocked(string path)
    {
        IntPtr h = CreateFileW(path + ":Zone.Identifier", 0x80000000, 7, IntPtr.Zero, 3, 0, IntPtr.Zero);
        if (h == new IntPtr(-1)) return false;
        CloseHandle(h);
        return true;
    }

    static string Win32(int e) { return e + " (" + new System.ComponentModel.Win32Exception(e).Message.Trim() + ")"; }

    // Runs in its own process. Every line is written at once, so a crash still shows how far it got.
    public static void Probe(string file, string log)
    {
        using (StreamWriter w = new StreamWriter(log, false, Encoding.UTF8))
        {
            w.AutoFlush = true;
            SetErrorMode(0x8007);
            LnPe pe = LnPe.Read(file, true);
            Dictionary<string, IntPtr> dlls = new Dictionary<string, IntPtr>();
            int missing = 0;
            foreach (LnImport im in pe.Imports)
            {
                if (! dlls.ContainsKey(im.Dll))
                {
                    dlls[im.Dll] = LoadLibraryExW(im.Dll, IntPtr.Zero, 0);
                    if (dlls[im.Dll] == IntPtr.Zero) { ++missing; w.WriteLine("MISSING DLL " + im.Dll); }
                }
                IntPtr h = dlls[im.Dll];
                if (h == IntPtr.Zero) continue;
                IntPtr p = im.Ordinal != 0 ? GetProcAddressByOrdinal(h, new IntPtr(im.Ordinal)) : GetProcAddress(h, im.Name);
                // Version 6 of this one is chosen by the manifest inside the plugin, which does not apply here.
                if (p == IntPtr.Zero && im.Dll.ToLower() != "comctl32.dll") { ++missing; w.WriteLine("MISSING FUNCTION " + im.Dll + " " + im.Name); }
            }
            w.WriteLine("Windows functions needed: " + pe.Imports.Count + ", missing: " + missing);

            IntPtr lib = LoadLibraryExW(file, IntPtr.Zero, 8);
            if (lib == IntPtr.Zero) { w.WriteLine("LOAD FAILED, error " + Win32(Marshal.GetLastWin32Error())); return; }
            w.WriteLine("Loaded");
            IntPtr init = GetProcAddress(lib, "InitDll"), get = GetProcAddress(lib, "GetPluginFactory");
            if (init != IntPtr.Zero)
                w.WriteLine("InitDll: " + ((InitDll) Marshal.GetDelegateForFunctionPointer(init, typeof(InitDll)))());
            if (get == IntPtr.Zero) { w.WriteLine("NO GetPluginFactory: not a VST3"); return; }
            IntPtr factory = ((GetFactory) Marshal.GetDelegateForFunctionPointer(get, typeof(GetFactory)))();
            if (factory == IntPtr.Zero) { w.WriteLine("NO FACTORY"); return; }
            IntPtr table = Marshal.ReadIntPtr(factory);
            CountClasses many = (CountClasses) Marshal.GetDelegateForFunctionPointer(Marshal.ReadIntPtr(table, 4 * IntPtr.Size), typeof(CountClasses));
            GetClassInfo info = (GetClassInfo) Marshal.GetDelegateForFunctionPointer(Marshal.ReadIntPtr(table, 5 * IntPtr.Size), typeof(GetClassInfo));
            int n = many(factory);
            IntPtr mem = Marshal.AllocHGlobal(512);
            for (int i = 0; i < n; ++i)
                if (info(factory, i, mem) == 0)
                    w.WriteLine("Class: " + Marshal.PtrToStringAnsi(new IntPtr(mem.ToInt64() + 52)) + " [" + Marshal.PtrToStringAnsi(new IntPtr(mem.ToInt64() + 20)) + "]");
            w.WriteLine("PROBE OK, " + n + " classes");
        }
    }
}
'@
Add-Type -TypeDefinition $code

if ($env:LN_MODE -eq 'probe') { [Ln]::Probe($env:LN_FILE, $env:LN_LOG); exit 0 }

$script:out = New-Object System.Collections.ArrayList
$script:findings = New-Object System.Collections.ArrayList
function Add-Line([string] $s) { [void] $script:out.Add($s) }
function Add-Title([string] $s) { Add-Line ''; Add-Line "== $s ==" }
function Add-Finding([string] $s) { if (-not $script:findings.Contains($s)) { [void] $script:findings.Add($s) } }
# A folder that cannot be read must not stop the report.
function Get-Items([string] $path) { if ($path -and (Test-Path -LiteralPath $path)) { @(Get-ChildItem -LiteralPath $path -Force -ErrorAction SilentlyContinue) } else { @() } }

$is64 = [IntPtr]::Size -eq 8
$pf = $env:ProgramFiles
$pf86 = ${env:ProgramFiles(x86)}

Add-Title 'Windows'
$cv = Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion'
$v = [Environment]::OSVersion.Version
Add-Line "$($cv.ProductName) $($cv.CSDVersion), $v, $(if ($is64) { '64 bit' } else { '32 bit' })"
Add-Line "PowerShell $($PSVersionTable.PSVersion), .NET $([Environment]::Version)"
Add-Line "Processor: $((Get-ItemProperty 'HKLM:\HARDWARE\DESCRIPTION\System\CentralProcessor\0').ProcessorNameString)"
$old = $v.Major -lt 10
if ($v.Major -eq 6 -and $v.Minor -eq 1) {
    if ($v.Build -lt 7601) { Add-Finding 'Windows 7 without Service Pack 1.' }
    $wanted = 'KB2533623', 'KB2670838', 'KB3033929', 'KB3063858', 'KB4474419', 'KB4490628'
    $have = @(Get-WmiObject Win32_QuickFixEngineering | ForEach-Object { $_.HotFixID })
    foreach ($kb in $wanted) { Add-Line "$kb $(if ($have -contains $kb) { 'installed' } else { 'not listed' })" }
}

Add-Title 'FL Studio'
$flBits = @()
foreach ($root in @($pf, $pf86)) {
    if (-not $root) { continue }
    foreach ($dir in (Get-Items (Join-Path $root 'Image-Line'))) {
        if (-not $dir.PSIsContainer) { continue }
        foreach ($name in 'FL64.exe', 'FL.exe') {
            $exe = Join-Path $dir.FullName $name
            if (Test-Path -LiteralPath $exe) {
                $pe = [LnPe]::Read($exe, $false)
                $flBits += $pe.Bits
                Add-Line "$exe, version $((Get-Item -LiteralPath $exe).VersionInfo.FileVersion), $($pe.Bits)"
            }
        }
    }
}
if ($flBits.Count -eq 0) { Add-Line 'Not found in the usual folders' }
foreach ($key in 'HKCU:\Software\Image-Line\Shared\Paths', 'HKLM:\SOFTWARE\Image-Line\Shared\Paths', 'HKLM:\SOFTWARE\Wow6432Node\Image-Line\Shared\Paths') {
    if (Test-Path $key) { (Get-ItemProperty $key).PSObject.Properties | Where-Object { $_.Name -notlike 'PS*' } | ForEach-Object { Add-Line "$($_.Name) = $($_.Value)" } }
}

# What FL Studio has written down after its own scan.
$known = @()
$db = Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'Image-Line\FL Studio\Presets\Plugin database\Installed'
if (Test-Path -LiteralPath $db) {
    $known = @(Get-ChildItem -LiteralPath $db -Recurse -Force -ErrorAction SilentlyContinue | Where-Object { -not $_.PSIsContainer })
    Add-Line "Plugin database: $db, $($known.Count) files"
    $mine = @($known | Where-Object { $_.Name -like '*Loudnalyzer*' })
    foreach ($f in $mine) {
        Add-Line "  $($f.FullName) $($f.LastWriteTime)"
        if ($f.Extension -eq '.nfo') { Get-Content -LiteralPath $f.FullName | Select-Object -First 40 | ForEach-Object { Add-Line "    $_" } }
    }
    if ($mine.Count -eq 0) { Add-Line '  No entry for Loudnalyzer' } else { Add-Finding 'FL Studio has an entry for Loudnalyzer in its database: look under Installed in the plugin list.' }
} else { Add-Line "Plugin database not found at $db" }

# Every VST3 in the folders of the standard. Loudnalyzer is searched in more places.
$standard = @("$pf\Common Files\VST3")
if ($pf86) { $standard += "$pf86\Common Files\VST3" }
$standard += "$env:LOCALAPPDATA\Programs\Common\VST3"
$all = @()
$mineItems = @()
function Find-Vst3([string] $folder, [int] $depth) {
    foreach ($i in (Get-Items $folder)) {
        if ($i.Name -like '*.vst3') { $i } elseif ($i.PSIsContainer -and $depth -gt 0) { Find-Vst3 $i.FullName ($depth - 1) }
    }
}
foreach ($s in $standard) { $all += @(Find-Vst3 $s 3 | Where-Object { $_ }) }
$mineItems += @($all | Where-Object { $_.Name -like '*Loudnalyzer*' })
$elsewhere = @("$pf\Steinberg", "$pf\VstPlugins", "$pf\Common Files\Steinberg", "$pf\Image-Line", "$env:USERPROFILE\Downloads", [Environment]::GetFolderPath('Desktop'))
if ($pf86) { $elsewhere += "$pf86\Steinberg", "$pf86\VstPlugins", "$pf86\Image-Line" }
if ($env:LN_EXTRA) {
    if ($env:LN_EXTRA -like '*.vst3') { $mineItems += Get-Item -LiteralPath $env:LN_EXTRA } else { $elsewhere += $env:LN_EXTRA }
}
foreach ($e in $elsewhere) { $mineItems += @(Find-Vst3 $e 3 | Where-Object { $_ -and $_.Name -like '*Loudnalyzer*' }) }

# The program file of a VST3: a bundle folder has one per platform, an old style VST3 is the file itself.
function Get-Binaries($item) {
    if (-not $item.PSIsContainer) { return $item.FullName }
    foreach ($arch in (Get-Items (Join-Path $item.FullName 'Contents'))) {
        if ($arch.PSIsContainer -and $arch.Name -like '*-win') { foreach ($f in (Get-Items $arch.FullName)) { if ($f.Name -like '*.vst3') { $f.FullName } } }
    }
}

Add-Title 'Loudnalyzer'
$installed = $false
$seen = @()
foreach ($item in $mineItems) {
    if ($seen -contains $item.FullName) { continue }
    $seen += $item.FullName
    $inStandard = $false
    foreach ($s in $standard) { if ($item.FullName.ToLower().StartsWith($s.ToLower() + '\')) { $inStandard = $true } }
    Add-Line ''
    Add-Line "$($item.FullName) $(if ($item.PSIsContainer) { '(bundle folder)' } else { '(file)' })$(if (-not $inStandard) { ', NOT in a VST3 folder' })"
    if ($item.PSIsContainer) {
        Get-ChildItem -LiteralPath $item.FullName -Recurse -Force -ErrorAction SilentlyContinue | Where-Object { -not $_.PSIsContainer } |
            ForEach-Object { Add-Line "  $($_.FullName.Substring($item.FullName.Length)) $($_.Length) bytes" }
    }
    $binaries = @(Get-Binaries $item | Where-Object { $_ })
    if ($binaries.Count -eq 0) { Add-Line '  No program file inside'; Add-Finding "$($item.FullName) has no program file where a VST3 needs it: copy the whole Loudnalyzer.vst3 folder from the zip." }
    foreach ($bin in $binaries) {
        $pe = [LnPe]::Read($bin, $true)
        Add-Line "  $($pe.Bits), $($pe.Juce), needs Windows $($pe.Subsystem) by its header $($pe.Error)"
        Add-Line "  SHA-256 $([Ln]::Hash($bin))"
        if ([Ln]::Blocked($bin)) { Add-Line '  Marked as coming from the internet' }
        if ($pe.Error) { Add-Finding "$bin is damaged or unreadable: $($pe.Error)"; continue }
        if ($inStandard) {
            $installed = $true
            if ($old -and $pe.Juce -like 'JUCE v8*') { Add-Finding "$bin is the version for Windows 10. This Windows needs the zip with windows7 in its name." }
            if ($flBits.Count -gt 0 -and $flBits -notcontains $pe.Bits) { Add-Finding "$bin is $($pe.Bits), but the FL Studio found here is $($flBits -join ' and ')." }
            if ($pf86 -and $pe.Bits -eq '64 bit' -and $bin.ToLower().StartsWith($pf86.ToLower() + '\')) { Add-Finding "$bin is 64 bit, but sits in the 32 bit folder." }
            if ($pf86 -and $pe.Bits -eq '32 bit' -and $bin.ToLower().StartsWith("$pf\Common Files".ToLower() + '\')) { Add-Finding "$bin is 32 bit, but sits in the 64 bit folder." }
        }

        # The real test: load it, in a process of its own and of the same kind.
        $ps = "$env:SystemRoot\System32\WindowsPowerShell\v1.0\powershell.exe"
        if ($is64 -and $pe.Bits -eq '32 bit') { $ps = "$env:SystemRoot\SysWOW64\WindowsPowerShell\v1.0\powershell.exe" }
        if ((-not $is64 -and $pe.Bits -eq '64 bit') -or -not (Test-Path $ps)) { Add-Line '  Cannot be loaded on this Windows'; continue }
        $log = [IO.Path]::GetTempFileName()
        $si = New-Object Diagnostics.ProcessStartInfo
        $si.FileName = $ps
        $si.Arguments = "-NoProfile -ExecutionPolicy Bypass -Command `"`$t=[IO.File]::ReadAllText(`$env:LN_SELF); Invoke-Expression `$t.Substring(`$t.IndexOf('#PS'+'-BEGIN'))`""
        $si.UseShellExecute = $false
        $si.CreateNoWindow = $true
        $si.EnvironmentVariables['LN_MODE'] = 'probe'
        $si.EnvironmentVariables['LN_FILE'] = $bin
        $si.EnvironmentVariables['LN_LOG'] = $log
        $p = [Diagnostics.Process]::Start($si)
        $done = $p.WaitForExit(60000)
        if (-not $done) { $p.Kill(); $p.WaitForExit() }
        $lines = @(Get-Content -LiteralPath $log -Encoding UTF8)
        Remove-Item -LiteralPath $log
        $lines | ForEach-Object { Add-Line "    $_" }
        Add-Line "    $(if ($done) { "Exit code $('0x{0:X8}' -f $p.ExitCode)" } else { 'Stopped after 60 s' })"
        $good = @($lines | Where-Object { $_ -like 'PROBE OK*' }).Count -gt 0
        if ($good) { if ($inStandard) { Add-Finding "$bin loads fine outside the DAW." } }
        else { Add-Finding "$bin does NOT load here: $(@($lines | Where-Object { $_ -cmatch '^(MISSING|LOAD FAILED|NO )' } | Select-Object -First 3) -join '; ')" }
    }
}
if (-not $installed) { Add-Finding 'No usable Loudnalyzer.vst3 in the VST3 folders of Windows.' }

Add-Title 'Other VST3 plugins, for comparison'
Add-Line 'In FL = FL Studio has a file with that name in its plugin database'
foreach ($item in ($all | Where-Object { $_.Name -notlike '*Loudnalyzer*' } | Select-Object -First 80)) {
    if (-not $item) { continue }
    $name = [IO.Path]::GetFileNameWithoutExtension($item.Name)
    $inFl = @($known | Where-Object { [IO.Path]::GetFileNameWithoutExtension($_.Name) -eq $name }).Count -gt 0
    $kinds = @(Get-Binaries $item | Where-Object { $_ } | ForEach-Object { $q = [LnPe]::Read($_, $false); "$($q.Bits) $($q.Subsystem)" })
    Add-Line "$($item.FullName) | $(if ($item.PSIsContainer) { 'bundle' } else { 'file' }) | $($kinds -join ', ') | In FL: $(if ($inFl) { 'yes' } else { 'no' })"
}
$others = @($all | Where-Object { $_.Name -notlike '*Loudnalyzer*' })
Add-Line "$($others.Count) found, $(@($others | Where-Object { $_.PSIsContainer }).Count) of them bundles"

Add-Title 'Crashes that name FL Studio or Loudnalyzer'
$events = @(Get-EventLog -LogName Application -EntryType Error -Newest 1000 -ErrorAction SilentlyContinue |
    Where-Object { 'Application Error', 'Application Hang', 'SideBySide' -contains $_.Source -and $_.Message -match 'FL64|\bFL\.exe|Loudnalyzer|ilbridge' } | Select-Object -First 5)
if ($events.Count -eq 0) { Add-Line 'None' }
foreach ($e in $events) { Add-Line "$($e.TimeGenerated) $($e.Source): $(($e.Message -replace '\s+', ' '))" }

$report = @("Loudnalyzer diagnostics 1, $(Get-Date -Format 'yyyy-MM-dd HH:mm')", '', '== Findings ==') + @($script:findings | ForEach-Object { "- $_" }) + @($script:out)
$text = $report -join "`r`n"
# No user or computer name in the report.
$text = [Regex]::Replace($text, [Regex]::Escape($env:USERPROFILE), '%USERPROFILE%', 'IgnoreCase')
foreach ($n in $env:USERNAME, $env:COMPUTERNAME) { if ($n -and $n.Length -gt 2) { $text = [Regex]::Replace($text, '(?<!\w)' + [Regex]::Escape($n) + '(?!\w)', '(removed)', 'IgnoreCase') } }
$target = Join-Path ([Environment]::GetFolderPath('Desktop')) 'Loudnalyzer-report.txt'
if ($env:LN_OUT) { $target = $env:LN_OUT }
[IO.File]::WriteAllText($target, $text, (New-Object Text.UTF8Encoding $true))
Write-Host ''
$script:findings | ForEach-Object { Write-Host "- $_" }
Write-Host ''
Write-Host "Report: $target"
Write-Host 'Read it, then send it. Nothing was sent or changed.'
if (-not $env:LN_OUT) { Start-Process notepad.exe "`"$target`"" }
