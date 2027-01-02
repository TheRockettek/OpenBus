@echo off
setlocal
pushd "%~dp0" || exit /b 1
call windows_clang_env.bat
if errorlevel 1 goto :fail
call windows_build_parallel.bat
cmake --preset windows-clang-desktop -DCMAKE_BUILD_TYPE=Release -DOPENBUS_ENABLE_TRACING=OFF
if errorlevel 1 goto :fail
cmake --build --preset windows-clang-desktop --parallel %CMAKE_BUILD_PARALLEL_LEVEL% %*
if errorlevel 1 goto :fail
"build\windows-clang-desktop\omsi-native.exe" --menu --multiplayer http://127.0.0.1:25001
set "result=%errorlevel%"
popd
exit /b %result%
:fail
set "result=%errorlevel%"
popd
exit /b %result%
