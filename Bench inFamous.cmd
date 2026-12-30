@echo off
rem Benchmark launcher. Everything not set here comes from installer\infamous.toml (tools\bench_run.py loads it), so the
rem benchmark always runs with the switches the launcher uses. The route is in BENCH_ROUTE.md.
setlocal
set "BENCH_ROOT=%~dp0"
if not defined GAME_EXE set "GAME_EXE=build-install\inFamousRecomp.exe"
if not defined GAME_ELF set "GAME_ELF=%BENCH_ROOT%Infamous (Europe) (Fr,De,Es,It,Nl)\PS3_GAME\USRDIR\EBOOT.elf"
pushd "%BENCH_ROOT%infamous-recomp" || exit /b 1
if not exist "%GAME_EXE%" (
  echo Missing "%GAME_EXE%". Build the game first.
  popd
  exit /b 1
)
if not exist "%GAME_ELF%" (
  echo Missing "%GAME_ELF%". Check the path of the European disc dump.
  popd
  exit /b 1
)
set "PERF=1"
set "PS3_TELEM=1"
set "PS3_BENCH_TELEM=1"
set "RFBOUND=1"
set "INFAMOUS_FPS_CAP=0"
if not defined PS3_AB_SEC set "PS3_AB_SEC=6"
if not defined PS3_AB set "PS3_AB=1"
set "BENCH_MODE="
if /i "%~1"=="--check-fps-cap" set "BENCH_MODE=--check-fps-cap"
if /i "%~1"=="--diag" set "BENCH_MODE=--diag"
if /i "%~1"=="--lanes" set "BENCH_MODE=--lanes"
if /i "%~1"=="--lod" set "BENCH_MODE=--lod %~2"
python -I "%BENCH_ROOT%tools\bench_run.py" "%GAME_EXE%" "%GAME_ELF%" %BENCH_MODE%
set "RC=%ERRORLEVEL%"
popd
pause
exit /b %RC%
