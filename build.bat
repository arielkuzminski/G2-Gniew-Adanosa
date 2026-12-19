@echo off
rem Buduje plugin Tsunami (Gothic 2 Noc Kruka, Release) i kopiuje go do gry.
setlocal
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars32.bat" >nul || exit /b 1
set "CMAKE_DIR=C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake"
set "PATH=%CMAKE_DIR%\CMake\bin;%CMAKE_DIR%\Ninja;%PATH%"
cd /d "%~dp0"
cmake --preset G2A-Release || exit /b 1
cmake --build out\build\G2A-Release || exit /b 1
copy /y "out\build\G2A-Release\vdf\Tsunami.vdf" "G:\Gothic Universe\G2_Mod\Data\Tsunami.vdf" >nul || exit /b 1
echo [OK] Tsunami.vdf skopiowany do G2_Mod\Data
