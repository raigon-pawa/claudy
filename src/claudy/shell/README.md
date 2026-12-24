# Claudy shell files

Cmder-style start-up files for cmd and PowerShell. They ship in `<app>\shell` and are started
by the Claudy profiles, not through the registry, so other consoles are not affected:

```
cmd.exe /s /k ""<app>\shell\claudy-init.cmd""
powershell.exe -NoLogo -NoExit -ExecutionPolicy Bypass -File "<app>\shell\claudy-init.ps1"
```

`pwsh.exe` takes the same arguments as `powershell.exe`. `Bypass` is only used to load the start-up
files. The session then runs as `RemoteSigned`, so Windows still blocks unsigned scripts from the internet.

## What you get

- A two-line prompt: the folder, then a lambda. PowerShell also shows the Git branch. cmd cannot,
  because it runs nothing while drawing its prompt.
- The prompt tells the terminal the current folder (OSC 9;9) and where commands start and end (OSC 133).
- Short names: `cc` = `claude`, `ccc` = `claude --continue`, `ccr` = `claude --resume`, and `gs`, `gd`,
  `ll`, `e.`, `..`, `...`. The Git log is `gl` in cmd and `glog` in PowerShell, where `gl` is taken.
- Git's Unix tools (`ls`, `grep`, ...) at the end of `PATH`, so Windows' own `find` and `sort` stay first.

## Your settings

They live in `<app>\settings\shell` when `<app>\.portable` exists, otherwise in
`%LOCALAPPDATA%\Claudy\shell`. Files in `<app>\shell` are replaced by updates; these are not:

| File | Used by |
|---|---|
| `aliases.txt` | cmd. Change it with `alias`, or edit it and run `alias /reload` |
| `aliases.ps1` | PowerShell. Plain functions; open a new tab after editing |
| `profile.d\*.cmd`, then `user_profile.cmd` | cmd, at start-up |
| `profile.d\*.ps1` | PowerShell, at start-up, after your `$PROFILE` |
| `bin\` | Put first on `PATH` if it exists |

`CLAUDY_GIT` can name the Git folder, or be `off` to leave the Unix tools out.

## Aliases in cmd

```
alias gp=git push $*              $* is everything typed after the alias
alias "both=npm test & npm start" quotes are needed for & | < >
alias /d gp
```

- cmd replaces `%NAME%` before `alias` sees it. To store one, edit `aliases.txt`.
- Windows reads `aliases.txt` in the OEM code page, not UTF-8. `alias` refuses letters it cannot store.
- Aliases work only at the prompt, not in batch files.
- Like any cmd window, this one looks for programs in the current folder before `PATH`. Use Claudy
  PowerShell in folders you don't trust.

## Keeping your own prompt

A prompt set by your `$PROFILE` (starship, oh-my-posh, your own) or by `PROMPT` is not changed. It then
has to report the folder itself, or new panes open in the folder the tab started in. In a PowerShell
prompt function, add this to the text it returns:

```powershell
"$([char]27)]9;9;`"$($PWD.ProviderPath)`"$([char]27)\"
```

## Tests

`powershell -ExecutionPolicy Bypass -File src\claudy\shell\tests\Test-ClaudyShell.ps1` runs everything in
hidden consoles from a temporary copy, in about ten seconds. The `tests` folder need not be packaged.
