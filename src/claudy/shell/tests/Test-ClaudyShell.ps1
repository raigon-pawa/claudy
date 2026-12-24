<#
.SYNOPSIS
    Runs the Claudy shell files for real in cmd.exe, Windows PowerShell and PowerShell 7.
.DESCRIPTION
    Works on a temporary copy and types into real, hidden consoles (ConPTY), because doskey
    macros and prompts only exist in an interactive session. "claude" is a stub that records
    its arguments. Your settings, profile and command history are not touched.
    Exits with 1 when a test fails.
.PARAMETER WorkRoot
    Folder for the temporary copy. It is deleted at the end unless -Keep is given.
.PARAMETER Pwsh
    Path of pwsh.exe. Found on PATH or in the vcpkg downloads when left out.
#>
[CmdletBinding()]
param(
    [string]$WorkRoot = (Join-Path ([IO.Path]::GetTempPath()) "claudy-shell-test-$PID"),
    [string]$Pwsh,
    [switch]$Keep
)

$ErrorActionPreference = 'Stop'
$clock = [Diagnostics.Stopwatch]::StartNew()
$script:failed = 0
$script:passed = 0
$e = [string][char]27
$lambda = [string][char]0x3BB
$eAcute = [string][char]0xE9
$sys = "$env:SystemRoot\System32"

function Check([string]$Name, [bool]$Ok, $Actual) {
    if ($Ok) { $script:passed++; Write-Host "  ok    $Name" }
    else {
        $script:failed++
        Write-Host "  FAIL  $Name" -ForegroundColor Red
        if ($PSBoundParameters.ContainsKey('Actual')) { Write-Host ("        got: " + (($Actual | Out-String).Trim() -replace $e, '<ESC>')) }
    }
}
function Same([string]$Name, $Actual, $Expected) { Check $Name ("$Actual" -ceq "$Expected") $Actual }
function Read-Out([string]$Name, $Encoding = [Text.Encoding]::UTF8) {
    $file = Join-Path $out $Name
    if ([IO.File]::Exists($file)) { [IO.File]::ReadAllText($file, $Encoding).Trim() } else { '<missing>' }
}

Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using Microsoft.Win32.SafeHandles;

public static class ClaudyPty
{
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    struct STARTUPINFOEX
    {
        public int cb; public IntPtr r1, desktop, title; public int x, y, xs, ys, xc, yc, fill, flags;
        public short show, r2; public IntPtr r3, stdin, stdout, stderr; public IntPtr attributes;
    }
    [StructLayout(LayoutKind.Sequential)]
    struct PROCESS_INFORMATION { public IntPtr process, thread; public int pid, tid; }

    [DllImport("kernel32.dll", SetLastError = true)] static extern bool CreatePipe(out SafeFileHandle r, out SafeFileHandle w, IntPtr sa, int size);
    [DllImport("kernel32.dll")] static extern int CreatePseudoConsole(int size, SafeFileHandle input, SafeFileHandle output, int flags, out IntPtr pc);
    [DllImport("kernel32.dll")] static extern void ClosePseudoConsole(IntPtr pc);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool InitializeProcThreadAttributeList(IntPtr list, int count, int flags, ref IntPtr size);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool UpdateProcThreadAttribute(IntPtr list, int flags, IntPtr attribute, IntPtr value, IntPtr size, IntPtr p, IntPtr r);
    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)] static extern bool CreateProcessW(string app, StringBuilder cmd, IntPtr pa, IntPtr ta, bool inherit, int flags, IntPtr env, string cwd, ref STARTUPINFOEX si, out PROCESS_INFORMATION pi);
    [DllImport("kernel32.dll")] static extern int WaitForSingleObject(IntPtr h, int ms);
    [DllImport("kernel32.dll")] static extern bool TerminateProcess(IntPtr h, int code);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr h);

    // Types one line at every new prompt. "wait" is the text that ends a prompt.
    public static string Run(string commandLine, string cwd, string wait, string[] lines, int timeoutMs)
    {
        SafeFileHandle inRead, inWrite, outRead, outWrite;
        if (!CreatePipe(out inRead, out inWrite, IntPtr.Zero, 0) || !CreatePipe(out outRead, out outWrite, IntPtr.Zero, 0)) throw new Win32Exception();
        IntPtr pc;
        int hr = CreatePseudoConsole((50 << 16) | 250, inRead, outWrite, 0, out pc);
        if (hr != 0) throw new Win32Exception(hr);
        inRead.Dispose(); outWrite.Dispose();

        IntPtr size = IntPtr.Zero;
        InitializeProcThreadAttributeList(IntPtr.Zero, 1, 0, ref size);
        var si = new STARTUPINFOEX();
        si.cb = Marshal.SizeOf(typeof(STARTUPINFOEX));
        si.flags = 0x100; // STARTF_USESTDHANDLES with no handles, so a redirected test run is not inherited.
        si.attributes = Marshal.AllocHGlobal(size);
        if (!InitializeProcThreadAttributeList(si.attributes, 1, 0, ref size) ||
            !UpdateProcThreadAttribute(si.attributes, 0, (IntPtr)0x20016, pc, (IntPtr)IntPtr.Size, IntPtr.Zero, IntPtr.Zero)) throw new Win32Exception();
        PROCESS_INFORMATION pi;
        if (!CreateProcessW(null, new StringBuilder(commandLine), IntPtr.Zero, IntPtr.Zero, false, 0x80000, IntPtr.Zero, cwd, ref si, out pi)) throw new Win32Exception();

        var text = new StringBuilder();
        var reader = new Thread(() =>
        {
            using (var stream = new StreamReader(new FileStream(outRead, FileAccess.Read, 1), new UTF8Encoding(false)))
            {
                var buffer = new char[4096]; int n;
                try { while ((n = stream.Read(buffer, 0, buffer.Length)) > 0) lock (text) text.Append(buffer, 0, n); } catch (IOException) { }
            }
        });
        reader.IsBackground = true; reader.Start();

        var clock = Stopwatch.StartNew();
        bool timedOut = false;
        using (var input = new FileStream(inWrite, FileAccess.Write, 1))
        {
            int from = 0;
            foreach (var line in lines)
            {
                int at;
                for (;;)
                {
                    lock (text) at = text.ToString().IndexOf(wait, from, StringComparison.Ordinal);
                    if (at >= 0) break;
                    if (clock.ElapsedMilliseconds > timeoutMs || WaitForSingleObject(pi.process, 0) == 0) { timedOut = true; break; }
                    Thread.Sleep(10);
                }
                if (timedOut) break;
                from = at + wait.Length;
                var bytes = Encoding.UTF8.GetBytes(line + "\r");
                input.Write(bytes, 0, bytes.Length); input.Flush();
            }
            if (WaitForSingleObject(pi.process, timedOut ? 0 : 10000) != 0) { timedOut = true; TerminateProcess(pi.process, 1); }
            ClosePseudoConsole(pc);
        }
        reader.Join(3000);
        CloseHandle(pi.process); CloseHandle(pi.thread);
        lock (text) return (timedOut ? "<TIMEOUT>" : "") + text.ToString();
    }
}
'@

# ---- Layout -------------------------------------------------------------------------------
if (-not $Pwsh) {
    $found = Get-Command pwsh.exe -CommandType Application -ErrorAction Ignore | Select-Object -First 1
    if ($found) { $Pwsh = $found.Source } else {
        $Pwsh = Get-ChildItem "$env:LOCALAPPDATA\vcpkg\downloads\tools\powershell-core-*\pwsh.exe" -ErrorAction Ignore | Select-Object -Last 1 -ExpandProperty FullName
    }
}
$gitExe = Get-Command git.exe -CommandType Application -ErrorAction Ignore | Select-Object -First 1 -ExpandProperty Source
$gitRoot = $gitExe
while ($gitRoot -and -not (Test-Path -LiteralPath "$gitRoot\usr\bin\ls.exe")) { $gitRoot = Split-Path -Parent $gitRoot }
if (-not $gitRoot) { Write-Host 'Git for Windows was not found, so the Git tests are skipped.' -ForegroundColor Yellow }

if (Test-Path -LiteralPath $WorkRoot) { throw "$WorkRoot already exists. Choose another -WorkRoot." }
$app = Join-Path $WorkRoot "It's Claudy & [co] (1)!"
$out = Join-Path $WorkRoot 'out dir'
$stub = Join-Path $WorkRoot 'stub bin'
$local = Join-Path $WorkRoot 'local app data'
foreach ($folder in $app, $out, $stub, $local) { $null = [IO.Directory]::CreateDirectory($folder) }
Copy-Item -LiteralPath (Split-Path -Parent $PSScriptRoot) -Destination "$app\shell" -Recurse
$null = New-Item -ItemType File -Path $WorkRoot -Name 'marker'
[IO.File]::WriteAllText("$app\.portable", '')
[IO.File]::WriteAllText("$stub\claude.cmd", "@echo off`r`n>> `"%CLAUDY_TEST_OUT%\claude.txt`" echo [%*]`r`n")
$config = "$app\settings\shell"
$oem = [Text.Encoding]::GetEncoding(28591) # Only used to look at raw bytes.

$savedEnv = @{}
foreach ($name in 'PATH', 'PROMPT', 'LOCALAPPDATA', 'CLAUDY_GIT', 'CLAUDY_CONFIG', 'CLAUDY_SHELL', 'CLAUDY_TEST_OUT', 'GIT_CONFIG_GLOBAL', 'PSModulePath') {
    $savedEnv[$name] = [Environment]::GetEnvironmentVariable($name)
}
$cleanPath = "$sys;$env:SystemRoot;$sys\WindowsPowerShell\v1.0;$stub"
$cmdLine = "`"$sys\cmd.exe`" /d /s /k `"`"$app\shell\claudy-init.cmd`"`""

try {
    $env:CLAUDY_TEST_OUT = $out
    $env:LOCALAPPDATA = $local
    $env:PATH = $cleanPath
    if ($gitRoot) { $env:PATH += ";$gitRoot\cmd" }
    foreach ($name in 'PROMPT', 'CLAUDY_GIT', 'CLAUDY_CONFIG', 'CLAUDY_SHELL', 'PSModulePath') { [Environment]::SetEnvironmentVariable($name, $null) }
    $env:GIT_CONFIG_GLOBAL = 'NUL'

    $plain = "$WorkRoot\plain folder"; $repo = "$WorkRoot\my repo"; $tree = "$WorkRoot\side tree"; $evil = "$WorkRoot\evil"; $link = "$WorkRoot\link"
    foreach ($folder in "$plain", "$repo\sub\deep", "$evil\.git", $link) { $null = [IO.Directory]::CreateDirectory($folder) }
    [IO.File]::WriteAllText("$evil\.git\HEAD", "ref: refs/heads/a$e]0;pwned$([char]7)b`n")
    [IO.File]::WriteAllText("$link\.git", "gitdir: //claudy-test.invalid/share/repo`n")
    # The same with an NT path. This one would work, because it leads to a repository on this PC's own share.
    $null = [IO.Directory]::CreateDirectory("$WorkRoot\nt link")
    $shareRepo = "\??\UNC\127.0.0.1\$($repo.Substring(0, 1))`$$($repo.Substring(2))"
    [IO.File]::WriteAllText("$WorkRoot\nt link\.git", "gitdir: $shareRepo\.git`n")
    $null = [IO.Directory]::CreateDirectory("$repo\sub\module")
    [IO.File]::WriteAllText("$repo\sub\module\.git", "gitdir: ../../../evil/.git`n")
    if ($gitRoot) {
        $ErrorActionPreference = 'Continue'
        & $gitExe -C $repo init -q -b main 2>$null
        & $gitExe -C $repo -c user.name=t -c user.email=t@example.invalid commit -q --allow-empty -m one 2>$null
        & $gitExe -C $repo worktree add -q -b "feature/$lambda-x" $tree 2>$null
        $ErrorActionPreference = 'Stop'
    }

    # ---- cmd ------------------------------------------------------------------------------
    Write-Host 'cmd: first run, prompt and aliases'
    $screen = [ClaudyPty]::Run($cmdLine, $plain, '133;B', @(
            "chcp > `"$out\cp.txt`""
            "set > `"$out\env.txt`""
            "where find sort > `"$out\where.txt`" & where ls git alias >> `"$out\where.txt`""
            'cc plain "two words & more" x'
            'ccc'
            'ccr abc'
            "alias `"zt=(echo one & echo two | find `"tw`") > `"$out\zt.txt`"`""
            'zt'
            "alias `"zs=echo wow! ^^ 5% %a %~fa <`$1> & rem | < >`""
            "alias zq=`"$stub\claude.cmd`" quoted `$*"
            'zq 1 2'
            'alias zr=first'
            "alias ZR = echo second `$1^> `"$out\zr.txt`""
            'zr hi'
            "alias `"za=echo caf$eAcute> `"$out\za.txt`"`""
            'za'
            "copy `"%CLAUDY_CONFIG%\aliases.txt`" `"$out\before.txt`""
            "alias zl=echo $lambda 2> `"$out\zl.txt`""
            "alias `"bad name=x`" 2> `"$out\bad.txt`""
            "alias zempty= 2>> `"$out\bad.txt`""
            "alias nothere 2>> `"$out\bad.txt`""
            "fc /b `"%CLAUDY_CONFIG%\aliases.txt`" `"$out\before.txt`" > nul && echo same > `"$out\same.txt`""
            'alias /d zt'
            'alias zt'
            "echo %errorlevel% > `"$out\gone.txt`""
            "zt 2> `"$out\ztgone.txt`""
            "echo zx=echo reloaded^> `"$out\zx.txt`">> `"%CLAUDY_CONFIG%\aliases.txt`""
            'alias /reload'
            'zx'
            "alias > `"$out\list.txt`""
            "alias zr > `"$out\one.txt`""
            "chcp > `"$out\cp2.txt`""
            "dir /b `"%CLAUDY_CONFIG%`" > `"$out\dir.txt`""
            "cd /d `"$repo`""
            'exit 0'
        ), 25000)
    $vars = Read-Out 'env.txt' $oem
    Check 'the session finished' (-not $screen.StartsWith('<TIMEOUT>')) $screen
    Check 'lambda on its own line' ($screen -match "$lambda") $screen
    Check 'the folder is reported (OSC 9;9)' ($screen.Contains("$e]9;9;`"$plain`"$e\"))
    Check 'and again after cd' ($screen.Contains("$e]9;9;`"$repo`"$e\"))
    Check 'prompt marks A, B and D' ($screen.Contains("$e]133;A") -and $screen.Contains("$e]133;D"))
    Same 'the code page is put back after start-up and alias' (Read-Out 'cp2.txt' $oem) (Read-Out 'cp.txt' $oem)
    Check 'portable config folder' ($vars.Contains("CLAUDY_CONFIG=$config")) $vars
    Check 'no helper variables are left behind' ($vars -notmatch '(?m)^_claudy') $vars
    $where = (Read-Out 'where.txt' $oem) -split '\r?\n'
    Check "Windows' find comes first" ("$sys\find.exe" -eq ($where | Where-Object { $_ -match '\\find\.exe$' } | Select-Object -First 1)) $where
    Check "Windows' sort comes first" ("$sys\sort.exe" -eq ($where | Where-Object { $_ -match '\\sort\.exe$' } | Select-Object -First 1)) $where
    if ($gitRoot) { Check "Git's ls is available" ($where -contains "$gitRoot\usr\bin\ls.exe") $where }
    $claude = (Read-Out 'claude.txt' $oem) -split '\r?\n'
    Same 'cc passes arguments' $claude[0] '[plain "two words & more" x]'
    Same 'ccc continues' $claude[1].Trim() '[--continue]'
    Same 'ccr resumes' $claude[2] '[--resume abc]'
    Same 'alias with quotes round the program' $claude[3] '[quoted 1 2]'
    Same 'alias with & | > and quotes' (Read-Out 'zt.txt' $oem) "one `r`ntwo"
    $before = (Read-Out 'before.txt' $oem) -split '\r?\n'
    Check 'special characters are saved as typed' ($before -ccontains 'zs=echo wow! ^^ 5% %a %~fa <$1> & rem | < >') $before
    Same 'adding again replaces, whatever the case' (@($before -match '^zr=').Count) 1
    Same 'and the new one runs' (Read-Out 'zr.txt' $oem) 'second hi'
    Check 'accented letters survive' ((Read-Out 'za.txt' $oem).Length -eq 4) (Read-Out 'za.txt' $oem)
    Check 'letters the code page lacks are refused' ((Read-Out 'zl.txt' $oem) -match 'not saved') (Read-Out 'zl.txt' $oem)
    Check 'bad name, empty command and unknown name are refused' (((Read-Out 'bad.txt' $oem) -split '\r?\n').Count -eq 3) (Read-Out 'bad.txt' $oem)
    Same 'refused changes leave the file alone' (Read-Out 'same.txt' $oem) 'same'
    Same 'a deleted alias is gone from the file' (Read-Out 'gone.txt' $oem) '1'
    Check 'and from the session' ((Read-Out 'ztgone.txt' $oem) -match 'zt') (Read-Out 'ztgone.txt' $oem)
    Same 'reload picks up edits' (Read-Out 'zx.txt' $oem) 'reloaded'
    $list = Read-Out 'list.txt' $oem
    Check 'list shows aliases but not notes' ($list -match '(?m)^cc=claude \$\*' -and $list -match '(?m)^zx=' -and $list -notmatch '(?m)^;') $list
    Check 'one alias can be shown' ((Read-Out 'one.txt' $oem) -match '^ZR=echo second') (Read-Out 'one.txt' $oem)
    Same 'no temporary files stay behind' (Read-Out 'dir.txt' $oem) 'aliases.txt'

    Write-Host 'cmd: repeat run, user scripts and a prompt of your own'
    $null = [IO.Directory]::CreateDirectory("$config\profile.d")
    $null = [IO.Directory]::CreateDirectory("$config\bin")
    [IO.File]::WriteAllText("$config\profile.d\10-a.cmd", "@set `"ZORDER=a`"`r`n")
    [IO.File]::WriteAllText("$config\profile.d\20-b.cmd", "@set `"ZORDER=%ZORDER%b`"`r`n")
    [IO.File]::WriteAllText("$config\user_profile.cmd", "@set `"ZORDER=%ZORDER%c`"`r`n")
    $savedPath = $env:PATH
    $env:PATH = "$savedPath;`"C:\quoted & odd`";;"
    $env:PROMPT = 'mine$S&"x"$G$S'
    $screen = [ClaudyPty]::Run($cmdLine, $plain, 'mine &"x"> ', @(
            'call "%CLAUDY_SHELL%\claudy-init.cmd"'
            "set > `"$out\env2.txt`""
            'zq again'
            'exit 0'
        ), 15000)
    $env:PATH = $savedPath
    $vars = Read-Out 'env2.txt' $oem
    Check 'a custom prompt is kept' ($vars.Contains('PROMPT=mine$S&"x"$G$S') -and -not $screen.Contains('133;')) $vars
    Check 'user scripts run in order' ($vars.Contains('ZORDER=abc')) $vars
    $entries = @([regex]::Match($vars, '(?im)^path=(.*?)\r?$').Groups[1].Value -split ';')
    foreach ($entry in @("$app\shell", "$config\bin") + @(if ($gitRoot) { "$gitRoot\usr\bin" })) {
        Same "once on PATH: $(Split-Path -Leaf $entry)" (@($entries -eq $entry).Count) 1
    }
    Same 'saved aliases are there in a new session' (((Read-Out 'claude.txt' $oem) -split '\r?\n')[-1]) '[quoted again]'

    Write-Host 'cmd: not portable, no Git'
    Remove-Item -LiteralPath "$app\.portable"
    $env:CLAUDY_GIT = 'off'
    $env:PATH = $cleanPath
    $env:PROMPT = '$P$G'
    $screen = [ClaudyPty]::Run($cmdLine, $plain, '133;B', @("set > `"$out\env3.txt`"", 'cc nogit', 'exit 0'), 15000)
    $vars = Read-Out 'env3.txt' $oem
    Check 'config is under LocalAppData' ($vars.Contains("CLAUDY_CONFIG=$local\Claudy\shell") -and (Test-Path -LiteralPath "$local\Claudy\shell\aliases.txt")) $vars
    Check 'no Unix tools' ($vars -notmatch 'usr\\bin') $vars
    Check 'the default prompt is replaced' ($screen -match $lambda) $screen
    Same 'aliases work' (((Read-Out 'claude.txt' $oem) -split '\r?\n')[-1]) '[nogit]'
    Remove-Item Env:\PROMPT

    Write-Host 'cmd: settings folder that cannot be written, and a very long PATH'
    $env:LOCALAPPDATA = "$WorkRoot\marker"
    $screen = [ClaudyPty]::Run($cmdLine, $plain, '133;B', @("alias qq=x 2> `"$out\readonly.txt`"", 'cc fallback', 'exit 0'), 15000)
    Check 'alias says it cannot write' ((Read-Out 'readonly.txt' $oem) -match 'cannot write') (Read-Out 'readonly.txt' $oem)
    Same 'the default aliases still work' (((Read-Out 'claude.txt' $oem) -split '\r?\n')[-1]) '[fallback]'
    $env:LOCALAPPDATA = $local
    $env:PATH = "$cleanPath;" + ('C:\some\folder number x;' * 325)
    $screen = [ClaudyPty]::Run($cmdLine, $plain, '133;B', @('cc longpath', 'exit 0'), 15000)
    Check 'a very long PATH is left alone' ($screen -match 'PATH is too long' -and $screen -notmatch '_claudy') $screen
    Same 'and aliases still work' (((Read-Out 'claude.txt' $oem) -split '\r?\n')[-1]) '[longpath]'

    # ---- PowerShell -----------------------------------------------------------------------
    $driver = "$WorkRoot\driver.ps1"
    [IO.File]::WriteAllText($driver, @'
param($App, $Out, $Root, [switch]$Custom, [switch]$Strict)
if ($Strict) { Set-StrictMode -Version Latest; $ErrorActionPreference = 'Stop' }
if ($Custom) { function global:prompt { 'mine> ' }; function global:gs { 'my gs' } }
. "$App\shell\claudy-init.ps1"
$once = $env:Path
. "$App\shell\claudy-init.ps1"
$result = @{ Twice = ($once -ceq $env:Path); Config = $env:CLAUDY_CONFIG; Path = $env:Path; Prompts = @{}; Gs = [string](Get-Command gs).ScriptBlock }
$result.Leftovers = @(Get-Variable Claudy* | Where-Object Name -NE ClaudyLastHistoryId).Count
foreach ($name in 'plain folder', 'my repo\sub\deep', 'side tree', 'evil', 'link', 'nt link', 'my repo\sub\module') {
    Set-Location -LiteralPath "$Root\$name"
    $watch = [Diagnostics.Stopwatch]::StartNew()
    $result.Prompts[$name] = [string](prompt)
    $result["ms $name"] = $watch.ElapsedMilliseconds
}
[IO.File]::WriteAllText("$Root\my repo\.git\HEAD", '0123456789abcdef0123456789abcdef01234567')
Set-Location -LiteralPath "$Root\my repo"; $result.Prompts['detached'] = [string](prompt)
[IO.File]::WriteAllText("$Root\my repo\.git\HEAD", "ref: refs/heads/main`n")
Set-Location HKCU:\Software; $result.Prompts['registry'] = [string](prompt)
[IO.File]::WriteAllText($Out, (ConvertTo-Json $result))
'@)
    $null = [IO.Directory]::CreateDirectory("$repo\.git")
    $shells = @(@{ Name = 'Windows PowerShell'; Exe = "$sys\WindowsPowerShell\v1.0\powershell.exe" })
    if ($Pwsh) { $shells += @{ Name = 'PowerShell 7'; Exe = $Pwsh } } else { Write-Host 'pwsh.exe was not found, so PowerShell 7 is skipped.' -ForegroundColor Yellow }

    foreach ($shell in $shells) {
        $exe = $shell.Exe
        Write-Host "$($shell.Name): scripted"
        [IO.File]::WriteAllText("$app\.portable", '')
        Remove-Item -LiteralPath $config -Recurse -Force
        [Environment]::SetEnvironmentVariable('CLAUDY_GIT', $null)
        $env:PATH = $cleanPath
        if ($gitRoot) { $env:PATH += ";$gitRoot\cmd" }

        $log = & $exe -NoLogo -NoProfile -ExecutionPolicy Bypass -File $driver -App $app -Out "$out\ps.json" -Root $WorkRoot -Strict
        $r = Read-Out 'ps.json' | ConvertFrom-Json
        Check 'no output or warnings at start-up' (-not $log) $log
        Same 'portable config folder' $r.Config $config
        Same 'no helper variables are left behind' $r.Leftovers 0
        Check 'the aliases file is created' (Test-Path -LiteralPath "$config\aliases.ps1")
        Check 'a second run does not grow PATH' $r.Twice $r.Path
        if ($gitRoot) { Check "Git's tools are last on PATH" ($r.Path.EndsWith("$gitRoot\mingw64\bin;$gitRoot\usr\bin") -or $r.Path.EndsWith("\bin;$gitRoot\usr\bin")) $r.Path }
        $p = $r.Prompts
        Same 'exact prompt outside a repository' $p.'plain folder' "$e]133;D$e\$e]133;A$e\$e]9;9;`"$plain`"$e\$e[1;32m$plain$e[0m$e[0m`n$e[90m$lambda$e[0m $e]133;B$e\"
        if ($gitRoot) {
            Check 'branch from a subfolder' $p.'my repo\sub\deep'.Contains("$e[36mmain$e[0m`n") $p.'my repo\sub\deep'
            Check 'branch of a worktree, not ASCII' $p.'side tree'.Contains("$e[36mfeature/$lambda-x$e[0m`n") $p.'side tree'
        }
        Check 'detached HEAD shows the commit' $p.detached.Contains("$e[36m0123456$e[0m") $p.detached
        Check 'control characters in HEAD are dropped' ($p.evil.Contains('a]0;pwnedb') -and -not $p.evil.Contains("$e]0;")) $p.evil
        Check 'a link to a network share is ignored' (-not $p.link.Contains('[36m') -and $r.'ms link' -lt 500) $p.link
        Check 'nor is an NT path to one' (-not $p.'nt link'.Contains('[36m')) $p.'nt link'
        Check 'a relative link is followed' $p.'my repo\sub\module'.Contains('a]0;pwnedb') $p.'my repo\sub\module'
        Check 'no folder report in the registry' ($p.registry.Contains('HKCU:\Software') -and -not $p.registry.Contains(']9;9')) $p.registry

        $log = & $exe -NoLogo -NoProfile -ExecutionPolicy Bypass -File $driver -App $app -Out "$out\ps2.json" -Root $WorkRoot -Custom
        $r = Read-Out 'ps2.json' | ConvertFrom-Json
        Same 'a custom prompt is kept' $r.Prompts.evil 'mine> '
        Check 'functions from your profile win' ($r.Gs -match 'my gs') $r.Gs

        Write-Host "$($shell.Name): interactive"
        # Stops PSReadLine writing to the real command history, and shows profile.d works.
        $null = [IO.Directory]::CreateDirectory("$config\profile.d")
        [IO.File]::WriteAllText("$config\profile.d\10-test.ps1", "Set-PSReadLineOption -HistorySaveStyle SaveNothing`r`n`$fromProfileD = 'yes'`r`n")
        [IO.File]::WriteAllText("$config\profile.d\20-broken.ps1", "throw 'broken on purpose'`r`n")
        foreach ($name in 'local', 'marked') {
            Remove-Item "$out\$name.txt" -ErrorAction Ignore
            [IO.File]::WriteAllText("$WorkRoot\$name.ps1", "'ran' > '$out\$name.txt'`r`n")
        }
        Set-Content -LiteralPath "$WorkRoot\marked.ps1" -Stream Zone.Identifier -Value "[ZoneTransfer]`r`nZoneId=3"
        Remove-Item "$out\claude.txt" -ErrorAction Ignore
        $screen = [ClaudyPty]::Run("`"$exe`" -NoLogo -NoProfile -NoExit -ExecutionPolicy Bypass -File `"$app\shell\claudy-init.ps1`"", $repo, "$lambda", @(
                "`$fromProfileD > '$out\profiled.txt'"
                'cmd /c exit 7'
                "`"`$? `$LASTEXITCODE`" > '$out\status.txt'"
                'Get-Item nowhere -ErrorAction SilentlyContinue'
                "`"`$? `$LASTEXITCODE`" > '$out\status2.txt'"
                "`"`$? `$LASTEXITCODE`" > '$out\status3.txt'"
                "cc -p 'two words' --flag"
                "'piped' | ccc"
                'ccr abc'
                '..'
                "(Get-Location).Path > '$out\up.txt'"
                "(Get-Command find.exe, sort.exe -CommandType Application | ForEach-Object Source) > '$out\where.txt'"
                "& '$WorkRoot\local.ps1'"
                "& '$WorkRoot\marked.ps1'"
                'exit'
            ), 20000)
        Check 'the session finished' (-not $screen.StartsWith('<TIMEOUT>')) $screen
        $read = { param($n) [IO.File]::ReadAllText("$out\$n").Trim() }
        Same 'profile.d scripts run and stay in scope' (& $read 'profiled.txt') 'yes'
        Check 'a broken script only warns' ($screen -match 'broken on purpose') $screen
        Same '$? and $LASTEXITCODE after a failed program' (& $read 'status.txt') 'False 7'
        Same '$? and $LASTEXITCODE after a failed cmdlet' (& $read 'status2.txt') 'False 7'
        Same '$? after a success' (& $read 'status3.txt') 'True 7'
        Check 'the exit code is reported (OSC 133;D)' ($screen.Contains("$e]133;D;7$e\") -and $screen.Contains("$e]133;D;0$e\")) $screen
        Check 'the folder is reported' ($screen.Contains("$e]9;9;`"$repo`"$e\") -and $screen.Contains("$e]9;9;`"$WorkRoot`"$e\")) $screen
        $claude = (Read-Out 'claude.txt' $oem) -split '\r?\n'
        Same 'cc passes arguments' $claude[0] '[-p "two words" --flag]'
        Same 'ccc continues, also in a pipeline' $claude[1].Trim() '[--continue]'
        Same 'ccr resumes' $claude[2] '[--resume abc]'
        Same '.. goes up' (& $read 'up.txt') $WorkRoot
        Check 'your own scripts run' (Test-Path -LiteralPath "$out\local.txt") $screen
        Check 'a downloaded, unsigned script is still blocked' (-not (Test-Path -LiteralPath "$out\marked.txt")) $screen
        Check "Windows' find comes first" (((& $read 'where.txt') -split '\r?\n')[0] -eq "$sys\find.exe") (& $read 'where.txt')
    }
} finally {
    foreach ($name in $savedEnv.Keys) { [Environment]::SetEnvironmentVariable($name, $savedEnv[$name]) }
    if ($Keep) { Write-Host "Kept $WorkRoot" }
    elseif (Test-Path -LiteralPath "$WorkRoot\marker") { Remove-Item -LiteralPath $WorkRoot -Recurse -Force -ErrorAction Continue }
}

Write-Host ("{0} passed, {1} failed in {2:n0} s" -f $script:passed, $script:failed, $clock.Elapsed.TotalSeconds)
if ($script:failed) { exit 1 }
