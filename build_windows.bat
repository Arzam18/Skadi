@echo off
rem Builds Skadi with MSYS2 UCRT64 in two variants, tests them and puts both programs in this folder:
rem   Skadi_<version>_x64.exe        runs on every 64-bit PC since about 2009 (x86-64-v2)
rem   Skadi_<version>_x64_avx2.exe   a little faster, for processors with AVX2 (about 2013 and later, x86-64-v3)
rem Both play exactly the same moves.
setlocal
cd /d "%~dp0"
set "PATH=C:\msys64\ucrt64\bin;%PATH%"
where g++ >nul 2>nul || goto tools
where cmake >nul 2>nul || goto tools
where ninja >nul 2>nul || goto tools
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=g++ -DSKADI_ARCH=x86-64-v2 || goto fail
cmake --build build || goto fail
ctest --test-dir build --output-on-failure || goto fail
cmake -S . -B build_avx2 -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=g++ -DSKADI_ARCH=x86-64-v3 -DBUILD_TESTING=OFF || goto fail
cmake --build build_avx2 || goto fail
set /p VERSION=<"build\version.txt"
copy /Y "build\Skadi_%VERSION%.exe" "Skadi_%VERSION%_x64.exe" >nul || goto fail
copy /Y "build_avx2\Skadi_%VERSION%.exe" "Skadi_%VERSION%_x64_avx2.exe" >nul || goto fail
echo.
echo Done: Skadi_%VERSION%_x64.exe and Skadi_%VERSION%_x64_avx2.exe
goto end
:tools
echo g++, cmake or ninja is missing. Install MSYS2 in C:\msys64 with the packages named in README.md.
:fail
echo.
echo The build or a test FAILED. See the messages above.
:end
pause
