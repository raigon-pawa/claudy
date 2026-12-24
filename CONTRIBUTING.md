# Contributing

Bug reports, ideas and pull requests are welcome.

- **Is it Claudy or Windows Terminal?** If the problem also happens in Windows Terminal, report it [there](https://github.com/microsoft/terminal/issues), so that everyone gets the fix.
- **Building:** see [Build from source](README.md#build-from-source).
- **Before a pull request:** build the app and run `tools\Test-ClaudyLaunch.ps1`. If you changed the shell files, also run `src\claudy\shell\tests\Test-ClaudyShell.ps1`.
- **Keep upstream files close to upstream.** Put new code in its own files where you can. That keeps updates from Windows Terminal easy to merge.

Follow the coding guidelines from Windows Terminal: [style](doc/STYLE.md), [exceptions](doc/EXCEPTIONS.md), [WIL](doc/WIL.md) and [code organization](doc/ORGANIZATION.md). Other files in `doc` describe Microsoft's own process and may not apply here.
