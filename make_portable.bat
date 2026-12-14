@echo off
rem Builds the game and packs a portable copy: dist\VoxelWreck\ and dist\VoxelWreck_portable.zip
setlocal
cd /d "%~dp0"
call "%~dp0build.bat"
if not exist VoxelWreck.exe exit /b 1
if exist dist\VoxelWreck rmdir /s /q dist\VoxelWreck
mkdir dist\VoxelWreck
copy /y VoxelWreck.exe dist\VoxelWreck\ >nul
copy /y README.txt dist\VoxelWreck\ >nul
copy /y CHANGELOG.md dist\VoxelWreck\ >nul
copy /y res\logo.png dist\VoxelWreck\ >nul
mkdir dist\VoxelWreck\maps
rem your own saved maps (maps\*.vxm) are not packed; copy them over by hand if needed
rem mods: the README and the example mod (not your mod settings / log)
mkdir dist\VoxelWreck\mods
copy /y mods\README.txt dist\VoxelWreck\mods\ >nul
xcopy /e /i /q /y mods\example dist\VoxelWreck\mods\example >nul
xcopy /e /i /q /y mods\enemies dist\VoxelWreck\mods\enemies >nul
if exist dist\VoxelWreck_portable.zip del dist\VoxelWreck_portable.zip
powershell -NoProfile -Command "Compress-Archive -Path 'dist\VoxelWreck' -DestinationPath 'dist\VoxelWreck_portable.zip'"
if exist dist\VoxelWreck_portable.zip (echo Portable build: dist\VoxelWreck_portable.zip) else (echo Packing FAILED)
