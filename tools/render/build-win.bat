@echo off
rem Native Windows (MSVC) build of the FM-core-only host tools:
rem   render_wav render_patches dro_render mid_render
rem Needs Visual Studio (C++ x64 tools). The gcc build is the Makefile here;
rem the tests are in ..\..\tests. Output is bit-identical to the gcc build
rem (verified by SHA-256 on DRO and MIDI renders).
rem
rem   build-win.bat                 build all four -> build\win\*.exe
rem   build-win.bat dro_render      build only the named tool(s)
rem   set "FM_OPL3=0" & build-win.bat  OPL2-only core (a development clamp only),
rem                                   into build\win\opl2only\ instead
rem   set "FM_SYNTH_CHIPS=1" & build-win.bat mid_render
rem                                 MIDI synth across two OPL chips (36 voices
rem                                   on OPL3), into build\win\chips2\ instead
rem FM_OPL3 defaults to 1 and FM_SYNTH_CHIPS to 3, like the Makefile.
setlocal
cd /d "%~dp0"

if not defined FM_OPL3 set "FM_OPL3=1"
if not defined FM_SYNTH_CHIPS set "FM_SYNTH_CHIPS=3"

set "TOOLS=%*"
if "%TOOLS%"=="" set "TOOLS=render_wav render_patches dro_render mid_render"

rem validate tool names before doing any work
for %%T in (%TOOLS%) do call :check %%T || exit /b 1

rem find the MSVC environment unless cl is already on PATH
where cl >nul 2>&1 && goto have_cl
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto no_vs
set "VSDIR="
for /f "usebackq delims=" %%I in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%I"
if not defined VSDIR goto no_vs
if not exist "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" goto no_vs
rem vcvars64 may print a harmless vswhere complaint; judge it by cl, not its exit code
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
where cl >nul 2>&1 || goto no_vs
:have_cl

rem The OPL2-only build gets its own directory, mirroring the gcc side's
rem BUILD=build/opl2only: same exe names, different synth core, so sharing one
rem directory would silently overwrite the OPL3 build (and mix the .obj files).
set "OUT=build\win"
if "%FM_OPL3%"=="0" set "OUT=build\win\opl2only"
rem likewise a chip count other than 1: fm_synth_t's layout differs
if not "%FM_SYNTH_CHIPS%"=="3" set "OUT=%OUT%\chips%FM_SYNTH_CHIPS%"
if not exist "%OUT%" mkdir "%OUT%"

set "CFLAGS=/nologo /std:c11 /O2 /W4 /D_CRT_SECURE_NO_WARNINGS /DFM_OPL3=%FM_OPL3% /I..\..\fmopl /I..\..\fmplay /I..\..\fmdro /I..\..\fmmidi"

for %%T in (%TOOLS%) do call :build %%T || exit /b 1

echo build-win: built %TOOLS% in tools\render\%OUT% (FM_OPL3=%FM_OPL3% FM_SYNTH_CHIPS=%FM_SYNTH_CHIPS%)
exit /b 0

:check
if "%~1"=="render_wav" exit /b 0
if "%~1"=="render_patches" exit /b 0
if "%~1"=="dro_render" exit /b 0
if "%~1"=="mid_render" exit /b 0
echo build-win: unknown tool "%~1" (expected render_wav render_patches dro_render mid_render)
exit /b 1

:build
echo build-win: %~1
rem only mid_render plays MIDI across several chips
set "CHIPDEF="
if "%~1"=="mid_render" set "CHIPDEF=/DFM_SYNTH_CHIPS=%FM_SYNTH_CHIPS%"
cl %CFLAGS% %CHIPDEF% /Fo%OUT%\ /Fe%OUT%\%~1.exe %~1.c ..\..\fmopl\*.c ..\..\fmplay\*.c ..\..\fmdro\*.c ..\..\fmmidi\*.c
if errorlevel 1 goto build_fail
exit /b 0
:build_fail
echo build-win: cl failed for %~1
exit /b 1

:no_vs
echo build-win: MSVC not found (install Visual Studio with the C++ x64 tools, or run from a developer prompt)
exit /b 1
