# Compiles Peace's map checker for the game's build. cmake/mapcheck.cmake runs
# it as a custom command:
#
#   cmake -DMAPCHECK_PARAMS=<build>/mapcheck/params.cmake
#         -DMAPCHECK_WORK=<build>/mapcheck/<config>
#         -DMAPCHECK_OUTPUT=<build>/<config>/mapcheck[.exe] -P mapcheck_build.cmake
#
# Whatever happens here, the game builds on: a checker that does not compile is
# a warning, never an error, and the last one that did stays where it is. The
# compile runs in MAPCHECK_WORK and the checker is moved to MAPCHECK_OUTPUT
# only once it is whole. MAPCHECK_WORK also keeps the command of the last
# compile that worked (mapcheck.command) or failed (mapcheck.failed), dated
# when it started, and the compiler's output (mapcheck.log): while every input
# is older than that and the command is the same, nothing is compiled. The
# depfile it writes every time tells the build which inputs to watch.

cmake_minimum_required(VERSION 3.25)

set(stamp "${MAPCHECK_WORK}/mapcheck.stamp")
set(depfile "${MAPCHECK_WORK}/mapcheck.d")
set(record "${MAPCHECK_WORK}/mapcheck.command")
set(failed "${MAPCHECK_WORK}/mapcheck.failed")
set(pending "${MAPCHECK_WORK}/mapcheck.pending")
set(log "${MAPCHECK_WORK}/mapcheck.log")
file(MAKE_DIRECTORY "${MAPCHECK_WORK}")

# Ends the script; the build's stamp says it ran. (A macro, so its return()
# ends the script; it takes no arguments.)
macro(mapcheck_finish)
    file(TOUCH "${stamp}")
    return()
endmacro()

# A path as a depfile spells it (cmake --help-command add_custom_command)
function(mapcheck_depfile_path out path)
    string(REPLACE "\\" "/" path "${path}")
    string(REPLACE "$" "$$" path "${path}")
    string(REPLACE "#" "\\#" path "${path}")
    string(REPLACE " " "\\ " path "${path}")
    set(${out} "${path}" PARENT_SCOPE)
endfunction()

# A path for a warning, on a line of its own: CMake does not wrap an
# indented line, so a path with spaces in it stays whole
function(mapcheck_shown out path)
    set(${out} "\n  ${path}\n" PARENT_SCOPE)
endfunction()

# result: TRUE when file exists and every input exists and is older
function(mapcheck_inputs_older out file)
    set(${out} FALSE PARENT_SCOPE)
    if(NOT EXISTS "${file}")
        return()
    endif()
    foreach(input IN LISTS MAPCHECK_INPUTS)
        if(NOT EXISTS "${input}" OR "${input}" IS_NEWER_THAN "${file}")
            return()
        endif()
    endforeach()
    set(${out} TRUE PARENT_SCOPE)
endfunction()

# out: where the compiler first stopped in text (its output), as one plain
# line: "<file>, line <n> (<what it said>)", the file relative to the
# repository, or the linker's complaint; empty when nothing matches. It puts
# no colon before what the compiler said, so an IDE that reads the build's
# output does not take the warning for a failed compile (a line "file(n):
# error C1234: ..." in the output would read as one).
function(mapcheck_first_problem out text)
    set(${out} "" PARENT_SCOPE)
    string(REPLACE "\r" "" text "${text}")
    set(file "")
    set(where "")
    # cl: file(n): error C1234: what; gcc and clang: file:n:col: error: what
    if(text MATCHES "[^\n]*\\([0-9]+\\) ?: (fatal )?error [A-Z]+[0-9]+ ?: [^\n]*")
        string(REGEX MATCH "^(.*)\\(([0-9]+)\\) ?: (fatal )?error [A-Z]+[0-9]+ ?: (.*)$" ignored "${CMAKE_MATCH_0}")
        set(file "${CMAKE_MATCH_1}")
        set(where "${CMAKE_MATCH_2}")
        set(what "${CMAKE_MATCH_4}")
    elseif(text MATCHES "[^\n]*:[0-9]+:[0-9]+: (fatal )?error: [^\n]*")
        string(REGEX MATCH "^(.*):([0-9]+):[0-9]+: (fatal )?error: (.*)$" ignored "${CMAKE_MATCH_0}")
        set(file "${CMAKE_MATCH_1}")
        set(where "${CMAKE_MATCH_2}")
        set(what "${CMAKE_MATCH_4}")
    elseif(text MATCHES "error LNK[0-9]+: ([^\n]*)")
        set(what "${CMAKE_MATCH_1}")
    elseif(text MATCHES "(undefined reference to [^\n]*)")
        set(what "${CMAKE_MATCH_1}")
    else()
        return()
    endif()
    string(STRIP "${what}" what)
    if(file STREQUAL "")
        set(${out} "linking it failed: ${what}" PARENT_SCOPE)
        return()
    endif()
    string(STRIP "${file}" file)
    string(REPLACE "\\" "/" file "${file}")
    if(MAPCHECK_ROOT AND IS_ABSOLUTE "${file}")
        file(RELATIVE_PATH relative "${MAPCHECK_ROOT}" "${file}")
        if(NOT relative MATCHES "^\\.\\./" AND NOT IS_ABSOLUTE "${relative}")
            set(file "${relative}")
        endif()
    endif()
    set(${out} "the compiler first stopped at ${file}, line ${where} (${what})" PARENT_SCOPE)
endfunction()

set(MAPCHECK_INPUTS)
include("${MAPCHECK_PARAMS}" OPTIONAL RESULT_VARIABLE params_read)

mapcheck_depfile_path(target "${stamp}")
set(text "${target}:")
foreach(input IN LISTS MAPCHECK_INPUTS)
    if(EXISTS "${input}")
        mapcheck_depfile_path(dep "${input}")
        string(APPEND text " \\\n  ${dep}")
    endif()
endforeach()
file(WRITE "${depfile}" "${text}\n")

if(NOT params_read OR NOT MAPCHECK_COMPILER OR NOT MAPCHECK_SOURCES)
    mapcheck_shown(params "${MAPCHECK_PARAMS}")
    message(WARNING "The map checker (mapping/check) was not built: what CMake's configure "
        "step writes for it is missing or incomplete:${params}Build again (a build "
        "runs that step when it is needed); the game itself is not affected.")
    mapcheck_finish()
endif()

get_filename_component(name "${MAPCHECK_OUTPUT}" NAME)
set(built "${MAPCHECK_WORK}/${name}")
if(MAPCHECK_STYLE STREQUAL "msvc")
    set(command "${MAPCHECK_COMPILER}" ${MAPCHECK_FLAGS} "/Fe${name}" ${MAPCHECK_SOURCES} ${MAPCHECK_LINK})
else()
    set(command "${MAPCHECK_COMPILER}" ${MAPCHECK_FLAGS} -o "${name}" ${MAPCHECK_SOURCES} ${MAPCHECK_LINK})
endif()
list(JOIN command " " command_text)
set(signature "${command_text}\n${MAPCHECK_OUTPUT}\n")

# Nothing changed since the last compile
if(EXISTS "${MAPCHECK_OUTPUT}" AND EXISTS "${record}")
    file(READ "${record}" previous)
    if(previous STREQUAL signature)
        mapcheck_inputs_older(current "${record}")
        if(current)
            mapcheck_finish()
        endif()
    endif()
endif()

# Nothing changed since a compile that failed: say so again, without the wait
if(EXISTS "${failed}")
    file(READ "${failed}" previous)
    if(previous STREQUAL signature)
        mapcheck_inputs_older(current "${failed}")
        if(current)
            set(first "")
            if(EXISTS "${log}")
                file(READ "${log}" earlier)
                mapcheck_first_problem(first "${earlier}")
            endif()
            if(NOT first STREQUAL "")
                set(first "When it was tried, ${first}. ")
            endif()
            mapcheck_shown(shown_log "${log}")
            message(WARNING "The map checker (mapping/check) still does not compile with "
                "this version of the game's code, and nothing it is built from has changed "
                "since it was last tried. The game itself is not affected, and its build "
                "went on. ${first}All that the compiler said is in:${shown_log}")
            mapcheck_finish()
        endif()
    endif()
endif()

file(REMOVE "${built}" "${record}" "${failed}")
file(WRITE "${pending}" "${signature}")
string(TIMESTAMP started "%s")
execute_process(COMMAND ${command}
    WORKING_DIRECTORY "${MAPCHECK_WORK}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE output
    ERROR_VARIABLE output)
string(TIMESTAMP finished "%s")
math(EXPR seconds "${finished} - ${started}")
file(WRITE "${log}" "${command_text}\n\n${output}\n(${seconds} s, exit ${result})\n")

if(result STREQUAL "0" AND EXISTS "${built}")
    get_filename_component(output_dir "${MAPCHECK_OUTPUT}" DIRECTORY)
    file(MAKE_DIRECTORY "${output_dir}")
    file(RENAME "${built}" "${MAPCHECK_OUTPUT}" RESULT moved)
    if(moved STREQUAL "0")
        file(RENAME "${pending}" "${record}" RESULT ignored)
    else()
        file(REMOVE "${pending}")
        mapcheck_shown(shown_output "${MAPCHECK_OUTPUT}")
        message(WARNING "The map checker (mapping/check) compiled, but the one the map "
            "tools use could not be replaced (${moved}):${shown_output}Close whatever is "
            "running it (a map check) and build again; the game itself is not affected.")
    endif()
    mapcheck_finish()
endif()

file(RENAME "${pending}" "${failed}" RESULT ignored)
if(NOT result MATCHES "^[0-9]+$")
    set(why "the compiler could not be started (${result})")
else()
    set(why "it did not compile with this version of the game's code")
endif()
if(EXISTS "${MAPCHECK_OUTPUT}")
    mapcheck_shown(shown_output "${MAPCHECK_OUTPUT}")
    set(meanwhile "The map tools keep using the last map checker that compiled:${shown_output}")
else()
    set(meanwhile "Until it compiles the map tools build their own when they need one, "
        "and say so if that does not compile either. ")
endif()
string(CONCAT meanwhile ${meanwhile})
mapcheck_first_problem(first "${output}")
if(NOT first STREQUAL "")
    string(SUBSTRING "${first}" 0 1 head)
    string(TOUPPER "${head}" head)
    string(SUBSTRING "${first}" 1 -1 rest)
    set(first "${head}${rest}. ")
endif()
mapcheck_shown(shown_log "${log}")
message(WARNING "The map checker (mapping/check) was not built: ${why}. The game "
    "itself is not affected, and its build went on. ${meanwhile}${first}All that the "
    "compiler said is in:${shown_log}")
mapcheck_finish()
