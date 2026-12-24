<#
.SYNOPSIS
    Builds the terminal app (not the test projects) with Visual Studio 2022 Build Tools.

.EXAMPLE
    .\tools\Build-Claudy.ps1
    .\tools\Build-Claudy.ps1 -Target 'Terminal\TerminalApp\TerminalAppLib' -SkipRestore
#>
[CmdletBinding()]
Param(
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Release',

    [ValidateSet('x64', 'ARM64')]
    [string]$Platform = 'x64',

    # Solution target. The default packages the app and builds everything it depends on.
    [string]$Target = 'Terminal\CascadiaPackage',

    # Projects built at once, and compilers per project. The product is the peak number of
    # cl.exe processes, which is what decides memory use, so keep it near the core count.
    [int]$Projects = 5,
    [int]$CompilersPerProject = 4,

    [switch]$SkipRestore,

    # Compile only, without refreshing the portable app folder in bin\Claudy.
    [switch]$NoPackage
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -products * -version '[17.0,18.0)' -latest -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
If (-not $vs) { Throw 'Visual Studio 2022 with the C++ tools was not found.' }
$msbuildDir = Join-Path $vs 'MSBuild\Current\Bin\amd64'
$msbuild = Join-Path $msbuildDir 'MSBuild.exe'
$solution = Join-Path $root 'OpenConsole.slnx'

If (-not $SkipRestore) {
    $nuget = Join-Path $root 'dep\nuget\nuget.exe'
    & $nuget restore (Join-Path $root 'dep\nuget\packages.config') -NonInteractive -Verbosity quiet
    If ($LASTEXITCODE -ne 0) { Throw "Restoring packages.config failed ($LASTEXITCODE)" }
    # Not the whole solution: its only other package user is the WPF control, which the app does
    # not ship and which needs a package that upstream's feed doesn't carry.
}

# Some build steps call pwsh.exe. Without an installed PowerShell 7, borrow the signed portable
# copy vcpkg uses, for this process only.
If (-not (Get-Command pwsh.exe -ErrorAction SilentlyContinue)) {
    $vcpkg = Join-Path $vs 'VC\vcpkg\vcpkg.exe'
    $pwsh = & $vcpkg fetch powershell-core "--vcpkg-root=$(Split-Path -Parent $vcpkg)" | Select-Object -Last 1
    If (-not $pwsh -or -not (Test-Path $pwsh)) { Throw 'PowerShell 7 is required and vcpkg could not provide it.' }
    $env:PATH = "$(Split-Path -Parent $pwsh);$env:PATH"
}

$logDir = Join-Path $root 'bin\logs'
New-Item -ItemType Directory -Force -Path $logDir | Out-Null
$errorLog = Join-Path $logDir 'errors.log'

$watch = [Diagnostics.Stopwatch]::StartNew()
& $msbuild $solution "/t:$Target" "/p:Configuration=$Configuration" "/p:Platform=$Platform" `
    "/m:$Projects" "/p:CL_MPCount=$CompilersPerProject" `
    '/p:AppxBundle=Never' '/p:AppxPackageSigningEnabled=false' '/p:AppxSymbolPackageEnabled=false' `
    '/p:GenerateAppxPackageOnBuild=true' '/p:WindowsTerminalOfficialBuild=true' `
    '/nologo' '/clp:ErrorsOnly;Summary;ForceNoAlign' "/flp:LogFile=$errorLog;ErrorsOnly" `
    "/flp1:LogFile=$(Join-Path $logDir 'build.log');Verbosity=minimal" `
    "/bl:$(Join-Path $logDir 'build.binlog')"
$code = $LASTEXITCODE
'{0} {1}|{2} finished with exit code {3} in {4:mm\:ss}' -f $Target, $Configuration, $Platform, $code, $watch.Elapsed
If ($code -eq 0 -and -not $NoPackage -and $Target -eq 'Terminal\CascadiaPackage') {
    & pwsh.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'Package-Claudy.ps1') -Platform $Platform |
        Tee-Object -FilePath (Join-Path $logDir 'package.log') | Select-Object -Last 1
    $code = $LASTEXITCODE
}
Exit $code
