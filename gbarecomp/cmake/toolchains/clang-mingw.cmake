# Clang frontend with the MSYS2 MinGW headers, libraries, and GNU ABI.
# Configure a game from PowerShell with:
#   cmake -S . -B build-clang -G Ninja \
#     -DCMAKE_TOOLCHAIN_FILE=<gbarecomp>/cmake/toolchains/clang-mingw.cmake

set(CMAKE_SYSTEM_NAME Windows)

# Roots default as documented in BUILD_PERFORMANCE.md; an explicit
# -DGBARECOMP_LLVM_ROOT/-DGBARECOMP_MINGW_ROOT (cache) wins over the
# environment variable, which wins over the default. The env-var override is
# the documented contract — the cache-variable-only spelling below silently
# ignored it, so a user who set GBARECOMP_LLVM_ROOT in the shell still hit the
# "Clang not found" fatal against the hardcoded default.
set(_llvm_root_default "C:/Program Files/LLVM")
if(DEFINED ENV{GBARECOMP_LLVM_ROOT})
    set(_llvm_root_default "$ENV{GBARECOMP_LLVM_ROOT}")
endif()
set(GBARECOMP_LLVM_ROOT "${_llvm_root_default}" CACHE PATH
    "Root of the LLVM for Windows installation")
unset(_llvm_root_default)
set(_mingw_root_default "C:/msys64/mingw64")
if(DEFINED ENV{GBARECOMP_MINGW_ROOT})
    set(_mingw_root_default "$ENV{GBARECOMP_MINGW_ROOT}")
endif()
set(GBARECOMP_MINGW_ROOT "${_mingw_root_default}" CACHE PATH
    "Root of the MSYS2 MinGW64 installation")
unset(_mingw_root_default)

set(CMAKE_C_COMPILER "${GBARECOMP_LLVM_ROOT}/bin/clang.exe" CACHE FILEPATH "")
set(CMAKE_CXX_COMPILER "${GBARECOMP_LLVM_ROOT}/bin/clang++.exe" CACHE FILEPATH "")
set(CMAKE_C_COMPILER_TARGET x86_64-w64-windows-gnu CACHE STRING "")
set(CMAKE_CXX_COMPILER_TARGET x86_64-w64-windows-gnu CACHE STRING "")
set(CMAKE_RC_COMPILER "${GBARECOMP_MINGW_ROOT}/bin/windres.exe" CACHE FILEPATH "")
# LLVM's standalone Windows package finds MinGW headers/libraries for the GNU
# target, but does not add MinGW's POSIX thread runtime automatically.
set(CMAKE_EXE_LINKER_FLAGS_INIT "-pthread")

if(NOT EXISTS "${CMAKE_CXX_COMPILER}")
    message(FATAL_ERROR
        "Clang not found at ${CMAKE_CXX_COMPILER}. Install LLVM for Windows "
        "or set GBARECOMP_LLVM_ROOT before configuring.")
endif()
if(NOT EXISTS "${GBARECOMP_MINGW_ROOT}/lib")
    message(FATAL_ERROR
        "MSYS2 MinGW64 not found at ${GBARECOMP_MINGW_ROOT}. Set "
        "GBARECOMP_MINGW_ROOT before configuring.")
endif()
