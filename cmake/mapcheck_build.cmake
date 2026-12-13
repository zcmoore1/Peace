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
    message(WARNING "The map checker was not built: ${MAPCHECK_PARAMS} is missing or "
        "incomplete. Run CMake's configure step again (the game is not affected).")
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
            message(WARNING "The map checker (mapping/check) still does not compile, and "
                "nothing it uses has changed since the last try. The game itself is not "
                "affected, and its build went on. The compiler's output is in ${log}")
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
        message(WARNING "The map checker compiled, but ${MAPCHECK_OUTPUT} could not be "
            "replaced (${moved}); close anything that is running it and build again. The "
            "game is not affected.")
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
    set(meanwhile "The map tools keep using the last map checker that compiled, "
        "${MAPCHECK_OUTPUT}.")
else()
    set(meanwhile "Until it compiles there is no map checker here, and the map tools "
        "say so when they need one.")
endif()
string(CONCAT meanwhile ${meanwhile})
string(LENGTH "${output}" length)
if(length GREATER 3000)
    string(SUBSTRING "${output}" 0 3000 output)
    string(APPEND output "\n...")
endif()
string(STRIP "${output}" output)
if(output STREQUAL "")
    set(began "")
else()
    # indented, so CMake shows the compiler's lines as they are
    string(REPLACE "\r" "" output "${output}")
    string(REPLACE "\n" "\n    " output "${output}")
    set(began " It began:\n    ${output}")
endif()
message(WARNING "The map checker (mapping/check) was not built: ${why}. The game "
    "itself is not affected, and its build went on. ${meanwhile} The compiler's "
    "whole output is in ${log}.${began}")
mapcheck_finish()
