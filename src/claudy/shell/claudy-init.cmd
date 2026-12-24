@echo off
rem Claudy start-up for cmd.exe. Run it with:  cmd.exe /s /k ""<app>\shell\claudy-init.cmd""
rem There is no setlocal here on purpose: the variables have to stay in the session.
rem This file is UTF-8 without a BOM. Only the PROMPT line below is not plain ASCII.

for %%I in ("%~dp0.") do set "CLAUDY_SHELL=%%~fI"
for %%I in ("%~dp0..") do set "_claudy_app=%%~fI"
set "CLAUDY_CONFIG=%LOCALAPPDATA%\Claudy\shell"
if exist "%_claudy_app%\.portable" set "CLAUDY_CONFIG=%_claudy_app%\settings\shell"

rem ---- Prompt ---------------------------------------------------------------------------
rem A prompt that is not cmd's default came from the profile or the user, so it is kept.
if not defined PROMPT goto prompt_set
set "_claudy_tmp=%PROMPT:"=%"
if /i not "%_claudy_tmp%"=="$P$G" goto prompt_done
:prompt_set
rem cmd reads this file in the console code page, so the lambda needs a moment of UTF-8.
set "_claudy_cp="
for /f "delims=" %%A in ('"%SystemRoot%\System32\chcp.com"') do for %%B in (%%A) do set "_claudy_cp=%%B"
if defined _claudy_cp set "_claudy_cp=%_claudy_cp:.=%"
if not "%_claudy_cp%"=="65001" "%SystemRoot%\System32\chcp.com" 65001 >nul
set "PROMPT=$e]133;D$e\$e]133;A$e\$e]9;9;"$P"$e\$e[1;32m$P$e[0m$_$e[90mλ$e[0m $e]133;B$e\"
if defined _claudy_cp if not "%_claudy_cp%"=="65001" "%SystemRoot%\System32\chcp.com" %_claudy_cp% >nul
:prompt_done

rem ---- Aliases --------------------------------------------------------------------------
if not exist "%CLAUDY_CONFIG%\" mkdir "%CLAUDY_CONFIG%" 2>nul
if not exist "%CLAUDY_CONFIG%\aliases.txt" copy /y "%CLAUDY_SHELL%\aliases.default.txt" "%CLAUDY_CONFIG%\aliases.txt" >nul 2>nul
set "_claudy_tmp=%CLAUDY_CONFIG%\aliases.txt"
if not exist "%_claudy_tmp%" set "_claudy_tmp=%CLAUDY_SHELL%\aliases.default.txt"
"%SystemRoot%\System32\doskey.exe" /macrofile="%_claudy_tmp%"

rem ---- PATH -----------------------------------------------------------------------------
rem Git's Unix tools go last, so Windows' own find, sort and the like keep working.
rem CLAUDY_GIT can name the Git folder, or be "off" to leave the Unix tools out.
rem cmd cannot handle lines over 8191 characters, so an extremely long PATH is left as it is.
set "_claudy_tmp=%PATH:~7000,1%"
if defined _claudy_tmp echo Claudy: PATH is too long to add the alias command and Git's tools to it.
if defined _claudy_tmp goto path_done
set "_claudy_git="
if /i "%CLAUDY_GIT%"=="off" goto git_done
if defined CLAUDY_GIT set "_claudy_git=%CLAUDY_GIT%"
if defined _claudy_git goto git_found
set "_claudy_tmp="
for %%G in (git.exe) do set "_claudy_tmp=%%~dp$PATH:G"
if not defined _claudy_tmp set "_claudy_tmp=%ProgramFiles%\Git\cmd\"
for %%D in ("%_claudy_tmp%.." "%_claudy_tmp%..\.." "%ProgramFiles%\Git" "%LOCALAPPDATA%\Programs\Git") do (
    if not defined _claudy_git if exist "%%~fD\usr\bin\ls.exe" set "_claudy_git=%%~fD"
)
if defined _claudy_git goto git_found
for %%K in (HKLM HKCU) do (
    if not defined _claudy_git for /f "tokens=2,*" %%A in ('""%SystemRoot%\System32\reg.exe" query %%K\SOFTWARE\GitForWindows /v InstallPath 2>nul"') do (
        if exist "%%~B\usr\bin\ls.exe" set "_claudy_git=%%~B"
    )
)
if not defined _claudy_git goto git_done
:git_found
for %%M in (clangarm64 ucrt64 mingw64 mingw32) do (
    if exist "%_claudy_git%\%%M\bin\git.exe" set "_claudy_dir=%_claudy_git%\%%M\bin"
)
call :append
set "_claudy_dir=%_claudy_git%\usr\bin"
call :append
:git_done

rem alias.cmd and the user's own bin folder go first.
set "_claudy_dir=%CLAUDY_SHELL%"
call :prepend
set "_claudy_dir=%CLAUDY_CONFIG%\bin"
call :prepend
:path_done

for %%V in (app cp dir git hit path tmp) do set "_claudy_%%V="

rem ---- User scripts ---------------------------------------------------------------------
for %%F in ("%CLAUDY_CONFIG%\profile.d\*.cmd") do call "%%~fF"
if exist "%CLAUDY_CONFIG%\user_profile.cmd" call "%CLAUDY_CONFIG%\user_profile.cmd"
exit /b 0

:append
call :on_path
if not defined _claudy_hit set "PATH=%PATH%;%_claudy_dir%"
exit /b

:prepend
call :on_path
if not defined _claudy_hit set "PATH=%_claudy_dir%;%PATH%"
exit /b

rem Sets _claudy_hit when _claudy_dir is missing on disk or already on PATH.
:on_path
set "_claudy_hit=1"
if not defined _claudy_dir exit /b
if not exist "%_claudy_dir%\" exit /b
set "_claudy_hit="
set "_claudy_path=%PATH:"=%"
for %%P in ("%_claudy_path:;=" "%") do if /i "%%~P"=="%_claudy_dir%" set "_claudy_hit=1"
exit /b
