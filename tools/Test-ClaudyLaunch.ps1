<#
.SYNOPSIS
    Starts the portable app, runs a command in it, saves a picture of its window, and closes it.
.DESCRIPTION
    Only the process started here is captured or stopped. Finishes in well under a minute.
#>
[CmdletBinding()]
Param(
    [string]$AppDir,      # default: bin\Claudy
    [string]$Screenshot,  # default: bin\logs\launch.png
    # Passed to WindowsTerminal.exe. {0} is replaced with the path of the marker file.
    [string]$Arguments = 'new-tab cmd.exe /k "echo Claudy smoke test & echo ok>""{0}"""',
    [int]$TimeoutSeconds = 20,
    [int]$SettleSeconds = 2,
    # Leave the window open and print its process id.
    [switch]$KeepOpen
)
$ErrorActionPreference = 'Stop'
# Not parameter defaults: Windows PowerShell 5.1 evaluates those before setting $PSScriptRoot.
$root = Split-Path -Parent $PSScriptRoot
If (-not $AppDir) { $AppDir = Join-Path $root 'bin\Claudy' }
$AppDir = (Resolve-Path -LiteralPath $AppDir).ProviderPath
If (-not $Screenshot) { $Screenshot = Join-Path $root 'bin\logs\launch.png' }

Add-Type -AssemblyName System.Drawing
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class ClaudyWin {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint flags);
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
}
'@
[ClaudyWin]::SetProcessDPIAware() | Out-Null

$installed = Join-Path $env:LOCALAPPDATA 'Packages\Microsoft.WindowsTerminal_8wekyb3d8bbwe\LocalState\settings.json'
Function Get-InstalledHash { If (Test-Path $installed) { (Get-FileHash $installed).Hash } Else { 'absent' } }
$hashBefore = Get-InstalledHash

$marker = Join-Path ([IO.Path]::GetTempPath()) "claudy-smoke-$PID.txt"
$failures = @()
$app = Start-Process -FilePath (Join-Path $AppDir 'WindowsTerminal.exe') -ArgumentList ($Arguments -f $marker) -PassThru
Try {
    $deadline = (Get-Date).AddSeconds($TimeoutSeconds)
    Do {
        Start-Sleep -Milliseconds 200
        $app.Refresh()
        $ready = -not $app.HasExited -and $app.MainWindowHandle -ne 0 -and ((Test-Path $marker) -or $Arguments -notmatch '\{0\}')
    } Until ($ready -or $app.HasExited -or (Get-Date) -gt $deadline)

    If ($app.HasExited) { $failures += "the app exited with code $($app.ExitCode)" }
    ElseIf ($app.MainWindowHandle -eq 0) { $failures += 'no window appeared' }
    ElseIf (-not $ready) { $failures += 'the shell in the tab never ran its command' }

    If (-not $app.HasExited -and $app.MainWindowHandle -ne 0) {
        Start-Sleep -Seconds $SettleSeconds
        $r = New-Object ClaudyWin+RECT
        [ClaudyWin]::GetWindowRect($app.MainWindowHandle, [ref]$r) | Out-Null
        $bmp = New-Object Drawing.Bitmap ($r.R - $r.L), ($r.B - $r.T)
        $g = [Drawing.Graphics]::FromImage($bmp)
        $dc = $g.GetHdc()
        [ClaudyWin]::PrintWindow($app.MainWindowHandle, $dc, 2) | Out-Null  # PW_RENDERFULLCONTENT
        $g.ReleaseHdc($dc); $g.Dispose()
        New-Item -ItemType Directory -Force -Path (Split-Path -Parent $Screenshot) | Out-Null
        $bmp.Save($Screenshot); $bmp.Dispose()

        $hosts = @(Get-CimInstance Win32_Process -Filter "ParentProcessId=$($app.Id)" | Where-Object Name -EQ 'OpenConsole.exe')
        If (-not $hosts) { $failures += 'OpenConsole.exe is not hosting the shell (fell back to Windows conhost?)' }
        ElseIf ($hosts[0].ExecutablePath -notlike "$AppDir*") { $failures += "OpenConsole.exe came from $($hosts[0].ExecutablePath)" }
    }
    If (-not (Test-Path (Join-Path $AppDir 'settings\settings.json'))) { $failures += 'settings.json was not created beside the app' }
    If ((Get-InstalledHash) -ne $hashBefore) { $failures += "the installed Terminal's settings changed" }
} Finally {
    If ($KeepOpen) { "Left open: process $($app.Id)" }
    ElseIf (-not $app.HasExited) { Stop-Process -Id $app.Id }
    Remove-Item $marker -ErrorAction SilentlyContinue
}

If ($failures) { $failures | ForEach-Object { "FAIL: $_" }; Exit 1 }
"PASS: window opened, shell ran under the bundled OpenConsole, settings are portable. Picture: $Screenshot"
