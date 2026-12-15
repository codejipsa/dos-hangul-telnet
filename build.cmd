@echo off
rem Build HANTERM.EXE and CODETCP.EXE with Open Watcom 2.0 on Windows. Set WATCOM first.
setlocal
if "%WATCOM%"=="" (echo Set WATCOM to the Open Watcom folder. & exit /b 1)
set PATH=%WATCOM%\binnt64;%WATCOM%\binnt;%PATH%
set INCLUDE=%WATCOM%\h;%~dp0src\lib;%~dp0src
set CF=-q -bt=dos -ms -0 -os -s -wx -we -zq
if not exist obj mkdir obj
wasm -q -0 -ms -fo=obj\rxup.obj src\lib\rxup.asm || exit /b 1
for %%f in (src\lib\*.c) do (wcc %CF% -fo=obj\%%~nf.obj %%f || exit /b 1)
if exist obj\codetcp.lib del obj\codetcp.lib
wlib -q -n obj\codetcp.lib obj\rxup.obj obj\pktdrv.obj obj\net.obj obj\dhcp.obj obj\dns.obj obj\cfg.obj obj\tcp.obj obj\app.obj || exit /b 1
wcc %CF% -fo=obj\hgfx.obj src\hgfx.c || exit /b 1
wcc %CF% -fo=obj\hanterm.obj src\hanterm.c || exit /b 1
wcl -q -bt=dos -ms -fe=bin\HANTERM.EXE obj\hanterm.obj obj\hgfx.obj obj\codetcp.lib || exit /b 1
wcl %CF% -fo=obj\codetcp.obj -fe=bin\CODETCP.EXE src\codetcp.c obj\codetcp.lib || exit /b 1
copy /y dosfont\HANFONT.BIN bin\HANFONT.BIN > nul
echo built bin\HANTERM.EXE bin\CODETCP.EXE
