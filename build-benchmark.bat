@echo off
setlocal
pushd "%~dp0" || exit /b 1
call windows_clang_env.bat
if errorlevel 1 goto :fail
call windows_build_parallel.bat
cmake --preset windows-clang-desktop -B build/windows-clang-trace-desktop -DCMAKE_BUILD_TYPE=Release -DOPENBUS_ENABLE_TRACING=ON
if errorlevel 1 goto :fail
cmake --build build/windows-clang-trace-desktop --parallel %CMAKE_BUILD_PARALLEL_LEVEL% %*
if errorlevel 1 goto :fail
"build\windows-clang-trace-desktop\omsi-native.exe" --benchmark-kowloon
set "result=%errorlevel%"
popd
exit /b %result%
:fail
set "result=%errorlevel%"
popd
exit /b %result%
