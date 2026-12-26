#Requires -Version 7
<#
.SYNOPSIS
    Turns the newest MSIX from Build-Claudy.ps1 into a portable app folder.
.DESCRIPTION
    Nothing is installed or registered. Settings live in <Destination>\settings, and that
    folder is left alone when an existing copy is updated. The shell folder holds our own
    scripts and is replaced each time; user changes to them belong in settings.
#>
[CmdletBinding()]
Param(
    [ValidateSet('x64', 'ARM64')]
    [string]$Platform = 'x64',
    [string]$Destination = (Join-Path (Split-Path -Parent $PSScriptRoot) 'bin\Claudy')
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot

# Upstream's script needs Windows' own tar.exe. When started from Git Bash, Git's would be found first.
$env:PATH = "$env:SystemRoot\System32;$env:PATH"

$msix = Get-ChildItem (Join-Path $root 'src\cascadia\CascadiaPackage\AppPackages') -Recurse -Filter "CascadiaPackage*_$Platform*.msix" -ErrorAction SilentlyContinue |
    Sort-Object LastWriteTime -Descending | Select-Object -First 1
If (-not $msix) { Throw 'No CascadiaPackage MSIX found. Run tools\Build-Claudy.ps1 first.' }

[xml]$packages = Get-Content (Join-Path $root 'dep\nuget\packages.config')
$xamlVersion = ($packages.packages.package | Where-Object id -EQ 'Microsoft.UI.Xaml').version
$xaml = Get-Item (Join-Path $root "packages\Microsoft.UI.Xaml.$xamlVersion\tools\AppX\$Platform\Release\Microsoft.UI.Xaml.*.appx")

$staging = Join-Path $root 'obj\claudy-package'
If (Test-Path $staging) { Remove-Item -Recurse -Force $staging }
New-Item -ItemType Directory -Path $staging | Out-Null

$zip = & (Join-Path $root 'build\scripts\New-UnpackagedTerminalDistribution.ps1') `
    -TerminalAppX $msix.FullName -XamlAppX $xaml.FullName -Destination $staging -PortableMode |
    Where-Object { $_ -is [IO.FileInfo] } | Select-Object -Last 1
If (-not $zip) { Throw 'The unpackaged distribution script did not produce a zip.' }

Expand-Archive -Path $zip.FullName -DestinationPath $staging
$app = Get-ChildItem $staging -Directory -Filter 'terminal-*' | Select-Object -First 1

# The claudy command. It's in a folder of its own, so that adding it to PATH adds nothing else.
New-Item -ItemType Directory -Path (Join-Path $app.FullName 'bin') | Out-Null
Move-Item -Path (Join-Path $app.FullName 'claudy-shim.exe') -Destination (Join-Path $app.FullName 'bin\claudy.exe')

# The prompts, aliases and other shell files that the Claudy profiles start.
$shellSource = Join-Path $root 'src\claudy\shell'
If (-not (Test-Path (Join-Path $shellSource 'claudy-init.cmd'))) { Throw "The Claudy shell files are missing from $shellSource" }
Copy-Item -Path $shellSource -Destination $app.FullName -Recurse
Remove-Item (Join-Path $app.FullName 'shell\tests') -Recurse -Force -ErrorAction SilentlyContinue

# settings.json refers to this file, so that editors know Claudy's own settings and actions.
Copy-Item -Path (Join-Path $root 'doc\cascadia\profiles.schema.json') -Destination $app.FullName

# The MIT license travels with every copy, and the About dialog opens NOTICE.html, which is only
# a placeholder until it is generated.
Copy-Item -Path (Join-Path $root 'LICENSE') -Destination $app.FullName
& (Join-Path $root 'build\scripts\Generate-ThirdPartyNotices.ps1') `
    -MarkdownNoticePath (Join-Path $root 'NOTICE.md') -OutputPath (Join-Path $app.FullName 'NOTICE.html')

# Microsoft's prebuilt WinUI library comes with its own terms, which have to travel with it.
Copy-Item -Path (Join-Path $root "packages\Microsoft.UI.Xaml.$xamlVersion\license.txt") -Destination (Join-Path $app.FullName 'Microsoft.UI.Xaml\LICENSE.txt')

# Nothing in the package may land on top of the user's settings.
If (Test-Path (Join-Path $app.FullName 'settings')) { Throw 'The package unexpectedly contains a settings folder.' }

# Without OpenConsole.exe the app silently falls back to Windows' own, older conhost, and
# without resources.pri it does not start.
ForEach ($required in 'Claudy.exe', 'bin\claudy.exe', 'OpenConsole.exe', 'TerminalApp.dll', 'Microsoft.UI.Xaml.dll', 'resources.pri', 'CascadiaMono.ttf', '.portable', 'profiles.schema.json',
    'LICENSE', 'NOTICE.html', 'Microsoft.UI.Xaml\LICENSE.txt',
    'shell\claudy-init.cmd', 'shell\claudy-init.ps1', 'shell\alias.cmd', 'shell\aliases.default.txt', 'shell\aliases.default.ps1') {
    If (-not (Test-Path (Join-Path $app.FullName $required))) { Throw "The package is missing $required" }
}

# The release download. It is made from the staging copy, which was never started, so it can't
# contain anyone's settings.
$download = Join-Path $root "bin\Claudy-$Platform.zip"
Rename-Item -Path $app.FullName -NewName 'Claudy'
$app = Get-Item (Join-Path $staging 'Claudy')
If (Test-Path $download) { Remove-Item $download }
[IO.Compression.ZipFile]::CreateFromDirectory($app.FullName, $download, 'SmallestSize', $true)

New-Item -ItemType Directory -Force -Path $Destination | Out-Null
Try {
    Copy-Item -Path (Join-Path $app.FullName '*') -Destination $Destination -Recurse -Force
    # Drop shell files that an older version had and this one doesn't.
    $shell = Join-Path $Destination 'shell'
    Get-ChildItem $shell -Recurse -File |
        Where-Object { -not (Test-Path (Join-Path $app.FullName "shell\$([IO.Path]::GetRelativePath($shell, $_.FullName))")) } |
        Remove-Item -Force
    # Up to 0.1.0 these had the names that they have in Windows Terminal.
    'WindowsTerminal.exe', 'WindowsTerminalShellExt.dll', 'wtd.exe' | ForEach-Object { Join-Path $Destination $_ } |
        Where-Object { Test-Path $_ } | Remove-Item -Force
} Catch [IO.IOException] {
    Throw "Could not update $Destination. Close any window running from that folder and try again. ($($_.Exception.Message))"
}
"Portable app: $(Join-Path $Destination 'Claudy.exe')"
"Download: $download"
