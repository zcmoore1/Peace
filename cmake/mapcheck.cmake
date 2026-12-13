# Peace's map checker (mapping/check/mapcheck.c), built with the game to
# <build>/<config>/mapcheck (mapcheck.exe on Windows) beside ioquake3, where
# the map tools look for it first. -DBUILD_MAPCHECK=OFF leaves it out.
#
# It is not an ordinary target, on purpose. The checker compiles the game's
# own movement code (bg_pmove.c and what it needs), which changes all the
# time, and an ordinary target that stops compiling fails the whole build.
# Here one custom command (target peace_mapcheck) runs mapcheck_build.cmake,
# which compiles the checker with the project's C compiler, optimised
# whatever the build type, and when that fails prints a warning and lets the
# game build on. The map tools then use the last checker that compiled, or
# say what is wrong.
#
# Its inputs are the sources in mapping/check/sources.txt, everything in
# mapping/check, code/game's bg_* files and code/qcommon's headers (all that
# the sources include), so a build with nothing changed does nothing. The
# checker also outlives "--clean-first": the clean removes the command's stamp,
# and the script compiles again only when an input or the command line has
# changed since its last compile, and tries a failed compile again only then.

include_guard(GLOBAL)

# Only beside a game: a build of the game modules alone (no client and no
# server, as a CI job that checks the QVMs) leaves it out too.
if(NOT BUILD_MAPCHECK OR EMSCRIPTEN OR NOT (BUILD_CLIENT OR BUILD_SERVER))
    return()
endif()

set(MAPCHECK_LIST ${CMAKE_SOURCE_DIR}/mapping/check/sources.txt)
set(MAPCHECK_SCRIPT ${CMAKE_SOURCE_DIR}/cmake/mapcheck_build.cmake)
set(MAPCHECK_DIR ${CMAKE_BINARY_DIR}/mapcheck)

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${MAPCHECK_LIST})
file(STRINGS ${MAPCHECK_LIST} MAPCHECK_LINES)
set(MAPCHECK_SOURCES)
foreach(MAPCHECK_LINE IN LISTS MAPCHECK_LINES)
    string(STRIP "${MAPCHECK_LINE}" MAPCHECK_LINE)
    if(MAPCHECK_LINE STREQUAL "" OR MAPCHECK_LINE MATCHES "^#")
        continue()
    endif()
    list(APPEND MAPCHECK_SOURCES ${CMAKE_SOURCE_DIR}/${MAPCHECK_LINE})
endforeach()

file(GLOB MAPCHECK_INCLUDED CONFIGURE_DEPENDS
    ${CMAKE_SOURCE_DIR}/mapping/check/*.c
    ${CMAKE_SOURCE_DIR}/mapping/check/*.h
    ${SOURCE_DIR}/game/bg_*.c
    ${SOURCE_DIR}/game/bg_*.h
    ${SOURCE_DIR}/qcommon/*.h)
set(MAPCHECK_INPUTS ${MAPCHECK_LIST} ${MAPCHECK_SOURCES} ${MAPCHECK_INCLUDED})
list(REMOVE_DUPLICATES MAPCHECK_INPUTS)
list(SORT MAPCHECK_INPUTS)

# The same flags as mapping/check/run-mapcheck.sh and run-mapcheck.cmd:
# optimised, since the movement graph runs the real Pmove millions of times;
# MSVC's static runtime, so the checker runs outside the build's environment;
# an 8 MB stack on Windows, Linux's default; cl's /MP, which compiles the
# checker's files side by side; and MSVC's size_t-to-int warning off, as
# compilers/msvc.cmake has it for the game.
if(MSVC)
    set(MAPCHECK_STYLE msvc)
    set(MAPCHECK_FLAGS /nologo /TC /W3 /wd4267 /O2 /Gy /MT /MP /D_CRT_SECURE_NO_WARNINGS)
    set(MAPCHECK_LINK /link /OPT:REF /STACK:8388608)
else()
    set(MAPCHECK_STYLE gnu)
    set(MAPCHECK_FLAGS -std=c99 -O2 -fno-strict-aliasing)
    if(APPLE AND CMAKE_OSX_SYSROOT)
        list(APPEND MAPCHECK_FLAGS -isysroot ${CMAKE_OSX_SYSROOT})
    endif()
    set(MAPCHECK_LINK -lm)
    if(WIN32)
        list(APPEND MAPCHECK_LINK -Wl,--stack,8388608)
    endif()
endif()

# What the script reads, written only when it changes
function(mapcheck_quote OUT VALUE)
    string(REPLACE "\\" "\\\\" VALUE "${VALUE}")
    string(REPLACE "\"" "\\\"" VALUE "${VALUE}")
    string(REPLACE "$" "\\$" VALUE "${VALUE}")
    set(${OUT} "\"${VALUE}\"" PARENT_SCOPE)
endfunction()
set(MAPCHECK_PARAMS_TEXT "# Written by cmake/mapcheck.cmake for cmake/mapcheck_build.cmake\n")
foreach(MAPCHECK_VAR STYLE FLAGS LINK SOURCES INPUTS)
    mapcheck_quote(MAPCHECK_VALUE "${MAPCHECK_${MAPCHECK_VAR}}")
    string(APPEND MAPCHECK_PARAMS_TEXT "set(MAPCHECK_${MAPCHECK_VAR} ${MAPCHECK_VALUE})\n")
endforeach()
mapcheck_quote(MAPCHECK_VALUE "${CMAKE_C_COMPILER}")
string(APPEND MAPCHECK_PARAMS_TEXT "set(MAPCHECK_COMPILER ${MAPCHECK_VALUE})\n")
mapcheck_quote(MAPCHECK_VALUE "${CMAKE_SOURCE_DIR}")
string(APPEND MAPCHECK_PARAMS_TEXT "set(MAPCHECK_ROOT ${MAPCHECK_VALUE})\n")
file(CONFIGURE OUTPUT ${MAPCHECK_DIR}/params.cmake CONTENT "${MAPCHECK_PARAMS_TEXT}" @ONLY)

# The build learns the inputs from the depfile the script writes, so one that
# goes missing reruns the script instead of stopping the build. A generator
# without depfiles is given the inputs that exist now.
set(MAPCHECK_DEPENDS ${MAPCHECK_SCRIPT} ${MAPCHECK_DIR}/params.cmake)
set(MAPCHECK_DEPFILE)
if(CMAKE_GENERATOR MATCHES "Ninja|Makefiles|Visual Studio|Xcode")
    set(MAPCHECK_DEPFILE DEPFILE ${MAPCHECK_DIR}/$<CONFIG>/mapcheck.d)
else()
    foreach(MAPCHECK_INPUT IN LISTS MAPCHECK_INPUTS)
        if(EXISTS ${MAPCHECK_INPUT})
            list(APPEND MAPCHECK_DEPENDS ${MAPCHECK_INPUT})
        endif()
    endforeach()
endif()

add_custom_command(
    OUTPUT ${MAPCHECK_DIR}/$<CONFIG>/mapcheck.stamp
    COMMAND ${CMAKE_COMMAND}
        -DMAPCHECK_PARAMS=${MAPCHECK_DIR}/params.cmake
        -DMAPCHECK_WORK=${MAPCHECK_DIR}/$<CONFIG>
        -DMAPCHECK_OUTPUT=${CMAKE_BINARY_DIR}/$<CONFIG>/mapcheck${CMAKE_EXECUTABLE_SUFFIX}
        -P ${MAPCHECK_SCRIPT}
    DEPENDS ${MAPCHECK_DEPENDS}
    ${MAPCHECK_DEPFILE}
    COMMENT "Building Peace's map checker (mapcheck)"
    VERBATIM)
add_custom_target(peace_mapcheck ALL DEPENDS ${MAPCHECK_DIR}/$<CONFIG>/mapcheck.stamp)
