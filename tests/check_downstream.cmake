# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 Jori Hinderfeld

# Builds and runs tests/downstream against libjxsv as a subdirectory, as an installed CMake package,
# and through pkg-config.

set(work "${BINARY_DIR}/downstream")
set(prefix "${work}/install")
set(config_args)
if(CONFIG)
    set(config_args --config "${CONFIG}")
endif()
file(REMOVE_RECURSE "${work}")

function(run)
    execute_process(COMMAND ${ARGV} COMMAND_ERROR_IS_FATAL ANY)
endfunction()

# A multi-configuration generator puts the program in a folder named after the configuration.
function(check_consumer name)
    run(${CMAKE_COMMAND} -S "${SOURCE_DIR}/tests/downstream" -B "${work}/${name}" ${ARGN})
    run(${CMAKE_COMMAND} --build "${work}/${name}" ${config_args})
    find_program(consumer jxsv_downstream PATHS "${work}/${name}" "${work}/${name}/${CONFIG}"
                 NO_DEFAULT_PATH NO_CACHE REQUIRED)
    run("${consumer}")
endfunction()

check_consumer(subproject "-DJXSV_SOURCE_DIR=${SOURCE_DIR}")

run(${CMAKE_COMMAND} --install "${BINARY_DIR}" ${config_args} --prefix "${prefix}")
if(CMAKE_HOST_WIN32)
    set(ENV{PATH} "${prefix}/${INSTALL_BINDIR};$ENV{PATH}")
endif()
check_consumer(installed "-DCMAKE_PREFIX_PATH=${prefix}" "-DJXSV_VERSION=${VERSION}")

# MSVC does not take the flags that pkg-config prints.
find_program(PKG_CONFIG pkg-config)
if(NOT PKG_CONFIG OR CMAKE_HOST_WIN32)
    message(STATUS "Skipping the pkg-config consumer")
    return()
endif()
set(libdir "${prefix}/${INSTALL_LIBDIR}")
set(ENV{PKG_CONFIG_PATH} "${libdir}/pkgconfig")
execute_process(COMMAND "${PKG_CONFIG}" --cflags --libs "jxsv = ${VERSION}" OUTPUT_VARIABLE flags
                OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
separate_arguments(flags NATIVE_COMMAND "${flags}")
run("${C_COMPILER}" "${SOURCE_DIR}/tests/downstream/main.c" ${flags} "-Wl,-rpath,${libdir}"
    -o "${work}/pkg-config")
run("${work}/pkg-config")
