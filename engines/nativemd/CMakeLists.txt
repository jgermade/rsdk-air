# nativemd modules: the Mega Drive versions of Sonic 1 and Sonic 2, as C (nativemd-hedge) on
# the nativemd engine. One module per game: both games' C has the same global names.
#
# Only the engine is used: not nativemd's own SDL host nor its test harness (which has a
# 68000 interpreter). The window, sound, input and the in-game menu are in
# nativemd_module.cpp.

set(NMD "${PROJECT_SOURCE_DIR}/third_party/nativemd")
set(HEDGE "${PROJECT_SOURCE_DIR}/third_party/nativemd-hedge")

if(NOT EXISTS "${NMD}/CMakeLists.txt" OR NOT EXISTS "${HEDGE}/sonic1/CMakeLists.txt")
    message(FATAL_ERROR "third_party/nativemd or nativemd-hedge is missing: run 'git submodule update --init --recursive'")
endif()

set(BUILD_SHARED_LIBS OFF)
set(NMD_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(CMAKE_DISABLE_FIND_PACKAGE_SDL2 ON)  # its desktop host: not built here
add_subdirectory("${NMD}" nativemd EXCLUDE_FROM_ALL)

function(rsdkair_nativemd_module game)
    # The game's C, without the programs of nativemd-hedge (its players and checks).
    file(GLOB sources CONFIGURE_DEPENDS "${HEDGE}/${game}/src/*.c")
    list(FILTER sources EXCLUDE REGEX "/([a-z0-9]+_main|play)\\.c$")
    foreach(common math z80boot decomp plc obj collide definitive)
        list(APPEND sources "${HEDGE}/common/${common}.c")
    endforeach()
    add_library(nativemd_${game}_c STATIC ${sources})
    set_target_properties(nativemd_${game}_c PROPERTIES
        C_STANDARD 11 C_STANDARD_REQUIRED ON C_VISIBILITY_PRESET hidden)
    target_include_directories(nativemd_${game}_c PUBLIC "${HEDGE}/${game}/src" "${HEDGE}/common")
    target_link_libraries(nativemd_${game}_c PUBLIC nativemd)
    target_compile_options(nativemd_${game}_c PRIVATE -w)  # not ours to fix here

    set(module nativemd_${game})
    rsdkair_engine_module(${module} nativemd_module.cpp game_${game}.c)
    target_include_directories(${module} PRIVATE "${PROJECT_SOURCE_DIR}/engines/common")
    target_link_libraries(${module} PRIVATE nativemd_${game}_c rsdkair_core SDL2::SDL2)
    if(ANDROID)
        target_link_libraries(${module} PRIVATE log)
    endif()
    rsdkair_warnings(${module})
endfunction()

rsdkair_nativemd_module(sonic1)
rsdkair_nativemd_module(sonic2)
