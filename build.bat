@echo off
rem Build VoxelWreck. Uses MinGW g++ if available, otherwise MSVC (run from a Developer Command Prompt).
setlocal EnableDelayedExpansion
cd /d "%~dp0"
where g++ >nul 2>nul
if %errorlevel%==0 (
    rem Put the compiler's own bin folder first so it does not pick up foreign DLLs from PATH
    for /f "delims=" %%G in ('where g++') do if not defined GXXDIR set "GXXDIR=%%~dpG"
    call set "PATH=%%GXXDIR%%;%%PATH%%"
    rem icon resource (skipped when windres is missing)
    set "RESOBJ="
    where windres >nul 2>nul && windres res\resource.rc -O coff -o res\resource.o && set "RESOBJ=res\resource.o"
    rem Lua (third_party\lua) is compiled once into a static library
    if not exist third_party\lua\liblua.a (
        echo Building Lua...
        if not exist third_party\lua\obj mkdir third_party\lua\obj
        for %%F in (third_party\lua\src\*.c) do if /i not "%%~nF"=="lua" if /i not "%%~nF"=="luac" gcc -O2 -std=gnu99 -c %%F -o third_party\lua\obj\%%~nF.o
        for %%O in (third_party\lua\obj\*.o) do ar rcs third_party\lua\liblua.a %%O
    )
    g++ -O2 -std=c++17 -Wall -Ithird_party\lua\src src\main.cpp src\gameplay.cpp src\render.cpp src\ui.cpp src\world.cpp src\physics.cpp src\structure.cpp src\fire.cpp src\vehicle.cpp src\editor.cpp src\audio.cpp src\power.cpp src\mods.cpp src\script.cpp src\worlds.cpp src\liquid.cpp src\enemy.cpp !RESOBJ! third_party\lua\liblua.a -o VoxelWreck.exe -static -mwindows -lopengl32 -lgdi32 -luser32 -lwinmm -lshell32 -lpsapi -lcomdlg32
) else (
    if not exist third_party\lua\lua.lib (
        if not exist third_party\lua\obj mkdir third_party\lua\obj
        for %%F in (third_party\lua\src\*.c) do if /i not "%%~nF"=="lua" if /i not "%%~nF"=="luac" cl /nologo /O2 /c %%F /Fothird_party\lua\obj\%%~nF.obj
        lib /nologo /OUT:third_party\lua\lua.lib third_party\lua\obj\*.obj
    )
    cl /nologo /O2 /std:c++17 /EHsc /Ithird_party\lua\src src\main.cpp src\gameplay.cpp src\render.cpp src\ui.cpp src\world.cpp src\physics.cpp src\structure.cpp src\fire.cpp src\vehicle.cpp src\editor.cpp src\audio.cpp src\power.cpp src\mods.cpp src\script.cpp src\worlds.cpp src\liquid.cpp src\enemy.cpp third_party\lua\lua.lib /Fe:VoxelWreck.exe /link opengl32.lib gdi32.lib user32.lib winmm.lib shell32.lib comdlg32.lib psapi.lib /SUBSYSTEM:WINDOWS
)
if %errorlevel%==0 (echo Build OK: VoxelWreck.exe) else (echo Build FAILED)
