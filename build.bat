@echo off
rem Builds Moonlick with the toolchain kept inside this folder (nothing installed system-wide).
rem Delete the toolchain, vendor and build folders to remove everything again.
setlocal
set ROOT=%~dp0
call "%ROOT%toolchain\msvc\setup_x64.bat"
set PATH=%ROOT%toolchain\cmake\bin;%ROOT%toolchain\bin;%PATH%
if not exist "%ROOT%build\build.ninja" (
  cmake -S "%ROOT%plugin" -B "%ROOT%build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=cl -DCMAKE_CXX_COMPILER=cl || exit /b 1
)
cmake --build "%ROOT%build" --config Release %* || exit /b 1
echo BUILD OK
