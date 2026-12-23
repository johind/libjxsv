# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 Jori Hinderfeld

set(work "${JXSV_BINARY_DIR}/downstream")
set(prefix "${work}/install")
file(REMOVE_RECURSE "${work}")

function(run)
    execute_process(COMMAND ${ARGV} RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "Command failed (${result}): ${ARGV}")
    endif()
endfunction()

function(build binary_dir)
    set(command ${CMAKE_COMMAND} --build "${binary_dir}")
    if(NOT "${JXSV_CONFIG}" STREQUAL "")
        list(APPEND command --config "${JXSV_CONFIG}")
    endif()
    run(${command})
endfunction()

function(run_install binary_dir prefix)
    set(command ${CMAKE_COMMAND} --install "${binary_dir}" --prefix "${prefix}")
    if(NOT "${JXSV_CONFIG}" STREQUAL "")
        list(APPEND command --config "${JXSV_CONFIG}")
    endif()
    run(${command})
endfunction()

function(find_consumer binary_dir output)
    file(GLOB_RECURSE candidates LIST_DIRECTORIES FALSE
         "${binary_dir}/jxsv_downstream${JXSV_EXECUTABLE_SUFFIX}")
    list(LENGTH candidates count)
    if(NOT count EQUAL 1)
        message(FATAL_ERROR "Expected one downstream executable in ${binary_dir}, found ${count}")
    endif()
    set(${output} "${candidates}" PARENT_SCOPE)
endfunction()

function(run_consumer executable runtime_dir)
    if(CMAKE_HOST_WIN32)
        set(runtime_variable "PATH")
        set(path_separator ";")
    elseif(APPLE)
        set(runtime_variable "DYLD_LIBRARY_PATH")
        set(path_separator ":")
    else()
        set(runtime_variable "LD_LIBRARY_PATH")
        set(path_separator ":")
    endif()
    run(${CMAKE_COMMAND} -E env
        "${runtime_variable}=${runtime_dir}${path_separator}$ENV{${runtime_variable}}" "${executable}")
endfunction()

run(${CMAKE_COMMAND} -S "${JXSV_SOURCE_DIR}/tests/downstream" -B "${work}/cmake-build"
    "-Djxsv_DIR=${JXSV_BINARY_DIR}")
build("${work}/cmake-build")
find_consumer("${work}/cmake-build" cmake_build_consumer)
run_consumer("${cmake_build_consumer}" "${JXSV_RUNTIME_DIR}")

run(${CMAKE_COMMAND} -S "${JXSV_SOURCE_DIR}/tests/downstream" -B "${work}/cmake-subproject"
    "-DJXSV_SOURCE_DIR=${JXSV_SOURCE_DIR}")
build("${work}/cmake-subproject")
find_consumer("${work}/cmake-subproject" cmake_subproject_consumer)
run_consumer("${cmake_subproject_consumer}" "${JXSV_RUNTIME_DIR}")

run_install("${JXSV_BINARY_DIR}" "${prefix}")
run(${CMAKE_COMMAND} -S "${JXSV_SOURCE_DIR}/tests/downstream" -B "${work}/cmake-install"
    "-Djxsv_DIR=${prefix}/${JXSV_INSTALL_LIBDIR}/cmake/jxsv")
build("${work}/cmake-install")
find_consumer("${work}/cmake-install" cmake_install_consumer)
if(CMAKE_HOST_WIN32)
    set(install_runtime_dir "${prefix}/${JXSV_INSTALL_BINDIR}")
else()
    set(install_runtime_dir "${prefix}/${JXSV_INSTALL_LIBDIR}")
endif()
run_consumer("${cmake_install_consumer}" "${install_runtime_dir}")

find_program(PKG_CONFIG_EXECUTABLE pkg-config)
if(PKG_CONFIG_EXECUTABLE)
    foreach(pc_dir IN ITEMS "${JXSV_BINARY_DIR}" "${prefix}/${JXSV_INSTALL_LIBDIR}/pkgconfig")
        execute_process(
            COMMAND ${CMAKE_COMMAND} -E env "PKG_CONFIG_PATH=${pc_dir}" ${PKG_CONFIG_EXECUTABLE}
                    --cflags --libs jxsv
            OUTPUT_VARIABLE flags
            OUTPUT_STRIP_TRAILING_WHITESPACE
            RESULT_VARIABLE result)
        if(NOT result EQUAL 0)
            message(FATAL_ERROR "pkg-config failed for ${pc_dir}")
        endif()
        if(JXSV_C_COMPILER_ID STREQUAL "MSVC")
            message(STATUS "Validated ${pc_dir}; MSVC cannot consume Unix-style pkg-config flags")
            continue()
        endif()
        separate_arguments(flags NATIVE_COMMAND "${flags}")
        string(MD5 id "${pc_dir}")
        run(${JXSV_C_COMPILER} "${JXSV_SOURCE_DIR}/tests/downstream/main.c" ${flags} -o
            "${work}/pkg-${id}${JXSV_EXECUTABLE_SUFFIX}")
        if("${pc_dir}" STREQUAL "${JXSV_BINARY_DIR}")
            set(runtime_dir "${JXSV_RUNTIME_DIR}")
        else()
            set(runtime_dir "${install_runtime_dir}")
        endif()
        run_consumer("${work}/pkg-${id}${JXSV_EXECUTABLE_SUFFIX}"
                     "${runtime_dir}")
    endforeach()
else()
    message(STATUS "pkg-config not available; skipping pkg-config consumers")
endif()
