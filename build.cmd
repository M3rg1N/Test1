@echo off
setlocal
rem Requires Visual Studio C++, Windows SDK and CMake in PATH.
where cmake >nul 2>nul
if errorlevel 1 (
  echo Add CMake to PATH before running this script.
  exit /b 2
)
cmake -S "%~dp0." -B "%~dp0build" -A x64 -DBUILD_TESTING=ON
if errorlevel 1 exit /b %errorlevel%
cmake --build "%~dp0build" --config Release
if errorlevel 1 exit /b %errorlevel%
ctest --test-dir "%~dp0build" -C Release --output-on-failure
exit /b %errorlevel%
