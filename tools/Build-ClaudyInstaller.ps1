#Requires -Version 7
<#
.SYNOPSIS
    Makes bin\Claudy-Setup-x64.exe from the app that Package-Claudy.ps1 has put together.
.DESCRIPTION
    Uses Inno Setup. A fixed version of it is downloaded once, checked, and unpacked into the
    packages folder. It isn't installed on this computer.
#>
[CmdletBinding()]
Param(
    [ValidateSet('x64', 'ARM64')]
    [string]$Platform = 'x64'
)

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$root = Split-Path -Parent $PSScriptRoot

# This copy was never started, so it can't contain anyone's settings.
$app = Join-Path $root 'obj\claudy-package\Claudy'
$exe = Join-Path $app 'Claudy.exe'
If (-not (Test-Path $exe)) { Throw 'Run tools\Build-Claudy.ps1 first.' }
If (Test-Path (Join-Path $app 'settings')) { Throw "$app contains settings. Run tools\Package-Claudy.ps1 again." }
$machine = @{ 0x8664 = 'x64'; 0xAA64 = 'ARM64' }
$bytes = [IO.File]::ReadAllBytes($exe)
$built = $machine[[int][BitConverter]::ToUInt16($bytes, [BitConverter]::ToInt32($bytes, 0x3C) + 4)]
If ($built -ne $Platform) { Throw "The packaged app is for $built, not $Platform." }

# "0.2.0 (Windows Terminal 1.25.3551.0)"
$version = (Get-Item $exe).VersionInfo.ProductVersion -replace ' .*'
If ($version -notmatch '^\d+\.\d+\.\d+$') { Throw "Claudy.exe has an unexpected version: $version" }

$innoVersion = '7.1.1'
$innoHash = '8A5A6711C3766A6E5FB74F280BA0E3551E719CE94538D901FDBD1F8F9920B3F0'
$inno = Join-Path $root "packages\innosetup-$innoVersion"
$iscc = Join-Path $inno 'ISCC.exe'
If (-not (Test-Path $iscc)) {
    $download = Join-Path ([IO.Path]::GetTempPath()) "innosetup-$innoVersion-$PID.exe"
    Try {
        Invoke-WebRequest "https://github.com/jrsoftware/issrc/releases/download/is-$($innoVersion -replace '\.', '_')/innosetup-$innoVersion-x64.exe" -OutFile $download
        If ((Get-FileHash $download).Hash -ne $innoHash) { Throw 'The Inno Setup download does not have the expected hash.' }
        $setup = Start-Process $download -ArgumentList '/PORTABLE=1', '/CURRENTUSER', '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', "/DIR=`"$inno`"" -Wait -PassThru
        If ($setup.ExitCode -ne 0 -or -not (Test-Path $iscc)) { Throw "Unpacking Inno Setup failed ($($setup.ExitCode))." }
    } Finally {
        Remove-Item $download -ErrorAction SilentlyContinue
    }
}

$output = Join-Path $root 'bin'
& $iscc /Qp "/DRoot=$root" "/DAppDir=$app" "/DVersion=$version" "/DPlatform=$Platform" "/DOutputDir=$output" (Join-Path $PSScriptRoot 'installer\Claudy.iss')
If ($LASTEXITCODE -ne 0) { Throw "Compiling the installer failed ($LASTEXITCODE)." }
"Installer: $(Join-Path $output "Claudy-Setup-$Platform.exe")"
