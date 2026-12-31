include_guard(GLOBAL)
include(FetchContent)

# Both launchers load their engine DLL at startup, and both engines import WINMM.timeGetTime.
# Use the Windows trust store even with MinGW distributions of CMake.
set(archive "${CMAKE_BINARY_DIR}/_deps/ual-10.1.4-x86-full.zip")
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/_deps")
if(NOT EXISTS "${archive}")
    execute_process(COMMAND "$ENV{SystemRoot}/System32/curl.exe" -fsSL
        https://github.com/ThirteenAG/Ultimate-ASI-Loader/releases/download/v10.1.4/Ultimate-ASI-Loader.zip
        -o "${archive}.tmp" COMMAND_ERROR_IS_FATAL ANY)
    file(RENAME "${archive}.tmp" "${archive}")
endif()
FetchContent_Declare(ual
    URL "${archive}"
    URL_HASH SHA256=6e3ae4d15e73f0a54f40252815e8d3353cbcdbdab942a3348a58f756b8aebf82
)
FetchContent_MakeAvailable(ual)
install(FILES "${ual_SOURCE_DIR}/dinput8.dll" DESTINATION . RENAME winmm.dll)
