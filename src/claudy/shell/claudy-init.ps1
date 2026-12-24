# Claudy start-up for Windows PowerShell 5.1 and PowerShell 7. Run it with:
#   powershell.exe -NoLogo -NoExit -ExecutionPolicy Bypass -File "<app>\shell\claudy-init.ps1"
# The user's own $PROFILE has already run by then. From a running session, dot-source it.
# Keep this file plain ASCII: 5.1 reads files without a BOM in the system code page.
# It uses .NET instead of Test-Path, Get-ChildItem and the like, because loading the modules
# those come from adds more than 100 ms to every new tab.

& {
    $app = [IO.Path]::GetDirectoryName($PSScriptRoot)
    $env:CLAUDY_SHELL = $PSScriptRoot
    $env:CLAUDY_CONFIG = if ([IO.File]::Exists("$app\.portable")) { "$app\settings\shell" } else { "$env:LOCALAPPDATA\Claudy\shell" }

    # First run: give the user their own copy of the aliases.
    if (-not [IO.File]::Exists("$env:CLAUDY_CONFIG\aliases.ps1")) {
        try {
            $null = [IO.Directory]::CreateDirectory($env:CLAUDY_CONFIG)
            [IO.File]::Copy("$PSScriptRoot\aliases.default.ps1", "$env:CLAUDY_CONFIG\aliases.ps1")
        } catch {
            Write-Warning "Claudy could not write to $env:CLAUDY_CONFIG. $($_.Exception.Message)"
        }
    }

    # Git's Unix tools go last on PATH, so Windows' own find, sort and the like keep working.
    # CLAUDY_GIT can name the Git folder, or be "off" to leave the Unix tools out.
    $entries = @("$env:Path" -split ';' | ForEach-Object { $_.Trim().Trim('"').TrimEnd('\') } | Where-Object { $_ })
    $git = $null
    if ($env:CLAUDY_GIT) {
        if ($env:CLAUDY_GIT -ne 'off') { $git = $env:CLAUDY_GIT }
    } else {
        $candidates = @(
            foreach ($entry in $entries) {
                if ([IO.File]::Exists("$entry\git.exe")) { "$entry\.."; "$entry\..\.."; break }
            }
            "$env:ProgramFiles\Git"
            "$env:LOCALAPPDATA\Programs\Git"
            foreach ($hive in 'HKEY_LOCAL_MACHINE', 'HKEY_CURRENT_USER') {
                [Microsoft.Win32.Registry]::GetValue("$hive\SOFTWARE\GitForWindows", 'InstallPath', $null)
            }
        )
        foreach ($candidate in $candidates) {
            if ($candidate -and [IO.File]::Exists("$candidate\usr\bin\ls.exe")) {
                $git = [IO.Path]::GetFullPath($candidate).TrimEnd('\')
                break
            }
        }
    }
    if ($git) {
        $folders = @(
            foreach ($name in 'clangarm64', 'ucrt64', 'mingw64', 'mingw32') {
                if ([IO.File]::Exists("$git\$name\bin\git.exe")) { "$git\$name\bin"; break }
            }
            "$git\usr\bin"
        )
        foreach ($folder in $folders) {
            if ([IO.Directory]::Exists($folder) -and $entries -notcontains $folder) { $env:Path = "$env:Path;$folder" }
        }
    }
    $bin = "$env:CLAUDY_CONFIG\bin"
    if ([IO.Directory]::Exists($bin) -and $entries -notcontains $bin) { $env:Path = "$bin;$env:Path" }
}

# Reads the branch from the files in .git, because starting git for every prompt is slow.
function global:Get-ClaudyGitBranch([string]$Path) {
    $readFirstLine = {
        param([string]$File)
        $reader = [IO.File]::OpenText($File)
        try {
            $buffer = [char[]]::new(2048)
            $count = $reader.Read($buffer, 0, $buffer.Length)
            ([string]::new($buffer, 0, $count) -split '[\r\n]')[0].Trim()
        } finally {
            $reader.Dispose()
        }
    }

    try {
        for ($dir = $Path; $dir; $dir = [IO.Path]::GetDirectoryName($dir)) {
            $gitDir = [IO.Path]::Combine($dir, '.git')
            if ([IO.File]::Exists($gitDir)) {
                # Worktrees and submodules have a file here that points at the real folder.
                if ((& $readFirstLine $gitDir) -notmatch '^gitdir:\s*(.+)$') { return }
                $target = $Matches[1]
                # Never let a file in some downloaded folder make Windows log in to a server. There are many
                # ways to write a network path (\\server, \??\UNC\server), so only C:\... and relative ones are used.
                if ($dir -notmatch '^[\\/]{2}' -and $target -notmatch '^(?:[A-Za-z]:[\\/]|[^\\/:]+(?:[\\/]|$))') { return }
                $gitDir = [IO.Path]::Combine($dir, $target)
            }
            $headFile = [IO.Path]::Combine($gitDir, 'HEAD')
            if (-not [IO.File]::Exists($headFile)) { continue }

            $head = & $readFirstLine $headFile
            if ($head -match '^ref:\s*(?:refs/heads/)?(.+)$') {
                $branch = $Matches[1]
                # Repositories in the reftable format only keep this placeholder here.
                if ($branch -eq '.invalid') { return }
            } elseif ($head -match '^[0-9a-f]{7}') {
                $branch = $Matches[0]
            } else {
                return
            }
            # The file may come from anywhere, so no escape sequences and no endless names.
            $branch = $branch -replace '[\x00-\x1f\x7f-\x9f]', ''
            if ($branch.Length -gt 80) { $branch = $branch.Substring(0, 80) }
            return $branch
        }
    } catch {
        # An unreadable repository just means no branch in the prompt.
        return
    }
}

# Replace the prompt only when it is PowerShell's own (or ours, when run again), so that
# starship, oh-my-posh and hand-written prompts survive.
if (& {
        $current = $ExecutionContext.SessionState.InvokeCommand.GetCommand('prompt', 'Function')
        if (-not $current) { return $true }
        $text = $current.Definition
        $text.Contains('ClaudyLastHistoryId') -or
        (-not $current.ScriptBlock.File -and $text.TrimStart().StartsWith('"PS $($executionContext.SessionState.Path.CurrentLocation)$(''>'' * ($nestedPromptLevel + 1)) "'))
    }) {
    function global:prompt {
        # $? has to be read before anything else runs, because every statement changes it.
        $ok = $?
        $session = $ExecutionContext.SessionState
        $lastExit = $session.PSVariable.GetValue('global:LASTEXITCODE')

        # Enter on an empty line runs nothing, so it has no result to report.
        $history = Get-History -Count 1 -ErrorAction Ignore
        $historyId = if ($history) { $history.Id } else { 0 }
        $result = ''
        if ($historyId -ne $session.PSVariable.GetValue('global:ClaudyLastHistoryId', 0)) {
            $result = if ($ok) { ';0' } elseif ($lastExit) { ";$lastExit" } else { ';1' }
        }
        $global:ClaudyLastHistoryId = $historyId

        $e = [char]27
        $location = $session.Path.CurrentLocation
        $folder = $location.Path
        $cwd = ''
        $branch = ''
        if ($location.Provider.Name -eq 'FileSystem') {
            $folder = $location.ProviderPath
            $cwd = "$e]9;9;`"$folder`"$e\"
            $branch = Get-ClaudyGitBranch $folder
            if ($branch) { $branch = " $e[36m$branch" }
        }
        $debug = if ($session.PSVariable.GetValue('PSDebugContext')) { '[DBG] ' } else { '' }
        $lambda = [string][char]0x3BB * ($NestedPromptLevel + 1)

        "$e]133;D$result$e\$e]133;A$e\$cwd$e[1;32m$debug$folder$e[0m$branch$e[0m`n$e[90m$lambda$e[0m $e]133;B$e\"

        # Leave $? as it was. This has to stay the last statement.
        if (-not $ok) { Write-Error '' -ErrorAction Ignore }
    }
}

# User scripts are dot-sourced here, at the top level, so what they define stays available.
$ClaudyScripts = @(& {
        $aliases = "$env:CLAUDY_CONFIG\aliases.ps1"
        if ([IO.File]::Exists($aliases)) { $aliases } else { "$PSScriptRoot\aliases.default.ps1" }
        if ([IO.Directory]::Exists("$env:CLAUDY_CONFIG\profile.d")) {
            $files = [IO.Directory]::GetFiles("$env:CLAUDY_CONFIG\profile.d", '*.ps1')
            [Array]::Sort($files)
            $files
        }
    })
# Functions the user's $PROFILE or modules brought in win over an alias of the same name.
# The script blocks are saved apart, because redefining a function changes its object in place.
$ClaudyKeep = @{}
foreach ($ClaudyItem in $ExecutionContext.InvokeProvider.ChildItem.Get('function:', $false)) {
    $ClaudyFile = $ClaudyItem.ScriptBlock.File
    if ($ClaudyFile -and $ClaudyFile -ne $PSCommandPath -and $ClaudyScripts -notcontains $ClaudyFile) {
        $ClaudyKeep[$ClaudyItem.Name] = $ClaudyItem.ScriptBlock
    }
}
foreach ($ClaudyFile in $ClaudyScripts) {
    try { . $ClaudyFile } catch { Write-Warning "$ClaudyFile failed: $_" }
    foreach ($ClaudyItem in $ClaudyKeep.Keys) {
        $null = $ExecutionContext.InvokeProvider.Item.Set("function:global:$ClaudyItem", $ClaudyKeep[$ClaudyItem])
    }
    $ClaudyKeep = @{}
}
foreach ($ClaudyItem in 'ClaudyScripts', 'ClaudyKeep', 'ClaudyFile', 'ClaudyItem') {
    $ExecutionContext.SessionState.PSVariable.Remove($ClaudyItem)
}

# The profile starts this file with "-ExecutionPolicy Bypass", because Windows would otherwise refuse
# to load it from an extracted download. The session itself, and what it starts, shouldn't keep that.
if ($env:PSExecutionPolicyPreference -eq 'Bypass') { $env:PSExecutionPolicyPreference = 'RemoteSigned' }
