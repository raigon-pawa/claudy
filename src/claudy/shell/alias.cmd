@echo off
setlocal EnableExtensions DisableDelayedExpansion
rem Lists, adds and removes the cmd aliases saved in %CLAUDY_CONFIG%\aliases.txt.

if not defined CLAUDY_CONFIG (
    echo alias: this only works in a Claudy command prompt. 1>&2
    exit /b 1
)
set "_file=%CLAUDY_CONFIG%\aliases.txt"
set "_new=%CLAUDY_CONFIG%\aliases.%RANDOM%%RANDOM%.tmp"
set "_args=%TEMP%\claudy-alias.%RANDOM%%RANDOM%.tmp"
set "_sys=%SystemRoot%\System32"

rem doskey always reads macro files in the OEM code page, whatever the console uses.
set "_cp="
for /f "delims=" %%A in ('"%_sys%\chcp.com"') do for %%B in (%%A) do set "_cp=%%B"
if defined _cp set "_cp=%_cp:.=%"
set "_oem="
for /f "tokens=3" %%A in ('""%_sys%\reg.exe" query HKLM\SYSTEM\CurrentControlSet\Control\Nls\CodePage /v OEMCP 2>nul"') do set "_oem=%%A"
if not defined _oem set "_oem=%_cp%"

rem An alias may hold & | < > ^ ! and quotes, which %* cannot carry safely into a variable.
rem Echoing it behind a rem writes it out untouched, and the file is read back instead.
"%_sys%\chcp.com" 65001 >nul
> "%_args%" (
    setlocal DisableExtensions
    prompt $S
    echo on
    for %%a in (%%a) do rem . %*
    @echo off
    endlocal
)
set "_arg="
for /f "usebackq delims=" %%L in ("%_args%") do set "_arg=%%L"
del "%_args%" 2>nul
"%_sys%\chcp.com" %_oem% >nul

rem Set here because the carets would be lost below.
set "_notes=^; ^$"

rem From here on everything goes through !name!, which is never parsed a second time.
setlocal EnableDelayedExpansion
if defined _arg set "_arg=!_arg:*rem .=!"
call :trim _arg
set "_result=0"

if not defined _arg (
    if exist "!_file!" "!_sys!\findstr.exe" /v /r "!_notes!" "!_file!"
    goto done
)
if "!_arg!"=="/?" goto usage
if /i "!_arg!"=="/reload" goto reload
if /i "!_arg!"=="/d" goto usage
if /i "!_arg:~0,3!"=="/d " (
    set "_name=!_arg:~3!"
    call :trim _name
    goto delete
)
if "!_arg:~0,1!"=="/" goto usage

rem "name=value" in quotes is how to type & and | without the prompt acting on them.
if "!_arg:~0,1!!_arg:~-1!"=="""" set "_arg=!_arg:~1,-1!"
if not defined _arg goto usage

set "_at="
for /l %%I in (0,1,64) do if not defined _at if "!_arg:~%%I,1!"=="=" set "_at=%%I"
if not defined _at (
    set "_name=!_arg!"
    goto show
)
set "_name="
for %%I in (!_at!) do (
    set "_name=!_arg:~0,%%I!"
    set "_value=!_arg:~%%I!"
)
set "_value=!_value:~1!"
call :trim _name
call :trim _value
call :check_name || goto done
if not defined _value (
    echo alias: "!_name!" needs a command. To remove it use: alias /d !_name! 1>&2
    set "_result=1"
    goto done
)
call :without_name || goto done
>> "!_new!" echo(!_name!=!_value!

rem Characters outside the OEM code page would be saved as question marks.
setlocal DisableDelayedExpansion
set "_last="
for /f "usebackq delims=" %%L in ("%_new%") do set "_last=%%L"
setlocal EnableDelayedExpansion
if not "!_last!"=="!_name!=!_value!" (
    echo alias: not saved. It has characters that code page !_oem! cannot store. 1>&2
    set "_result=1"
    goto done
)
call :commit || goto done
goto reload

:delete
call :check_name || goto done
call :find_name >nul || goto missing
call :without_name || goto done
call :commit || goto done
"!_sys!\doskey.exe" !_name!=
goto done

:show
call :check_name || goto done
call :find_name || goto missing
goto done

:reload
"!_sys!\doskey.exe" /macrofile="!_file!"
set "_result=!errorlevel!"
goto done

:missing
echo alias: there is no saved alias called "!_name!". 1>&2
set "_result=1"
goto done

:usage
echo alias                  list the saved aliases
echo alias name             show one
echo alias name=command     add or replace one, for example: alias gp=git push $*
echo alias "name=a & b"      the same, for commands with ^& ^| ^< or ^>
echo alias /d name          remove one
echo alias /reload          load the file again after editing it
echo.
echo The aliases are saved in !_file!
if not "!_arg!"=="/?" set "_result=1"

:done
if exist "!_new!" del "!_new!"
if exist "!_args!" del "!_args!"
if defined _cp "%_sys%\chcp.com" %_cp% >nul
exit /b %_result%

rem ---- Helpers --------------------------------------------------------------------------

:trim
if not defined %1 exit /b
if "!%1:~0,1!"==" " (
    set "%1=!%1:~1!"
    goto trim
)
if "!%1:~-1!"==" " (
    set "%1=!%1:~0,-1!"
    goto trim
)
exit /b

:check_name
if defined _name (
    > "!_args!" echo(!_name!
    "!_sys!\findstr.exe" /r /x /c:"[A-Za-z0-9_.+~#$-]*" "!_args!" >nul && exit /b 0
)
echo alias: a name can only use letters, digits and _ . + - ~ # $ 1>&2
set "_result=1"
exit /b 1

:find_name
if not exist "!_file!" exit /b 1
"!_sys!\findstr.exe" /b /i /l /c:"!_name!=" "!_file!"
exit /b

rem Copies every other line to the new file, which only replaces the old one when complete.
:without_name
if not exist "!_file!" (type nul > "!_file!") 2>nul
("!_sys!\findstr.exe" /v /b /i /l /c:"!_name!=" < "!_file!" > "!_new!") 2>nul
if !errorlevel! lss 2 if exist "!_new!" exit /b 0
echo alias: cannot write to !CLAUDY_CONFIG! 1>&2
set "_result=1"
exit /b 1

:commit
move /y "!_new!" "!_file!" >nul 2>nul && exit /b 0
echo alias: cannot replace !_file! 1>&2
set "_result=1"
exit /b 1
