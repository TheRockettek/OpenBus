@echo off
rem Keep an explicit override; otherwise use three quarters of logical CPUs.
if defined CMAKE_BUILD_PARALLEL_LEVEL exit /b 0
set "CMAKE_BUILD_PARALLEL_LEVEL=12"
if not defined NUMBER_OF_PROCESSORS exit /b 0
for /f "delims=0123456789" %%A in ("%NUMBER_OF_PROCESSORS%") do exit /b 0
if "%NUMBER_OF_PROCESSORS%"=="0" exit /b 0
set /a CMAKE_BUILD_PARALLEL_LEVEL=NUMBER_OF_PROCESSORS*3/4 >nul
if %CMAKE_BUILD_PARALLEL_LEVEL% LSS 1 set "CMAKE_BUILD_PARALLEL_LEVEL=1"
exit /b 0
